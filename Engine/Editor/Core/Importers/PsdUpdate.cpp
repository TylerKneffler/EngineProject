#include "Editor/Core/Importers/PsdImporter.h"
#include "Core/AssetRecord.h"
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Animation/SpriteRigBuilder.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include "Editor/Core/Importers/ModelAssetWriterSupport.h"
#include "Editor/Core/Importers/PsdLayerWriter.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <iterator>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Editor
{
namespace
{
namespace fs = std::filesystem;
using Engine::Components::Sprite;
using Engine::Components::SpriteWarp;
using Engine::Core::Object;
using Placed = PsdLayerWriter::Placed;
constexpr float Same = 1e-4f;

// A folder of this update, in the system's one for temporary files; it goes when the update is done.
struct Staging
{
    fs::path path = fs::temp_directory_path() / ("EnginePsdUpdate_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Staging() { fs::create_directories(path); }
    ~Staging() { std::error_code ignored; fs::remove_all(path, ignored); }
    Staging(const Staging&) = delete;
    Staging& operator=(const Staging&) = delete;
};

std::vector<char> Bytes(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(input), {} };
}

// Width and height of a .png file, in pixels.
glm::vec2 PngSize(const fs::path& path)
{
    unsigned char head[24] {};
    std::ifstream input(path, std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(head), sizeof(head)) || head[1] != 'P' || head[2] != 'N' || head[3] != 'G') return glm::vec2(0.f);
    const auto number = [&](int at) { return static_cast<float>(head[at] << 24 | head[at + 1] << 16 | head[at + 2] << 8 | head[at + 3]); };
    return { number(16), number(20) };
}

float Median(std::vector<float> values)
{
    if (values.empty()) return 0.f;
    std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
    return values[values.size() / 2];
}

glm::mat4 Within(const Object& root, const Object* object)
{ return object && object != &root ? glm::inverse(root.transform.GetWorldMatrix()) * object->transform.GetWorldMatrix() : glm::mat4(1.f); }

class Merge
{
public:
    Merge(Object& root, std::vector<Placed> was, std::vector<Placed>& now) : m_root(root), m_was(std::move(was)), m_now(now), m_before(now.size(), -1)
    {
        const std::function<void(Object&)> collect = [&](Object& object)
        {
            for (auto* child : object.Children)
            {
                m_names.insert(PsdLayerWriter::Lower(child->name));
                m_named.emplace(child->name, child);
                if (const auto* sprite = child->GetComponent<Sprite>(); sprite && !sprite->image.empty())
                    m_images[PsdLayerWriter::Lower(fs::path(sprite->image).filename().string())].push_back(child);
                collect(*child);
            }
        };
        collect(root);
        Match();
    }

    // Drawn at another resolution, or on a canvas of another size: neither moves anything.
    float FitCanvas(const glm::vec2& was, const glm::vec2& now)
    {
        if (glm::all(glm::lessThan(glm::abs(was - now), glm::vec2(.5f))) || was.x < 1.f || was.y < 1.f) return 1.f;
        std::vector<float> larger, right, up;
        const auto each = [&](const auto& take) { for (size_t i = 0; i < m_now.size(); ++i) if (const auto* before = Before(i); before && !before->Group() && before->size.x > 0.f) take(*before, m_now[i]); };
        each([&](const Placed& before, const Placed& after) { larger.push_back(after.size.x / before.size.x); });
        const glm::vec2 ratio = now / was;
        if (std::abs(ratio.x - ratio.y) < .01f * ratio.x && std::abs(Median(larger) / ratio.x - 1.f) < .05f)
        {
            for (auto& layer : m_now) { layer.place /= ratio.x; layer.size /= ratio.x; }
            return ratio.x;
        }
        each([&](const Placed& before, const Placed& after)
        { if (glm::all(glm::lessThan(glm::abs(after.size - before.size), glm::vec2(Same)))) { right.push_back(after.place.x - before.place.x); up.push_back(after.place.y - before.place.y); } });
        for (auto& layer : m_now) layer.place -= glm::vec2(Median(right), Median(up));
        return 1.f;
    }

    // `scale`: how much larger the images are now. `folder`: for the images of new layers.
    void Apply(const fs::path& folder, float scale, float pixelsPerUnit)
    {
        const auto* skeleton = m_root.GetComponent<Engine::Components::Skeleton>();
        for (size_t i = 0; i < m_now.size(); ++i)
        {
            auto& now = m_now[i];
            const auto* was = Before(i);
            if (!was) continue;
            const auto objects = ObjectsOf(*was);
            now.name = was->name;
            now.object = objects.empty() ? nullptr : objects.front();
            for (auto* object : objects)
            {
                if (was->gone || was->visible != now.visible) { object->enabled = now.visible; Count(m_changed, now); }
                if (now.Group()) continue;
                Change(*object, *was, now, skeleton != nullptr);
                if (scale != 1.f) object->GetComponent<Sprite>()->pixelsPerUnit *= scale;
            }
            if (now.Group()) continue;
            const fs::path staged = folder.empty() ? fs::path() : fs::path(now.image);
            now.file = was->file;
            if (objects.empty()) { missing.push_back(now.name); continue; }
            const fs::path image(Engine::Components::Mesh::ResolveFilePath(objects.front()->GetComponent<Sprite>()->image));
            now.image = image.string();
            if (Bytes(staged) != Bytes(image)) { images.push_back({ staged, image, false }); ++drawn; }
        }
        Reorder(skeleton != nullptr);
        for (size_t i = 0; i < m_now.size(); ++i) if (!Before(i) && !m_now[i].Group()) New(i, folder, pixelsPerUnit);
        Clips();
        // What is no longer in the drawing stays, with its bone and its warp, for the clips; it is only switched off.
        for (size_t i = 0; i < m_was.size(); ++i)
        {
            if (m_used[i] || m_was[i].Group()) continue;
            auto layer = m_was[i];
            if (!layer.gone) { left.push_back(layer.name); for (auto* object : ObjectsOf(layer)) object->enabled = false; }
            layer.gone = true;
            m_now.push_back(std::move(layer));
        }
        changed = m_changed.size();
        moved = m_moved.size();
    }

    struct File { fs::path from, to; bool isNew = false; };
    std::vector<File> images;
    std::vector<std::string> added, left, missing;
    size_t drawn = 0, moved = 0, changed = 0;
    bool reordered = false;

private:
    const Placed* Before(size_t now) const { return m_before[now] < 0 ? nullptr : &m_was[static_cast<size_t>(m_before[now])]; }
    static void Count(std::unordered_set<std::string>& where, const Placed& layer) { where.insert(layer.key); }

    std::vector<Object*> ObjectsOf(const Placed& layer) const
    {
        if (!layer.Group())
        {
            const auto found = m_images.find(PsdLayerWriter::Lower(layer.file));
            return found == m_images.end() ? std::vector<Object*>() : found->second;
        }
        const auto found = m_named.find(layer.name);
        return found == m_named.end() ? std::vector<Object*>() : std::vector<Object*> { found->second };
    }

    void Match()
    {
        m_used.assign(m_was.size(), false);
        std::unordered_map<std::string, size_t> keys;
        for (size_t i = 0; i < m_was.size(); ++i) keys.emplace(m_was[i].key, i);
        size_t alike = 0, known = 0;
        for (size_t i = 0; i < m_now.size(); ++i)
        {
            const auto found = keys.find(m_now[i].key);
            if (found == keys.end() || m_was[found->second].Group() != m_now[i].Group()) continue;
            Pair(i, found->second);
            if (m_now[i].id && m_was[found->second].id) { ++known; alike += m_now[i].id == m_was[found->second].id; }
        }
        // Renamed, or moved to another group: known by its number, if the program keeps these.
        if (alike * 10 < known * 9) return;
        std::unordered_map<uint32_t, size_t> numbers;
        for (size_t i = 0; i < m_was.size(); ++i) if (!m_used[i] && m_was[i].id) numbers.emplace(m_was[i].id, i);
        for (size_t i = 0; i < m_now.size(); ++i)
            if (m_before[i] < 0 && m_now[i].id)
                if (const auto found = numbers.find(m_now[i].id); found != numbers.end() && !m_used[found->second] && m_was[found->second].Group() == m_now[i].Group()) Pair(i, found->second);
    }
    void Pair(size_t now, size_t was) { m_before[now] = static_cast<int>(was); m_used[was] = true; }

    void Change(Object& object, const Placed& was, const Placed& now, bool rigged)
    {
        auto& sprite = *object.GetComponent<Sprite>();
        if (std::abs(was.alpha - now.alpha) > Same) { sprite.alpha = now.alpha; Count(m_changed, now); }
        if (was.blend != now.blend) { sprite.blend = now.blend; Count(m_changed, now); }
        const glm::vec2 wasLow = was.place - was.size * .5f, nowLow = now.place - now.size * .5f;
        const bool resized = glm::any(glm::greaterThan(glm::abs(was.size - now.size), glm::vec2(Same)));
        if (glm::any(glm::greaterThan(glm::abs(was.place - now.place), glm::vec2(Same)))) Count(m_moved, now);
        else if (!resized) return;
        const glm::vec2 pivot(sprite.flipX ? 1.f - sprite.pivotX : sprite.pivotX, sprite.flipY ? 1.f - sprite.pivotY : sprite.pivotY);
        const glm::vec2 origin = wasLow + pivot * was.size;
        if (rigged)
        {
            // The object is a bone, which clips and controls move: it stays, and the image is held at another point.
            const glm::vec2 held = (origin - nowLow) / glm::max(now.size, glm::vec2(1e-6f));
            sprite.pivotX = sprite.flipX ? 1.f - held.x : held.x;
            sprite.pivotY = sprite.flipY ? 1.f - held.y : held.y;
        }
        else
        {
            const glm::vec2 by = nowLow + pivot * now.size - origin;
            object.transform.position += glm::vec3(glm::inverse(Within(m_root, object.Parent)) * glm::vec4(by, 0.f, 0.f));
        }
        auto* warp = object.GetComponent<SpriteWarp>();
        if (!warp || !resized) return;
        // Something drawn on to it, or taken off: the rest goes on moving as it did. Moved elsewhere as well: the shapes fit the new size.
        const glm::vec2 shared = glm::max(glm::min(wasLow + was.size, nowLow + now.size) - glm::max(wasLow, nowLow), glm::vec2(0.f));
        if (shared.x * shared.y >= .5f * std::min(was.size.x * was.size.y, now.size.x * now.size.y)) warp->SetFrame((nowLow - wasLow) / was.size, now.size / was.size);
    }

    float Depth(const Object& object) const { return Within(m_root, &object)[3].z; }
    void SetDepth(Object& object, float depth)
    {
        glm::vec4 at = Within(m_root, &object)[3];
        at.z = depth;
        object.transform.position = glm::vec3(glm::inverse(Within(m_root, object.Parent)) * at);
    }

    void Reorder(bool rigged)
    {
        std::vector<Object*> order;
        int last = -1;
        for (size_t i = 0; i < m_now.size(); ++i)
        {
            const auto* was = Before(i);
            if (!was || was->Group() || was->gone || !m_now[i].object) continue;
            reordered = reordered || m_before[i] < last;
            last = std::max(last, m_before[i]);
            order.push_back(m_now[i].object);
        }
        if (!reordered) return;
        std::vector<float> depths;
        for (const auto* object : order) depths.push_back(Depth(*object));
        std::sort(depths.begin(), depths.end(), std::greater<>());
        std::unordered_set<const Object*> touched;
        for (size_t i = 0; i < order.size(); ++i)
            if (std::abs(Depth(*order[i]) - depths[i]) > 1e-6f) { SetDepth(*order[i], depths[i]); touched.insert(order[i]); }
        auto* skeleton = m_root.GetComponent<Engine::Components::Skeleton>();
        const auto* model = m_root.GetComponent<Engine::Components::Model>();
        if (!rigged || !model) return;
        const auto& nodes = model->ResolveNodes();
        for (size_t joint = 0; joint < std::min(skeleton->jointNodes.size(), skeleton->inverseBindMatrices.size()); ++joint)
            if (const auto node = skeleton->jointNodes[joint]; node < nodes.size() && touched.count(nodes[node]))
                skeleton->inverseBindMatrices[joint] = glm::inverse(nodes[node]->transform.GetWorldMatrix()) * m_root.transform.GetWorldMatrix();
        skeleton->MarkConfigurationDirty();
    }

    std::string FreeName(const std::string& wanted)
    {
        std::string name = wanted;
        for (int number = 2; !m_names.insert(PsdLayerWriter::Lower(name)).second; ++number) name = wanted + " " + std::to_string(number);
        return name;
    }

    // Beside its neighbour in the drawing, which may be in a group that the rig made.
    Object* ParentFor(size_t index)
    {
        const auto& layer = m_now[index];
        for (size_t step = 1; step < m_now.size(); ++step)
            for (const bool below : { true, false })
            {
                if (below ? step > index : index + step >= m_now.size()) continue;
                const auto& other = m_now[below ? index - step : index + step];
                if (!other.Group() && !other.gone && other.object && other.group == layer.group) return other.object->Parent;
            }
        return GroupObject(layer.group);
    }
    Object* GroupObject(const std::string& key)
    {
        if (key.empty()) return &m_root;
        const auto found = std::find_if(m_now.begin(), m_now.end(), [&](const Placed& layer) { return layer.Group() && layer.key == key; });
        if (found == m_now.end()) return &m_root;
        if (found->object) return found->object;
        auto* parent = GroupObject(found->group);
        found->name = FreeName(found->name);
        found->object = ModelAssetWriterSupport::AddChild(*m_root.GetScene(), parent, found->name);
        found->object->transform.position = glm::vec3(glm::vec2(glm::inverse(Within(m_root, parent)) * glm::vec4(found->place, 0.f, 1.f)), 0.f);
        found->object->enabled = found->visible;
        return found->object;
    }

    void New(size_t index, const fs::path& folder, float pixelsPerUnit)
    {
        auto& layer = m_now[index];
        // Between the layers it was drawn between.
        const auto next = [&](int step) -> const Object*
        {
            for (int i = static_cast<int>(index) + step; i >= 0 && i < static_cast<int>(m_now.size()); i += step)
                if (const auto& other = m_now[static_cast<size_t>(i)]; !other.Group() && other.object && !other.gone) return other.object;
            return nullptr;
        };
        const auto* below = next(-1);
        const auto* above = next(1);
        const float depth = below && above ? (Depth(*below) + Depth(*above)) * .5f : below ? Depth(*below) - PsdLayerWriter::LayerStep : above ? Depth(*above) + PsdLayerWriter::LayerStep : 0.f;
        auto* parent = ParentFor(index);
        const fs::path staged = layer.image;
        fs::path image = folder / layer.file;
        std::error_code ignored;
        const auto taken = [&] { return fs::exists(image, ignored) || std::any_of(images.begin(), images.end(), [&](const File& file) { return file.to == image; }); };
        for (int number = 2; taken(); ++number) image = folder / (fs::path(layer.file).stem().string() + "_" + std::to_string(number) + ".png");
        layer.name = FreeName(layer.name);
        layer.file = image.filename().string();
        layer.image = image.generic_string();
        images.push_back({ staged, image, true });
        auto* object = ModelAssetWriterSupport::AddChild(*m_root.GetScene(), parent, layer.name);
        object->transform.position = glm::vec3(glm::inverse(Within(m_root, parent)) * glm::vec4(layer.place, depth, 1.f));
        object->enabled = layer.visible;
        auto* sprite = object->AddComponent<Sprite>();
        sprite->image = layer.image;
        sprite->pixelsPerUnit = pixelsPerUnit;
        sprite->lit = false;
        sprite->alpha = layer.alpha;
        sprite->blend = layer.blend;
        layer.object = object;
        added.push_back(layer.name);
    }

    void Clips()
    {
        const auto at = [&](const std::string& key) { return std::find_if(m_now.begin(), m_now.end(), [&](const Placed& layer) { return layer.key == key; }); };
        for (size_t i = 0; i < m_now.size(); ++i)
        {
            auto& layer = m_now[i];
            if (layer.Group() || !layer.object) continue;
            const auto* was = Before(i);
            const auto mask = layer.clip.empty() ? m_now.end() : at(layer.clip);
            if (was)
            {
                // The same one as before, perhaps under another name.
                const auto* before = mask == m_now.end() ? nullptr : Before(static_cast<size_t>(mask - m_now.begin()));
                if (was->clip == (before ? before->key : layer.clip)) continue;
                Count(m_changed, layer);
            }
            Object* object = mask == m_now.end() ? nullptr : mask->object;
            if (was || object) layer.object->GetComponent<Sprite>()->SetClip(object);
        }
    }

    Object& m_root;
    std::vector<Placed> m_was;
    std::vector<Placed>& m_now;
    std::vector<int> m_before;      // for each layer of now, its place in m_was, or -1
    std::vector<bool> m_used;
    std::unordered_map<std::string, std::vector<Object*>> m_images;
    std::unordered_map<std::string, Object*> m_named;
    std::unordered_set<std::string> m_names, m_moved, m_changed;
};

std::string List(const std::vector<std::string>& names)
{
    std::string text;
    for (size_t i = 0; i < names.size() && i < 8; ++i) text += (i ? ", " : "") + names[i];
    return names.size() > 8 ? text + " and " + std::to_string(names.size() - 8) + " more" : text;
}
}

Engine::Model::ModelImportResult PsdImporter::Update(const std::string& prefabPath, const std::string& changedSource)
{
    Engine::Model::ModelImportResult result;
    std::vector<fs::path> written;
    try
    {
        const fs::path prefab = fs::absolute(prefabPath);
        auto record = Engine::Core::AssetRecord::Load(prefab);
        const auto text = [&](const char* key) { const auto found = record->importSettings.find(key); const auto* value = found == record->importSettings.end() ? nullptr : std::get_if<std::string>(&found->second); return value ? *value : std::string(); };
        if (!record || text("importer") != "psd") throw std::runtime_error(prefab.filename().string() + " was not imported from a layered drawing.");
        glm::vec2 canvas(0.f);
        auto was = PsdLayerWriter::Load(text(PsdLayerWriter::RecordKey), canvas);
        if (was.empty()) throw std::runtime_error("The import did not keep where the layers of this prefab were. Import the drawing as a new prefab.");
        std::string source = changedSource.empty() ? record->sourcePath : changedSource;
        std::error_code ignored;
        // A project that was moved or copied: the drawing may lie beside the prefab, or its folder.
        const auto name = fs::path(source).filename();
        for (const auto& beside : { prefab.parent_path() / name, prefab.parent_path().parent_path() / name })
            if (changedSource.empty() && !fs::is_regular_file(source, ignored) && fs::is_regular_file(beside, ignored)) source = beside.string();
        if (!fs::is_regular_file(source, ignored)) throw std::runtime_error("There is no file " + source + ". Name the drawing if it is somewhere else now.");
        const auto file = PsdFile::Load(fs::path(source));
        AssetJobCheckpoint(.05f);

        auto options = Options::From(record->importSettings);
        const Staging staging;
        PsdLayerWriter writer(file, options, source, staging.path);
        writer.Root("Drawing");
        if (!writer.Sprites()) throw std::runtime_error("There is nothing on the layers of this file.");

        Engine::Scene::Scene scene;
        auto* root = Engine::Serialization::SceneSerializer::InstantiatePrefab(scene, prefab.string());
        if (!root) throw std::runtime_error("Could not read " + prefab.string() + ".");
        auto now = writer.Layers();
        for (auto& layer : now) layer.object = nullptr;     // those of the writer's scene
        Merge update(*root, std::move(was), now);
        const glm::vec2 size(file.width, file.height);
        const float scale = update.FitCanvas(canvas, size);
        options.pixelsPerUnit *= scale;
        update.Apply(prefab.parent_path() / "Layers", scale, options.pixelsPerUnit);

        std::string note;
        const auto say = [&](const std::string& line) { if (!line.empty()) note += (note.empty() ? "" : "\n") + line; };
        auto* rig = root->GetComponent<Engine::Components::ControlRig>();
        if (rig && !update.added.empty() && !root->GetComponentsInChildren<SpriteWarp>(false).empty())
        {
            std::unordered_map<const Object*, glm::vec2> sizes;
            for (const auto& layer : now) if (layer.object && !layer.Group()) sizes[layer.object] = layer.size;
            Engine::Components::SpriteRigBuilder::Settings settings;
            settings.sizeOf = [&](const Sprite& sprite)
            {
                const auto found = sizes.find(sprite.Owner);
                return found != sizes.end() ? found->second : PngSize(Engine::Components::Mesh::ResolveFilePath(sprite.image)) / std::max(sprite.pixelsPerUnit, .01f);
            };
            say("The new layers in the rig: " + Engine::Components::SpriteRigBuilder::Build(*rig, settings).message);
        }

        // All or nothing up to here; then the images, and the prefab last.
        AssetJobCheckpoint(.9f);
        if (currentAssetJob) currentAssetJob->committing.store(true, std::memory_order_release);
        const auto beside = [](const fs::path& path) { return fs::path(path.string() + ".new"); };
        for (const auto& image : update.images)
        {
            fs::create_directories(image.to.parent_path());
            fs::copy_file(image.from, beside(image.to), fs::copy_options::overwrite_existing);
            written.push_back(beside(image.to));
        }
        for (const auto& image : update.images)
        {
            fs::rename(beside(image.to), image.to);
            if (image.isNew) Engine::Core::AssetRecord::Ensure(image.to, source, { { "importer", std::string("psd-layer") } });
        }
        if (!Engine::Serialization::SceneSerializer::SavePrefab(*root, prefab.string())) throw std::runtime_error("Could not save prefab: " + prefab.string());
        for (const auto& [key, value] : options.Save()) record->importSettings[key] = value;
        record->importSettings[PsdLayerWriter::RecordKey] = PsdLayerWriter::Save(now, size);
        record->sourcePath = fs::path(source).generic_string();
        if (!record->Save(prefab)) throw std::runtime_error("Could not save the import record of " + prefab.string());
        AssetJobCheckpoint(1.f);

        std::vector<std::string> did;
        const auto count = [&](size_t number, const char* one, const char* more) { if (number) did.push_back(std::to_string(number) + (number == 1 ? one : more)); };
        count(update.drawn, " image drawn anew", " images drawn anew");
        count(update.moved, " layer moved", " layers moved");
        count(update.changed, " layer with other settings", " layers with other settings");
        count(update.added.size(), " new layer", " new layers");
        count(update.left.size(), " layer gone", " layers gone");
        std::string summary;
        for (const auto& one : did) summary += (summary.empty() ? "" : ", ") + one;
        if (update.reordered) summary += (summary.empty() ? "" : ", ") + std::string("another order");
        result.message = summary.empty() ? "Nothing in the drawing has changed." : "Updated " + prefab.filename().string() + ": " + summary + ".";
        if (!update.added.empty()) say("New: " + List(update.added));
        if (!update.left.empty()) say("No longer in the drawing, so switched off: " + List(update.left));
        if (!update.missing.empty()) say("Not in the prefab any more, so left out: " + List(update.missing));
        if (update.reordered && root->GetComponent<Engine::Components::AnimationManager>()) say("The order of the layers changed. A clip with keys on a layer's position keeps the old one while it plays.");
        if (scale != 1.f) say("The drawing is " + std::to_string(scale).substr(0, 4) + " times as large in pixels; the character keeps its size.");
        say(writer.notes.Text());
        result.success = true;
        result.prefabPath = result.primaryAssetPath = prefab.generic_string();
        result.outputDirectory = prefab.parent_path().generic_string();
        result.note = std::move(note);
        Engine::Core::EngineLog(Engine::Core::EngineLogLevel::Info, "[Import] " + result.message);
    }
    catch (const std::exception& error)
    {
        std::error_code ignored;
        for (const auto& path : written) fs::remove(path, ignored);
        result.message = error.what();
    }
    return result;
}
}
