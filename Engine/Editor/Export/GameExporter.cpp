#include "pch.h"
#include "Core/Platform/WinApi.h"
#include "Editor/Export/GameExporter.h"
#include "Editor/Export/AssetPaths.h"
#include "Editor/Export/GameIcon.h"
#include "Editor/Export/LinuxSystem.h"
#include "Editor/Tools/ToolProcess.h"

#include "Core/Platform/Process.h"
#include "Core/ProjectLoader.h"
#include "Core/Serialization/BuildTargetsXml.h"
#include "Core/Serialization/Json.h"
#include "Core/UI/SystemFonts.h"
#include <pugixml.hpp>
#include <cctype>
#include <fstream>
#include <iterator>
#include <unordered_map>

#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif
#ifndef ENGINE_SHADERS_PATH
#define ENGINE_SHADERS_PATH "Engine/Core/Shaders/"
#endif

namespace Engine::Editor
{
namespace fs = std::filesystem;
using Engine::Model::BuildTargetSettings;

namespace
{
// Whether the project says itself how its export is built: presets named "export" to
// configure and to build. Without them the exporter's own options do.
bool HasExportPresets(const fs::path& projectRoot)
{
    const fs::path path = projectRoot / "CMakePresets.json";
    if (!fs::is_regular_file(path)) return false;
    const auto file = Serialization::JsonParseFile(path.string());
    const auto named = [&](const char* kind)
    {
        const auto& presets = file[kind];
        for (size_t index = 0; index < presets.ArraySize(); ++index)
            if (const auto& name = presets.ArrayAt(index)["name"]; name.IsString() && name.AsString() == "export") return true;
        return false;
    };
    return named("configurePresets") && named("buildPresets");
}

void CopyRuntimeAssets(const fs::path& source, const fs::path& destination)
{
    for (const auto& entry : fs::recursive_directory_iterator(source))
    {
        const fs::path output = destination / fs::relative(entry.path(), source);
        if (entry.is_directory())
        {
            fs::create_directories(output);
            continue;
        }
        if (!entry.is_regular_file()) continue;

        std::string extension = entry.path().extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
        if (extension == ".cpp" || extension == ".c" || extension == ".h" ||
            extension == ".hpp" || extension == ".inl")
            continue;
        fs::create_directories(output.parent_path());
        fs::copy_file(entry.path(), output, fs::copy_options::overwrite_existing);
    }
}

// A project can use the engine's own assets under the same Assets/... paths
// (cubes, trees, the default sky). Copies those it names and does not have, and
// what they name in turn, to where the exported game looks for them. A path
// that a script puts together from pieces is not found. ownFonts: the system
// may lack a font for texts that name none.
size_t CopyBorrowedEngineAssets(const fs::path& projectAssets, const fs::path& exportDirectory, bool ownFonts, std::ostream& log)
{
    const fs::path engineAssets = fs::absolute(ENGINE_ASSETS_PATH).lexically_normal();
    std::unordered_map<std::string, fs::path> available;    // lower-case relative path -> as it is written
    for (const auto& entry : fs::recursive_directory_iterator(engineAssets))
        if (entry.is_regular_file())
        {
            const fs::path relative = entry.path().lexically_relative(engineAssets);
            available.emplace(LowerCaseText(relative.generic_string()), relative);
        }

    size_t copied = 0;
    std::vector<fs::path> toRead;
    const auto borrow = [&](const std::string& name)
    {
        const auto found = available.find(LowerCaseText(fs::path(name).lexically_normal().generic_string()));
        if (found == available.end()) return;
        const fs::path relative = found->second;
        available.erase(found);     // once
        std::error_code ignored;
        if (fs::exists(projectAssets / relative, ignored)) return;
        const fs::path output = exportDirectory / "Engine" / "Core" / "Assets" / relative;
        fs::create_directories(output.parent_path());
        fs::copy_file(engineAssets / relative, output, fs::copy_options::overwrite_existing);
        log << "Engine asset: " << relative.generic_string() << '\n';
        ++copied;
        if (NamesAssets(relative)) toRead.push_back(engineAssets / relative);
    };
    borrow("Textures/Skyboxes/editor-default-sky.png");     // the renderer's own
    if (ownFonts) for (const auto& font : Engine::UI::BundledFonts()) borrow(font);
    for (const auto& entry : fs::recursive_directory_iterator(projectAssets))
        if (entry.is_regular_file() && NamesAssets(entry.path())) toRead.push_back(entry.path());

    for (size_t index = 0; index < toRead.size(); ++index)
    {
        const fs::path file = toRead[index];
        std::ifstream input(file, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        const fs::path folder = file.parent_path().lexically_relative(engineAssets);
        const bool engineFile = !folder.empty() && *folder.begin() != "..";
        ForEachAssetPath(text, [&](const std::string& name, size_t, size_t)
        {
            if (const size_t root = name.rfind("Assets/"); root != std::string::npos) { borrow(name.substr(root + 7)); return; }
            borrow(name);
            if (engineFile) borrow((folder / name).generic_string());
        });
    }
    return copied;
}

// The project file beside the game: paths inside the package, and the target's
// renderers and graphics profile as the project's own.
void WritePackagedProject(const fs::path& projectFile, const BuildTargetSettings& target)
{
    pugi::xml_document document;
    if (!document.load_file(projectFile.c_str()))
        throw std::runtime_error("Could not update the packaged project settings");
    for (auto group : document.child("Project").children("PropertyGroup"))
    {
        if (auto engine = group.child("EngineDirectory")) engine.text().set(".");
        if (auto shaders = group.child("ShadersDirectory")) shaders.text().set("Engine/Shaders/");
        if (auto build = group.child("BuildDirectory")) build.text().set("");
        group.remove_child("Libraries"); // may name a folder of this PC
        for (const char* name : { "RenderingAPI", "GameRenderingAPI" })
            if (auto api = group.child(name)) api.text().set(target.renderers.front().c_str());
        if (target.graphicsProfile != BuildTargetSettings::ProjectProfile)
            if (auto profile = group.child("GraphicsProfile"))
            {
                auto value = profile.attribute("Profile");
                if (!value) value = profile.append_attribute("Profile");
                value.set_value(target.graphicsProfile);
            }
        // More pictures than the screen shows only empty a phone's battery.
        const auto* info = Engine::Model::FindBuildTargetInfo(target.name);
        if (auto vsync = group.child("GameVsync"); vsync && info && info->IsPhone()) vsync.text().set("true");
        // Only this target: the others mean nothing to the exported game.
        if (group.child("RenderingAPI") || group.child("GameRenderingAPI"))
            Engine::Serialization::WriteBuildTargets(group, { target });
        else
            group.remove_child("BuildTargets");
    }
    if (!document.save_file(projectFile.c_str(), "  "))
        throw std::runtime_error("Could not save the packaged project settings");
}

// The renderers to compile into the game.
std::wstring RendererOptions(const BuildTargetSettings& target)
{
    std::wstring options;
    for (const auto& [option, renderer] : { std::pair{ L"ENGINE_ENABLE_DX12", "DirectX12" },
        std::pair{ L"ENGINE_ENABLE_DX11", "DirectX11" }, std::pair{ L"ENGINE_ENABLE_VULKAN", "Vulkan" },
        std::pair{ L"ENGINE_ENABLE_WEBGPU", "WebGPU" } })
        options += std::wstring(L" -D") + option + (target.HasRenderer(renderer) ? L"=ON" : L"=OFF");
    // The library is only in a game that uses it.
    options += target.window == "SDL3" ? L" -DENGINE_ENABLE_SDL3=ON" : L" -DENGINE_ENABLE_SDL3=OFF";
    return options;
}

// The program's icon as a CMake option. The project's own (ENGINE_GAME_ICON in its
// presets) stays when the target has none.
std::wstring WindowsIconOption(const fs::path& projectRoot, const BuildTargetSettings& target, const fs::path& buildDirectory)
{
    const fs::path icon = buildDirectory / "GameIcon.ico";
    if (target.icon.empty())
    {
        // CMake remembers the one of an earlier export.
        std::error_code ignored;
        return fs::remove(icon, ignored) ? L" -DENGINE_GAME_ICON=" : L"";
    }
    WriteWindowsIcon(projectRoot / fs::u8path(target.icon), icon);
    return L" -DENGINE_GAME_ICON=\"" + icon.generic_wstring() + L"\"";
}

// What every target's package holds: project file, assets, shader sources and,
// from the build, the Vulkan and WebGPU shaders. Replaces the folder. Returns the number
// of engine assets copied along.
size_t PackageGame(const fs::path& projectPath, const BuildTargetSettings& target, const fs::path& buildDirectory, const fs::path& folder)
{
    const fs::path projectAssets = projectPath.parent_path() / "Assets";
    std::error_code error;
    fs::remove_all(folder, error);
    if (error) throw std::runtime_error("Could not replace " + folder.string() + ": " + error.message());
    fs::create_directories(folder / "Engine");
    fs::copy_file(projectPath, folder / projectPath.filename());
    WritePackagedProject(folder / projectPath.filename(), target);
    CopyRuntimeAssets(projectAssets, folder / "Assets");
    size_t borrowed = 0;
    {
        std::ofstream log(GameExportLog(projectPath, target.name), std::ios::app);
        borrowed = CopyBorrowedEngineAssets(projectAssets, folder, target.name != "Windows", log);
    }
    // A browser and a phone compile only what is translated already.
    if (target.name != "Web" && target.name != "Android") fs::copy(fs::path(ENGINE_SHADERS_PATH), folder / "Engine" / "Shaders", fs::copy_options::recursive);
    for (const auto& [renderer, shaders] : { std::pair{ "Vulkan", "VulkanShaders" }, std::pair{ "WebGPU", "WebGPUShaders" } })
        if (target.HasRenderer(renderer) && fs::is_directory(buildDirectory / shaders))
            fs::copy(buildDirectory / shaders, folder / shaders, fs::copy_options::recursive);
    return borrowed;
}

// packaged: where PackageGame put the files, when that is not what players get.
std::string ReadyMessage(const fs::path& projectPath, const BuildTargetSettings& target, size_t borrowed, const fs::path& packaged = {})
{
    const fs::path folder = GameExportFolder(projectPath, target.name);
    std::string message = "Game for " + target.name + " ready: " + folder.string() + " (" + std::to_string(borrowed) +
        " engine assets included, listed in export-build.log)";
    if (Engine::Core::ProjectLoader{}.LoadProject(((packaged.empty() ? folder : packaged) / projectPath.filename()).string()).showPerformanceOverlay)
        message += ". Players see the performance overlay from the first start ('Show Performance Overlay' is on in the project)";
    return message;
}

std::pair<bool, std::string> ExportWindows(const fs::path& projectPath, const BuildTargetSettings& target, GameExportProgress& progress)
{
    const fs::path projectRoot = projectPath.parent_path();
    const fs::path buildDirectory = projectRoot / "build" / "Export";
    const fs::path exportDirectory = GameExportFolder(projectPath, target.name);
    const fs::path logFile = GameExportLog(projectPath, target.name);

    progress.stage = "Configuring the Release build...";
    progress.fraction = .10f;
    const bool hasPresets = HasExportPresets(projectRoot);
    const std::wstring configure = (hasPresets ? std::wstring(L"cmake --preset export")
        : L"cmake -S \"" + projectRoot.wstring() + L"\" -B \"" + buildDirectory.wstring() +
            L"\" -G \"Visual Studio 17 2022\" -A x64 -DENGINE_PORTABLE_EXPORT=ON") + RendererOptions(target) +
        WindowsIconOption(projectRoot, target, buildDirectory);
    if (!RunExportCommand(configure, projectRoot, logFile, &progress.cancelled))
        return { false, "Export configuration failed. See " + logFile.string() };

    progress.stage = "Building the game...";
    progress.fraction = .35f;
    const std::wstring build = hasPresets ? L"cmake --build --preset export --target Game --parallel"
        : L"cmake --build \"" + buildDirectory.wstring() + L"\" --config Release --target Game --parallel";
    if (!RunExportCommand(build, projectRoot, logFile, &progress.cancelled))
        return { false, "Export build failed. See " + logFile.string() };

    const fs::path gameExecutable = buildDirectory / "Release" / "Game.exe";
    if (!fs::is_regular_file(gameExecutable))
        return { false, "Game.exe was not produced. See " + logFile.string() };
    if (progress.cancelled) return { false, "The export was stopped." };

    progress.stage = "Packaging the game, assets and shaders...";
    progress.fraction = .82f;
    const size_t borrowed = PackageGame(projectPath, target, buildDirectory, exportDirectory);
    const fs::path game = ExportedGame(projectPath, target.name);
    fs::copy_file(gameExecutable, game, fs::copy_options::overwrite_existing);
    // WebGPU's library and the runtime it was built with (cmake/WebGPU.cmake).
    if (target.HasRenderer("WebGPU"))
        for (const auto& file : fs::directory_iterator(buildDirectory / "Release" / "WebGPU"))
            if (file.path().extension() == ".dll")
                fs::copy_file(file.path(), exportDirectory / file.path().filename(), fs::copy_options::overwrite_existing);
    // DirectX: compiled here, or a player's first start would (minutes with DirectX 11).
    if (target.HasRenderer("DirectX12") || target.HasRenderer("DirectX11"))
    {
        progress.stage = "Compiling the DirectX shaders...";
        progress.fraction = .88f;
        const fs::path compiler = buildDirectory / "Release" / "ShaderPrecompile.exe";
        if (!RunExportCommand(L"\"" + compiler.wstring() + L"\" --package " +
            fs::path(Engine::Serialization::JoinRenderers(target.renderers)).wstring(), exportDirectory, logFile, &progress.cancelled))
            return { false, "The DirectX shaders were not compiled. See " + logFile.string() };
    }
    std::ofstream(exportDirectory / "README.txt", std::ios::trunc)
        << "Run " << game.filename().string() << " from this folder.\n";
    progress.fraction = 1.f;
    return { true, ReadyMessage(projectPath, target, borrowed) };
}

// Runs the target's script of tools/ in the Linux on this PC (LinuxSystem.h). Empty, or what went wrong.
std::string BuildInLinux(const fs::path& projectPath, const BuildTargetSettings& target, const fs::path& buildDirectory,
    const std::vector<std::string>& options, GameExportProgress& progress, LinuxSystem& system)
{
    const fs::path projectRoot = projectPath.parent_path(), logFile = GameExportLog(projectPath, target.name);
    progress.stage = "Starting Linux...";
    progress.fraction = .05f;
    system = FindLinuxSystem(target.name);
    if (system.name.empty())
        return "There is no Linux on this PC to build with. Install one: 'wsl --install Ubuntu-24.04' in a terminal, then 'engine target setup " + target.name + "'.";
    if (!system.missing.empty())
        return system.name + " cannot build yet (" + system.missing + "). 'engine target setup " + target.name + "' installs what it needs.";
    if (progress.cancelled) return "The export was stopped.";

    progress.stage = "Building the game in Linux...";
    progress.fraction = .10f;
    fs::create_directories(buildDirectory);
    std::vector<std::string> arguments{ "bash", LinuxPath(LinuxBuildScript(target.name)), "--project", LinuxPath(projectRoot), "--out", LinuxPath(buildDirectory) };
    if (!options.empty()) arguments.push_back("--");
    arguments.insert(arguments.end(), options.begin(), options.end());
    if (!RunExportCommand(LinuxCommand(system, arguments), projectRoot, logFile, &progress.cancelled))
        return progress.cancelled ? "The export was stopped." : "Export build failed. See " + logFile.string();
    return {};
}

// Built by the Linux on this PC, packaged here. Beside the
// folder comes an archive for players: a Windows drive has no "may be
// started" mark for files, the archive keeps it.
std::pair<bool, std::string> ExportLinux(const fs::path& projectPath, const BuildTargetSettings& target, GameExportProgress& progress)
{
    const fs::path projectRoot = projectPath.parent_path();
    const fs::path buildDirectory = projectRoot / "build" / "Linux";
    const fs::path exportDirectory = GameExportFolder(projectPath, target.name);
    const fs::path logFile = GameExportLog(projectPath, target.name);
    const std::string script = LinuxPath(LinuxBuildScript(target.name));

    LinuxSystem system;
    if (const std::string error = BuildInLinux(projectPath, target, buildDirectory,
        { "-DENGINE_PORTABLE_EXPORT=ON", target.HasRenderer("Vulkan") ? "-DENGINE_ENABLE_VULKAN=ON" : "-DENGINE_ENABLE_VULKAN=OFF",
            target.HasRenderer("WebGPU") ? "-DENGINE_ENABLE_WEBGPU=ON" : "-DENGINE_ENABLE_WEBGPU=OFF" }, progress, system); !error.empty())
        return { false, error };

    progress.stage = "Packaging the game, assets and shaders...";
    progress.fraction = .82f;
    const size_t borrowed = PackageGame(projectPath, target, buildDirectory, exportDirectory);
    const fs::path game = ExportedGame(projectPath, target.name);
    fs::copy_file(buildDirectory / "Game", game, fs::copy_options::overwrite_existing);
    const std::string name = game.filename().string();
    std::ofstream(exportDirectory / "README.txt", std::ios::trunc | std::ios::binary)
        << "Run ./" << name << " from this folder. It needs a graphics driver with Vulkan.\n"
           "If the file may not be started: chmod +x " << name << "\n";

    progress.stage = "Packing the archive...";
    progress.fraction = .92f;
    const fs::path archive = exportDirectory.parent_path() / (name + "-Linux.tar.gz");
    if (!RunExportCommand(LinuxCommand(system, { "bash", script, "--pack", LinuxPath(exportDirectory), name, LinuxPath(archive) }),
        projectRoot, logFile, &progress.cancelled))
        return { false, "The archive was not packed. See " + logFile.string() };
    progress.fraction = 1.f;
    return { true, ReadyMessage(projectPath, target, borrowed) + ". For players: " + archive.string() };
}

// The engine's Python tools: "python" on PATH, else the Windows "py" launcher.
std::wstring PythonTool(const char* name)
{
    wchar_t found[MAX_PATH];
    const bool onPath = SearchPathW(nullptr, L"python.exe", nullptr, MAX_PATH, found, nullptr) != 0;
    return (onPath ? L"python -u \"" : L"py -3 -u \"") + (LinuxBuildScript("Web").parent_path() / name).wstring() + L"\"";
}

// Built in Linux too. Its files become one download, with the page around them (tools/pack_web.py).
std::pair<bool, std::string> ExportWeb(const fs::path& projectPath, const BuildTargetSettings& target, GameExportProgress& progress)
{
    const fs::path projectRoot = projectPath.parent_path();
    const fs::path buildDirectory = projectRoot / "build" / "Web";
    const fs::path exportDirectory = GameExportFolder(projectPath, target.name);
    const fs::path logFile = GameExportLog(projectPath, target.name);
    LinuxSystem system;
    if (const std::string error = BuildInLinux(projectPath, target, buildDirectory, {}, progress, system); !error.empty())
        return { false, error };

    progress.stage = "Packaging the game, assets and shaders...";
    progress.fraction = .82f;
    const fs::path files = buildDirectory / "Files";
    const size_t borrowed = PackageGame(projectPath, target, buildDirectory, files);
    const std::string title = Engine::Core::ProjectLoader{}.LoadProject((files / projectPath.filename()).string()).name;
    std::wstring icon;
    if (!target.icon.empty())
    {
        WriteIconPng(projectRoot / fs::u8path(target.icon), 192, buildDirectory / "icon.png");
        icon = L" --icon \"" + (buildDirectory / "icon.png").wstring() + L"\"";
    }
    if (!RunExportCommand(PythonTool("pack_web.py") + L" --files \"" + files.wstring() + L"\" --program \"" + buildDirectory.wstring() +
        L"\" --out \"" + exportDirectory.wstring() + L"\" --page \"" + (projectRoot / "Web").wstring() + L"\"" + icon + L" --title " +
        QuoteToolArgument(fs::u8path(title.empty() ? projectPath.stem().u8string() : title).wstring()), projectRoot, logFile, &progress.cancelled))
        return { false, "The page was not put together. See " + logFile.string() };
    progress.fraction = 1.f;
    return { true, ReadyMessage(projectPath, target, borrowed, files) + ". 'engine target run Web' plays it here; for players, upload the folder" };
}

// The app id of the target, or of a test build of a project that has none.
std::string AndroidAppId(const fs::path& projectPath, const BuildTargetSettings& target)
{
    return target.appId.empty() ? Engine::Model::TestAppId(projectPath.stem().string()) : target.appId;
}

// Built in Linux too, and put together to an app there (tools/pack_android.py).
std::pair<bool, std::string> ExportAndroid(const fs::path& projectPath, const BuildTargetSettings& target, GameExportProgress& progress)
{
    const fs::path projectRoot = projectPath.parent_path();
    const fs::path buildDirectory = projectRoot / "build" / "Android";
    const fs::path exportDirectory = GameExportFolder(projectPath, target.name);
    const fs::path logFile = GameExportLog(projectPath, target.name);
    const std::string id = AndroidAppId(projectPath, target);
    if (const std::string problem = Engine::Model::AppIdProblem(id); !problem.empty()) return { false, problem };
    LinuxSystem system;
    if (const std::string error = BuildInLinux(projectPath, target, buildDirectory, {}, progress, system); !error.empty())
        return { false, error };

    progress.stage = "Packaging the game, assets and shaders...";
    progress.fraction = .82f;
    const fs::path files = buildDirectory / "Files";
    const size_t borrowed = PackageGame(projectPath, target, buildDirectory, files);
    const auto project = Engine::Core::ProjectLoader{}.LoadProject((files / projectPath.filename()).string());
    std::vector<std::string> arguments{ "bash", LinuxPath(LinuxBuildScript(target.name)), "--pack",
        "--files", LinuxPath(files), "--program", LinuxPath(buildDirectory), "--out", LinuxPath(ExportedGame(projectPath, target.name)),
        "--id", id, "--title", project.name.empty() ? projectPath.stem().u8string() : project.name, "--orientation", target.orientation,
        "--page", LinuxPath(projectRoot / "Android") };
    if (!project.version.empty()) arguments.insert(arguments.end(), { "--version-name", project.version });
    if (!target.icon.empty())
    {
        WriteIconPng(projectRoot / fs::u8path(target.icon), 432, buildDirectory / "icon.png");
        arguments.insert(arguments.end(), { "--icon", LinuxPath(buildDirectory / "icon.png") });
    }
    std::error_code ignored;
    const fs::path signing = AndroidSigningFile(id);
    const bool isSigned = fs::is_regular_file(signing, ignored);
    if (isSigned) arguments.insert(arguments.end(), { "--signing", LinuxPath(signing) });
    fs::remove_all(exportDirectory, ignored);
    fs::create_directories(exportDirectory);
    if (!RunExportCommand(LinuxCommand(system, arguments), projectRoot, logFile, &progress.cancelled))
        return { false, progress.cancelled ? "The export was stopped." : "The app was not put together. See " + logFile.string() };
    progress.fraction = 1.f;
    std::string message = ReadyMessage(projectPath, target, borrowed, files) + ". App id " + id;
    if (target.appId.empty()) message += " (a stand-in: set one in Preferences > Build Targets before anybody else gets the game)";
    message += isSigned ? ", signed with the key in " + signing.string()
        : ", a test build; one to publish is signed with your key, named in " + signing.string() + " (keystore=, alias=, password=, one a line)";
    return { true, message + ". 'engine target run Android' starts it on a phone or in the emulator" };
}
}

fs::path AndroidSigningFile(const std::string& appId)
{
    return Engine::Core::LocalDataFolder() / "AndroidSigning" / (appId + ".txt");
}

fs::path GameExportFolder(const fs::path& projectFile, const std::string& target)
{
    return projectFile.parent_path() / "Export" / target;
}

fs::path GameExportLog(const fs::path& projectFile, const std::string&)
{
    return projectFile.parent_path() / "export-build.log";
}

fs::path ExportedGame(const fs::path& projectFile, const std::string& target)
{
    if (target == "Web") return GameExportFolder(projectFile, target) / "index.html";
    if (target == "Android") return GameExportFolder(projectFile, target) / (projectFile.stem().string() + ".apk");
    return GameExportFolder(projectFile, target) / (projectFile.stem().string() + (target == "Windows" ? ".exe" : ""));
}

std::pair<bool, std::string> ExportGame(const fs::path& projectFile, const BuildTargetSettings& settings, GameExportProgress& progress)
{
    try
    {
        const auto* info = Engine::Model::FindBuildTargetInfo(settings.name);
        if (!info) return { false, "Unknown build target " + settings.name + "." };
        if (!info->notReady.empty()) return { false, info->notReady };
        BuildTargetSettings target = settings;
        target.Normalize();
        const fs::path projectPath = fs::weakly_canonical(projectFile);
        std::ofstream(GameExportLog(projectPath, target.name), std::ios::trunc)
            << "Exporting " << projectPath.string() << " for " << target.name << " with "
            << Engine::Serialization::JoinRenderers(target.renderers) << '\n';
        const auto problems = FindAssetCaseProblems({ projectPath.parent_path() / "Assets" }, projectPath.parent_path() / "Assets",
            fs::absolute(ENGINE_ASSETS_PATH).lexically_normal());
        {
            std::ofstream log(GameExportLog(projectPath, target.name), std::ios::app);
            for (const auto& problem : problems)
                log << "Upper and lower case: " << problem.file.string() << ':' << problem.line << "  " << problem.written << " -> " << problem.actual << '\n';
        }
        auto result = target.name == "Linux" ? ExportLinux(projectPath, target, progress)
            : target.name == "Web" ? ExportWeb(projectPath, target, progress)
            : target.name == "Android" ? ExportAndroid(projectPath, target, progress) : ExportWindows(projectPath, target, progress);
        // Windows finds them; the others start without these assets.
        if (!problems.empty() && target.name != "Windows")
            result.second += ". " + std::to_string(problems.size()) + " assets are written in other upper or lower case than their files (first: " +
                problems.front().written + ") and are missing in this game: 'engine asset check-paths --fix'.";
        return result;
    }
    catch (const std::exception& error)
    {
        return { false, std::string("Export failed: ") + error.what() };
    }
}

std::string RunExportedGame(const fs::path& projectFile, const std::string& target)
{
    const fs::path game = ExportedGame(projectFile, target);
    std::error_code ignored;
    if (!fs::is_regular_file(game, ignored)) return "There is no exported game at " + game.string() + ". Export it first.";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    std::wstring command = L"\"" + game.wstring() + L"\"";
    DWORD flags = 0;
    if (target == "Linux")
    {
        // Its window comes up on this desktop (WSLg).
        const LinuxSystem system = FindLinuxSystem(target);
        if (system.name.empty()) return "There is no Linux on this PC to start it with ('wsl --install Ubuntu-24.04').";
        command = LinuxCommand(system, { "./" + game.filename().string() }, game.parent_path());
        flags = CREATE_NO_WINDOW;
    }
    if (target == "Android")
    {
        // Installing takes a while, a first start of the emulator minutes; it goes on by itself.
        const auto project = Engine::Core::ProjectLoader{}.LoadProject(projectFile.string());
        const auto* settings = Engine::Model::FindBuildTarget(project.buildTargets, target);
        const LinuxSystem system = FindLinuxSystem(target);
        if (system.name.empty()) return "There is no Linux on this PC to start it with ('wsl --install Ubuntu-24.04').";
        command = LinuxCommand(system, { "bash", LinuxPath(LinuxBuildScript(target)), "--run", LinuxPath(game),
            AndroidAppId(projectFile, settings ? *settings : BuildTargetSettings{}) });
        flags = CREATE_NO_WINDOW;
    }
    if (target == "Web")
    {
        // Browsers open no game from a file. The server ends with the editor, and before the
        // next one: saved games belong to the address, so that stays the same.
        static HANDLE servers = nullptr;
        if (servers) CloseHandle(servers);
        servers = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(servers, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        command = PythonTool("serve_web.py") + L" \"" + game.parent_path().wstring() + L"\" --open";
        if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
            game.parent_path().c_str(), &startup, &process))
            return "Python, which serves the page, did not start (error " + std::to_string(GetLastError()) + ").";
        AssignProcessToJobObject(servers, process.hProcess);
        ResumeThread(process.hThread);
        const bool ended = WaitForSingleObject(process.hProcess, 1500) == WAIT_OBJECT_0;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return ended ? "The page could not be served; try it by hand: python tools/serve_web.py \"" + game.parent_path().string() + "\"" : std::string();
    }
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, flags, nullptr,
        game.parent_path().c_str(), &startup, &process))
        return "Could not start " + game.string() + " (error " + std::to_string(GetLastError()) + ").";
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return {};
}

bool RunExportCommand(const std::wstring& command, const fs::path& workingDirectory, const fs::path& logFile,
    const std::atomic<bool>* cancelled)
{
    HANDLE log = CreateFileW(logFile.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log == INVALID_HANDLE_VALUE) return false;
    SetHandleInformation(log, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = log;
    startup.hStdError = log;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION process{};
    std::wstring mutableCommand = command;
    const BOOL created = CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr,
        TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, workingDirectory.c_str(), &startup, &process);
    CloseHandle(log);
    if (!created) return false;

    // Stopping it must also stop the compilers it started.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) AssignProcessToJobObject(job, process.hProcess);
    ResumeThread(process.hThread);
    while (WaitForSingleObject(process.hProcess, 100) == WAIT_TIMEOUT)
        if (cancelled && *cancelled)
        {
            if (job) TerminateJobObject(job, 1);
            else TerminateProcess(process.hProcess, 1);
        }
    if (job) CloseHandle(job);
    DWORD exitCode = 1;
    GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return exitCode == 0;
}
}
