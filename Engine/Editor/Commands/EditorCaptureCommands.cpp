#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Commands/ImageCompare.h"
#include "Editor/Core/Paint/PngPaintWriter.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/GameView.h"
#include "Editor/Core/View/Views/Scene/SceneCameraController.h"
#include "Editor/Core/View/Views/SceneView.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorViewState.h"

#include <algorithm>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::Camera;
namespace fs = std::filesystem;

namespace
{
// Frames a view may take to appear or to be drawn before the capture gives up.
constexpr int PatienceFrames = 600;

// One capture over several frames. What it changes for the picture (the view's
// size, the Scene View's camera, the front tab) is put back when it ends,
// also when the caller goes away.
struct Capture
{
    EditorCommandContext& context;
    View* view = nullptr;
    fs::path path;
    int frames = 4, shown = 0, waited = 0;
    bool loading = true;                // until everything in view has streamed in
    double loadingSeconds = 0.;         // how long to wait for it at most
    LoadingWait load;
    std::string missing;                // what had not loaded by then
    bool requested = false, resized = false;
    View* behind = nullptr;             // was in front before
    Camera* camera = nullptr;           // the Scene View's, when a viewpoint replaced its pose
    Camera::Pose pose;

    explicit Capture(EditorCommandContext& editor) : context(editor) {}
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;

    bool IsAlive(const View* panel) const
    {
        for (const auto& candidate : context.state.GetPanels()) if (candidate.get() == panel) return true;
        return false;
    }
    void SetSize(uint32_t width, uint32_t height)
    {
        auto* renderer = context.state.GetRenderer();
        // Frames in flight still draw into the old image.
        renderer->WaitIdle();
        view->SetFixedRenderSize(renderer->GetNativeDeviceHandle(), width, height);
        resized = width != 0;
    }
    ~Capture()
    {
        if (!view || !IsAlive(view)) return;
        if (resized) SetSize(0, 0);
        if (camera) camera->SetWorldPose(pose);
        if (behind && IsAlive(behind) && !behind->IsRenderVisible()) Show(*behind);
    }
    static void Show(View& panel)
    {
        panel.SetOpen(true);
        if (auto* scene = dynamic_cast<SceneView*>(&panel)) scene->RequestFocusOnNextDraw();
        else if (auto* game = dynamic_cast<GameView*>(&panel)) game->RequestFocusOnNextDraw();
    }

    std::optional<CommandResult> Update()
    {
        if (!IsAlive(view)) return CommandResult::Failure("The view was closed during the capture.");
        if (!requested)
        {
            if (!view->IsRenderVisible())
            {
                if (waited++ == 0) Show(*view);
                if (waited > PatienceFrames) return CommandResult::Failure("The panel did not come to the front.");
                return std::nullopt;
            }
            if (loading)
            {
                if (!load.IsDone(context) && load.Seconds() < loadingSeconds) return std::nullopt;
                if (load.Seconds() >= loadingSeconds) missing = load.Status();
                loading = false;
            }
            if (shown++ < frames) return std::nullopt;
            view->RequestPixels();
            requested = true;
            waited = 0;
            return std::nullopt;
        }
        if (!view->HasPixels())
        {
            if (++waited > PatienceFrames)
                return CommandResult::Failure("The view was not drawn. Is the editor window minimized?");
            return std::nullopt;
        }
        return Save();
    }

    CommandResult Save()
    {
        context.state.GetRenderer()->WaitIdle();
        std::vector<uint8_t> rgba;
        uint32_t width = 0, height = 0;
        if (!view->TakePixels(rgba, width, height)) return CommandResult::Failure("The image could not be read back from the GPU.");
        for (size_t alpha = 3; alpha < rgba.size(); alpha += 4) rgba[alpha] = 255;
        std::error_code ignored;
        if (path.has_parent_path()) fs::create_directories(path.parent_path(), ignored);
        std::string error;
        if (!Paint::SavePng(path, width, height, rgba, error))
            return CommandResult::Failure("Could not write " + path.generic_string() + ": " + error);
        const std::string file = fs::absolute(path, ignored).lexically_normal().string();
        const std::string text = file + "  (" + std::to_string(width) + "x" + std::to_string(height) + ")";
        if (context.state.GetConsole())
            context.state.GetConsole()->AddLog(missing.empty() ? ConsoleView::Level::Info : ConsoleView::Level::Warning,
                "[Capture] Saved " + text + (missing.empty() ? "" : " while still loading " + missing));
        JsonValue data = JsonValue::MakeObject();
        data.Set("loaded", JsonValue(missing.empty()));
        data.Set("path", JsonValue(file));
        data.Set("width", JsonValue(static_cast<int>(width)));
        data.Set("height", JsonValue(static_cast<int>(height)));
        if (!missing.empty())
        {
            CommandResult result = CommandResult::Failure("Saved " + text + ", but after " +
                std::to_string(static_cast<int>(loadingSeconds)) + " s it was still loading " + missing +
                ". Give more time with --load-seconds.");
            result.data = std::move(data);
            return result;
        }
        return CommandResult::Success("Saved " + text, std::move(data));
    }
};

CommandOutcome Run(EditorCommandContext& context, const CommandArguments& arguments, bool game)
{
    auto capture = std::make_shared<Capture>(context);
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    if (context.state.IsSceneLoadPending()) return CommandResult::Failure("A scene is still loading. 'engine wait' waits for it.");

    const int width = arguments.Integer("width"), height = arguments.Integer("height");
    if (arguments.Has("width") != arguments.Has("height")) return CommandResult::Failure("Give --width and --height together.", UsageError);
    if (arguments.Has("width") && (width < 16 || height < 16 || width > 7680 || height > 4320))
        return CommandResult::Failure("The size must be 16x16 to 7680x4320.", UsageError);
    capture->frames = arguments.Integer("frames", capture->frames);
    if (capture->frames < 1 || capture->frames > 100000) return CommandResult::Failure("--frames must be 1 to 100000.", UsageError);

    capture->loading = !arguments.Flag("as-is");
    capture->loadingSeconds = arguments.Integer("load-seconds", 300);
    if (capture->loadingSeconds < 1) return CommandResult::Failure("--load-seconds must be at least 1.", UsageError);

    // Without a name, one file for each view and scene, replaced every time.
    const fs::path sceneFile = fs::u8path(context.state.GetCurrentScenePath());
    capture->path = arguments.Has("path")
        ? fs::path(context.ResolvePath(arguments.String("path"), arguments.callerDirectory))
        : fs::path(".local") / "captures" / ((sceneFile.empty() ? std::string("scene") : sceneFile.stem().string()) +
            (game ? "_game.png" : "_scene.png"));
    if (capture->path.extension().empty()) capture->path += ".png";
    if (capture->path.extension() != ".png") return CommandResult::Failure("Captures are .png files.", UsageError);
    std::error_code ignored;
    if (arguments.Has("path") && fs::exists(capture->path, ignored) && !arguments.Flag("yes"))
        return CommandResult::Failure(capture->path.generic_string() + " already exists. Add --yes to replace it.", UsageError);

    SceneView* sceneView = game ? nullptr : CommandSceneView(context, error);
    if (!error.empty()) return CommandResult::Failure(error);
    View* view = sceneView;
    for (const auto& panel : context.state.GetPanels())
        if (auto* gameView = dynamic_cast<GameView*>(panel.get()))
        {
            if (game && !view) view = gameView;
            else if (!game && gameView->IsOpen() && gameView->IsRenderVisible()) capture->behind = gameView;
        }
        else if (auto* other = dynamic_cast<SceneView*>(panel.get());
            game && other && other->IsOpen() && other->IsRenderVisible()) capture->behind = other;
    if (!view) return CommandResult::Failure("There is no Game view.");

    if (arguments.Has("viewpoint"))
    {
        const auto* object = FindObject(*scene, arguments.String("viewpoint"), error);
        if (!object) return CommandResult::Failure(error);
        const auto* viewpoint = object->GetComponent<Camera>();
        auto* camera = scene->editorCamera.GetComponent<Camera>();
        if (!viewpoint || !camera)
            return CommandResult::Failure(ObjectPath(*object) + " has no Camera. 'engine view viewpoints' lists the scene's.");
        capture->pose = camera->GetWorldPose();
        SceneCameraController::MoveToViewpoint(*scene, *viewpoint);
        capture->camera = camera;
    }
    // From here on the capture puts the view back.
    capture->view = view;
    if (arguments.Has("width")) capture->SetSize(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    return CommandOutcome::Poll([capture] { return capture->Update(); });
}

bool ReadImage(const fs::path& path, std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height)
{
    const auto image = Engine::Components::Texture::DecodeDetached(path.string(), false);
    if (!image || !image->HasPixels()) return false;
    width = image->GetWidth();
    height = image->GetHeight();
    const size_t bytes = static_cast<size_t>(width) * height * 4u;
    if (!bytes || image->GetPixels().size() < bytes) return false;
    rgba.assign(image->GetPixels().begin(), image->GetPixels().begin() + bytes);
    return true;
}

CommandOutcome Compare(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::vector<uint8_t> images[2], picture;
    uint32_t width[2]{}, height[2]{};
    const char* names[]{ "first", "second" };
    for (int index = 0; index < 2; ++index)
    {
        const fs::path path = context.ResolvePath(arguments.String(names[index]), arguments.callerDirectory);
        std::error_code ignored;
        if (!fs::is_regular_file(path, ignored)) return CommandResult::Failure("Image not found: " + path.generic_string());
        if (!ReadImage(path, images[index], width[index], height[index]))
            return CommandResult::Failure("Could not read " + path.generic_string() + " as an image.");
    }
    const auto size = [&](int index) { return std::to_string(width[index]) + "x" + std::to_string(height[index]); };
    if (width[0] != width[1] || height[0] != height[1])
        return CommandResult::Failure("The images have different sizes, " + size(0) + " and " + size(1) +
            ". Capture both with the same --width and --height.");
    const int threshold = arguments.Integer("threshold", 8);
    const bool wanted = arguments.Has("output");
    const fs::path output = wanted ? fs::path(context.ResolvePath(arguments.String("output"), arguments.callerDirectory)) : fs::path();
    std::error_code ignored;
    if (wanted && output.extension() != ".png") return CommandResult::Failure("--output must be a .png file.", UsageError);
    if (wanted && fs::exists(output, ignored) && !arguments.Flag("yes"))
        return CommandResult::Failure(output.generic_string() + " already exists. Add --yes to replace it.", UsageError);

    const ImageDifference difference = CompareImages(images[0], images[1], width[0], height[0], threshold,
        wanted ? &picture : nullptr, arguments.Number("gain", 4.));
    const auto rounded = [](double value) { return std::round(value * 1e4) / 1e4; };
    JsonValue data = JsonValue::MakeObject();
    data.Set("mean", JsonValue(rounded(difference.mean)));
    data.Set("maximum", JsonValue(difference.maximum));
    data.Set("changedPercent", JsonValue(rounded(difference.changed * 100.)));
    std::string text = difference.maximum == 0 ? "The images are the same."
        : "Difference: mean " + NumberText(rounded(difference.mean)) + ", maximum " + std::to_string(difference.maximum) +
            " of 255; " + NumberText(rounded(difference.changed * 100.)) + "% of the pixels differ by more than " +
            std::to_string(threshold) + ".";
    if (difference.right >= difference.left)
    {
        JsonValue area = JsonValue::MakeArray();
        for (const uint32_t edge : { difference.left, difference.top, difference.right, difference.bottom })
            area.Push(JsonValue(static_cast<int>(edge)));
        text += "\nThey are within " + std::to_string(difference.left) + "," + std::to_string(difference.top) + " to " +
            std::to_string(difference.right) + "," + std::to_string(difference.bottom) + " of " + size(0) + ".";
        data.Set("area", std::move(area));
    }
    if (wanted)
    {
        if (output.has_parent_path()) fs::create_directories(output.parent_path(), ignored);
        std::string error;
        if (!Paint::SavePng(output, width[0], height[0], picture, error))
            return CommandResult::Failure("Could not write " + output.generic_string() + ": " + error);
        const std::string file = fs::absolute(output, ignored).lexically_normal().string();
        data.Set("output", JsonValue(file));
        text += "\nSaved " + file;
    }
    if (arguments.Has("limit") && difference.mean > arguments.Number("limit"))
    {
        CommandResult result = CommandResult::Failure(text + "\nThe mean is above the limit of " +
            NumberText(arguments.Number("limit")) + ".");
        result.data = std::move(data);
        return result;
    }
    return CommandResult::Success(text, std::move(data));
}
}

void RegisterCaptureCommands()
{
    const std::vector<CommandArgument> shared{
        { "path", ArgumentType::Path, "the .png to write (default: .local/captures/<scene>_<view>.png, replaced each time)", false, true },
        { "width", ArgumentType::Integer, "the image's width (default: the panel's)" },
        { "height", ArgumentType::Integer, "the image's height" },
        { "frames", ArgumentType::Integer, "frames to draw once everything has loaded (default 4)" },
        { "load-seconds", ArgumentType::Integer, "how long terrain, trees and textures may take to load first (default 300); then it saves what there is and fails" },
        { "as-is", ArgumentType::Boolean, "do not wait for them" },
        { "yes", ArgumentType::Boolean, "replace an existing file" } };

    Command command;
    command.name = "capture.scene";
    command.help = "Saves the Scene View as a PNG, without its handles and toolbar. Selected objects show their outline: 'object select' alone clears it.";
    command.aliases = { "capture" };
    command.arguments = shared;
    command.arguments.push_back({ "viewpoint", ArgumentType::String, "take it from this scene camera; the view goes back afterwards" });
    command.examples = { "capture scene", "capture scene before.png --viewpoint Vista --width 1280 --height 720" };
    command.needsWindow = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments)
        { return Run(context, arguments, false); });

    command = {};
    command.name = "capture.game";
    command.help = "Saves the Game view as a PNG: what the player sees, in Play mode or not.";
    command.arguments = shared;
    command.examples = { "capture game", "capture game shot.png --width 1920 --height 1080" };
    command.needsWindow = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments)
        { return Run(context, arguments, true); });

    command = {};
    command.name = "capture.compare";
    command.help = "Compares two images of the same size and says how much and where they differ. Two captures of the same view differ a little at edges.";
    command.arguments = {
        { "first", ArgumentType::Path, "the image before", true, true },
        { "second", ArgumentType::Path, "the image after", true, true },
        { "output", ArgumentType::Path, "a .png that shows the difference" },
        { "gain", ArgumentType::Number, "how much the difference is brightened in it (default 4)" },
        { "threshold", ArgumentType::Integer, "a pixel counts as different above this, 0 to 255 (default 8)" },
        { "limit", ArgumentType::Number, "fail when the mean difference is above this" },
        { "yes", ArgumentType::Boolean, "replace an existing output" } };
    command.examples = { "capture compare before.png after.png --output difference.png" };
    RegisterEditorCommand(command, Compare);
}
}
