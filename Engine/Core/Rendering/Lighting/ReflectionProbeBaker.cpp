#include "Core/Rendering/Lighting/ReflectionProbeBaker.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Lighting/ReflectionProbe.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Rendering/Lighting/EnvironmentMap.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <set>
#include <system_error>

#include <glm/geometric.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/trigonometric.hpp>

namespace Engine::Rendering
{
namespace
{
constexpr float kPi = 3.14159265358979323846f;
// Frames a new view renders before it is copied: shadows, culling and
// screen-space effects use the frames before.
constexpr uint32_t kSettleFrames = 10, kFirstSettleFrames = 45;
// Frames until the GPU has surely finished the copy (frames in flight and
// the pipelined recording).
constexpr uint32_t kReadbackFrames = 8;

// Where the camera looks for each face of EnvironmentMap::CubeDirection.
constexpr glm::vec3 kForward[6]{ { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 },
    { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
constexpr glm::vec3 kUp[6]{ { 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, 1 },
    { 0, 0, 1 }, { 0, 1, 0 }, { 0, 1, 0 } };

std::string FileName(const std::string& name)
{
    std::string result = name.empty() ? "Probe" : name;
    for (char& character : result)
        if (!std::isalnum(static_cast<unsigned char>(character)) &&
            character != '_' && character != '-') character = '_';
    return result;
}

// Radiance .hdr (RGBE, no run-length encoding).
bool WriteHdr(const std::filesystem::path& path, uint32_t width, uint32_t height,
    const std::vector<glm::vec3>& pixels)
{
    std::vector<uint8_t> bytes(pixels.size() * 4u);
    for (size_t index = 0; index < pixels.size(); ++index)
    {
        const glm::vec3 color = pixels[index];
        const float largest = std::max({ color.x, color.y, color.z });
        if (largest < 1e-32f) continue;
        int exponent = 0;
        const float scale = std::frexp(largest, &exponent) * 256.f / largest;
        uint8_t* out = bytes.data() + index * 4u;
        for (int channel = 0; channel < 3; ++channel)
            out[channel] = static_cast<uint8_t>(std::clamp(color[channel] * scale, 0.f, 255.f));
        out[3] = static_cast<uint8_t>(std::clamp(exponent + 128, 0, 255));
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " << height << " +X " << width << "\n";
    file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    return file.good();
}

// As scene files hold asset paths: relative to the working directory where
// the file is under it.
std::string PortablePath(const std::filesystem::path& path)
{
    std::error_code error;
    const auto relative = std::filesystem::relative(path, std::filesystem::current_path(), error);
    if (error || relative.empty() || *relative.begin() == "..")
        return path.lexically_normal().generic_string();
    return relative.lexically_normal().generic_string();
}

template<class Read>
glm::vec3 Bilinear(float px, float py, uint32_t width, uint32_t height, Read&& read)
{
    px = std::clamp(px, 0.f, float(width) - 1.f);
    py = std::clamp(py, 0.f, float(height) - 1.f);
    const uint32_t x0 = uint32_t(px), y0 = uint32_t(py);
    const uint32_t x1 = std::min(x0 + 1u, width - 1u), y1 = std::min(y0 + 1u, height - 1u);
    return glm::mix(glm::mix(read(x0, y0), read(x1, y0), px - float(x0)),
        glm::mix(read(x0, y1), read(x1, y1), px - float(x0)), py - float(y0));
}
}

void SceneColorReadback::Record(Engine::Graphics::IGraphicsProvider* provider,
    Engine::Graphics::IGraphicsContext* context, const glm::mat4& passView,
    const glm::mat4& passProjection, uint32_t passWidth, uint32_t passHeight)
{
    if (state.load(std::memory_order_acquire) != State::Armed || !context) return;
    const glm::mat3 toWorld = glm::transpose(glm::mat3(passView));
    const glm::vec3 passEye = -(toWorld * glm::vec3(passView[3]));
    const glm::vec3 passForward = toWorld *
        glm::vec3(0.f, 0.f, passProjection[2][3] < 0.f ? -1.f : 1.f);
    const float tolerance = 0.01f + 1e-5f * glm::length(eye);
    if (glm::distance(passEye, eye) > tolerance || glm::dot(passForward, forward) < 0.9999f) return;
    auto* buffers = provider ? provider->GetBufferFactory() : nullptr;
    if (!buffers || !passWidth || !passHeight || !context->SupportsSceneColorCopy())
    {
        state.store(State::Unsupported, std::memory_order_release);
        return;
    }
    using Engine::Graphics::IGraphicsBuffer;
    const uint64_t needed = uint64_t(Engine::Graphics::SceneColorRowPitch(passWidth)) * passHeight * 8u;
    if (!color || !readback || bytes != needed)
    {
        // Nothing is in flight with the old pair: the owner waited for its
        // last copy before arming again.
        color = buffers->CreateBuffer(IGraphicsBuffer::Usage::StorageBuffer,
            IGraphicsBuffer::AccessMode::Default, needed, nullptr, sizeof(uint32_t) * 2u);
        readback = buffers->CreateBuffer(IGraphicsBuffer::Usage::StorageBuffer,
            IGraphicsBuffer::AccessMode::Readback, needed, nullptr, sizeof(uint32_t) * 2u);
        bytes = needed;
    }
    if (!color || !readback || !context->BeginComputePass())
    {
        state.store(State::Unsupported, std::memory_order_release);
        return;
    }
    context->CopySceneColor(color.get(), passWidth, passHeight);
    const bool copied = context->CopyBuffer(color.get(), readback.get(), needed);
    context->EndComputePass();
    view = passView;
    projection = passProjection;
    width = passWidth;
    height = passHeight;
    state.store(copied ? State::Recorded : State::Unsupported, std::memory_order_release);
}

ReflectionProbeBaker::ReflectionProbeBaker() = default;
ReflectionProbeBaker::~ReflectionProbeBaker() = default;

bool ReflectionProbeBaker::Start(Engine::Scene::Scene& scene, std::filesystem::path directory)
{
    if (m_scene) return false;
    m_succeeded = false;
    m_probes.clear();
    m_files.clear();
    std::set<std::string> used;
    for (const auto& object : scene.GetObjects())
        if (auto* probe = object->GetComponent<Engine::Components::ReflectionProbe>())
        {
            if (!object->IsEnabledInHierarchy()) continue;
            const std::string base = FileName(object->name);
            std::string name = base;
            for (int copy = 2; !used.insert(name).second; ++copy)
                name = base + "_" + std::to_string(copy);
            m_probes.push_back(probe);
            m_files.push_back(name + ".hdr");
        }
    if (m_probes.empty())
    {
        m_status = "No enabled Reflection Probe in the scene.";
        return false;
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error)
    {
        m_status = "Could not create " + directory.string() + ": " + error.message();
        return false;
    }
    m_directory = std::move(directory);
    m_cameraObject = std::make_unique<Engine::Core::Object>();
    m_cameraObject->name = "Reflection Probe Capture";
    m_camera = m_cameraObject->AddComponent<Engine::Components::Camera>();
    m_camera->useTransformRotation = false;
    m_camera->nearPlane = 0.02f;
    // Sees as far as the game camera does.
    const auto* gameCamera = scene.FindGameCamera();
    m_camera->farPlane = gameCamera ? std::max(gameCamera->farPlane, 100.f) : 1000.f;
    m_scene = &scene;
    m_probe = 0;
    m_face = 0;
    m_ticks = 0;
    m_misfits = 0;
    m_stepStart = std::chrono::steady_clock::now();
    auto& renderer = RenderSystem::For(scene);
    renderer.reflectionProbes.SetEnabled(false);
    renderer.sceneColorReadback.state.store(SceneColorReadback::State::Idle);
    AimCamera();
    scene.viewCameraOverride = m_camera;
    m_status = "Baking reflection probes...";
    return true;
}

float ReflectionProbeBaker::Progress() const
{
    return !m_scene ? 1.f : (float(m_probe) + float(m_face) / 6.f) / float(m_probes.size());
}

void ReflectionProbeBaker::AimCamera()
{
    const glm::vec3 eye = m_probes[m_probe]->CapturePosition();
    m_cameraObject->transform.position = eye;
    m_camera->target = eye + kForward[m_face];
    m_camera->up = kUp[m_face];
    // The vertical angle: a little over 90 degrees across the view's narrower
    // side. Its shape is known once a first copy was taken (Tick repeats a
    // face that was not covered).
    const auto& readback = RenderSystem::For(*m_scene).sceneColorReadback;
    // From the projection: the image can have another shape than the panel.
    const float aspect = readback.height && std::abs(readback.projection[0][0]) > 1e-6f
        ? std::abs(readback.projection[1][1] / readback.projection[0][0]) : 1.f;
    m_camera->fov = glm::degrees(2.f * std::atan(1.02f / std::min(aspect, 1.f)));
}

void ReflectionProbeBaker::Tick()
{
    if (!m_scene) return;
    const auto& live = m_scene->GetComponents<Engine::Components::ReflectionProbe>();
    if (std::find(live.begin(), live.end(), m_probes[m_probe]) == live.end())
    {
        Finish(false, "Reflection probe bake stopped: a probe was removed.");
        return;
    }
    AimCamera();
    auto& readback = RenderSystem::For(*m_scene).sceneColorReadback;
    const float waited = std::chrono::duration<float>(
        std::chrono::steady_clock::now() - m_stepStart).count();
    ++m_ticks;
    const auto nextStep = [this]
    {
        m_ticks = 0;
        m_stepStart = std::chrono::steady_clock::now();
    };
    const auto state = readback.state.load(std::memory_order_acquire);
    if (state == SceneColorReadback::State::Unsupported)
    {
        Finish(false, "Reflection probes cannot be captured from this view: multisampling must be off "
            "(Project Preferences > anti-aliasing).");
        return;
    }
    if (state == SceneColorReadback::State::Idle)
    {
        if (m_ticks < (m_face ? kSettleFrames : kFirstSettleFrames)) return;
        if (m_scene->HasPendingGraphicsPreparation() && waited < 10.f) return;
        readback.eye = m_probes[m_probe]->CapturePosition();
        readback.forward = kForward[m_face];
        readback.state.store(SceneColorReadback::State::Armed, std::memory_order_release);
        nextStep();
        return;
    }
    if (waited > 15.f)
    {
        Finish(false, "Reflection probe bake stopped: the Game view is not drawing. "
            "Open its tab and bake again.");
        return;
    }
    if (state == SceneColorReadback::State::Armed)
    {
        m_ticks = 0; // counts from the recording below
        return;
    }
    if (m_ticks < kReadbackFrames || !readback.readback->IsReadbackReady()) return;
    const bool covers = std::abs(readback.projection[0][0]) <= 1.f &&
        std::abs(readback.projection[1][1]) <= 1.f;
    if (covers) ReadFace();
    readback.state.store(SceneColorReadback::State::Idle, std::memory_order_release);
    nextStep();
    if (!covers)
    {
        if (++m_misfits > 5u) Finish(false, "Reflection probe bake stopped: the Game view is too narrow. Widen it and bake again.");
        return;
    }
    m_misfits = 0;
    if (++m_face < 6u) return;
    m_face = 0;
    if (!WriteProbe()) return;
    if (m_probe + 1u < m_probes.size()) { ++m_probe; return; }
    Finish(true, "Baked " + std::to_string(m_probes.size()) + (m_probes.size() == 1u
        ? " reflection probe to " : " reflection probes to ") + PortablePath(m_directory) + ".");
}

void ReflectionProbeBaker::ReadFace()
{
    auto& readback = RenderSystem::For(*m_scene).sceneColorReadback;
    // Twice the probe's resolution, resampled once more into the panorama.
    m_faceSize = m_probes[m_probe]->FaceResolution() * 2u;
    auto& output = m_faces[m_face];
    output.assign(size_t(m_faceSize) * m_faceSize, glm::vec3(0.f));
    const auto* pixels = static_cast<const uint64_t*>(readback.readback->Map());
    if (!pixels) return;
    const uint32_t pitch = Engine::Graphics::SceneColorRowPitch(readback.width);
    const glm::mat3 rotation(readback.view);
    const auto read = [&](uint32_t x, uint32_t y)
    {
        glm::vec3 color(glm::unpackHalf4x16(pixels[size_t(y) * pitch + x]));
        for (int channel = 0; channel < 3; ++channel)
            if (!std::isfinite(color[channel]) || color[channel] < 0.f) color[channel] = 0.f;
        return color;
    };
    constexpr uint32_t sub = 2u;
    for (uint32_t y = 0; y < m_faceSize; ++y)
    for (uint32_t x = 0; x < m_faceSize; ++x)
    {
        glm::vec3 sum(0.f);
        for (uint32_t s = 0; s < sub * sub; ++s)
        {
            const glm::vec3 direction = rotation * EnvironmentMap::CubeDirection(m_face,
                (x + (s % sub + 0.5f) / sub) / m_faceSize, (y + (s / sub + 0.5f) / sub) / m_faceSize);
            const glm::vec4 clip = readback.projection * glm::vec4(direction, 0.f);
            sum += Bilinear((clip.x / clip.w * 0.5f + 0.5f) * readback.width - 0.5f,
                (0.5f - clip.y / clip.w * 0.5f) * readback.height - 0.5f,
                readback.width, readback.height, read);
        }
        output[size_t(y) * m_faceSize + x] = sum / float(sub * sub);
    }
    readback.readback->Unmap();
}

bool ReflectionProbeBaker::WriteProbe()
{
    const uint32_t height = m_faceSize, width = height * 2u; // 4 x 2 probe faces
    std::vector<glm::vec3> panorama(size_t(width) * height);
    constexpr uint32_t sub = 2u;
    for (uint32_t y = 0; y < height; ++y)
    for (uint32_t x = 0; x < width; ++x)
    {
        glm::vec3 sum(0.f);
        for (uint32_t s = 0; s < sub * sub; ++s)
        {
            // EnvironmentMap::SamplePanorama's mapping.
            const float angle = ((x + (s % sub + 0.5f) / sub) / width - 0.5f) * 2.f * kPi;
            const float polar = (y + (s / sub + 0.5f) / sub) / height * kPi;
            float u = 0.f, v = 0.f;
            const uint32_t face = EnvironmentMap::CubeFace({ std::sin(polar) * std::cos(angle),
                std::cos(polar), std::sin(polar) * std::sin(angle) }, u, v);
            sum += Bilinear(u * m_faceSize - 0.5f, v * m_faceSize - 0.5f, m_faceSize, m_faceSize,
                [&](uint32_t px, uint32_t py) { return m_faces[face][size_t(py) * m_faceSize + px]; });
        }
        panorama[size_t(y) * width + x] = sum / float(sub * sub);
    }
    const auto path = m_directory / m_files[m_probe];
    if (!WriteHdr(path, width, height, panorama))
    {
        Finish(false, "Could not write " + path.string() + ".");
        return false;
    }
    auto* probe = m_probes[m_probe];
    probe->cubemap = PortablePath(path);
    Engine::Components::Texture::Invalidate(probe->cubemap);
    return true;
}

void ReflectionProbeBaker::Finish(bool succeeded, std::string status)
{
    Cancel();
    m_succeeded = succeeded;
    m_status = std::move(status);
}

void ReflectionProbeBaker::Cancel(bool sceneAlive)
{
    if (m_scene && sceneAlive)
    {
        if (m_scene->viewCameraOverride == m_camera) m_scene->viewCameraOverride = nullptr;
        auto& renderer = RenderSystem::For(*m_scene);
        auto& readback = renderer.sceneColorReadback;
        // Idle: the last copy was read, no recording touches the buffers.
        if (readback.state.exchange(SceneColorReadback::State::Idle) ==
            SceneColorReadback::State::Idle)
        {
            if (readback.color) m_scene->QueueRetiredRenderBuffer(std::move(readback.color));
            if (readback.readback) m_scene->QueueRetiredRenderBuffer(std::move(readback.readback));
        }
        renderer.reflectionProbes.SetEnabled(true);
    }
    // The camera object stays until the next bake: a frame already prepared
    // may still name it.
    m_scene = nullptr;
    m_status = "Reflection probe bake cancelled.";
}
}
