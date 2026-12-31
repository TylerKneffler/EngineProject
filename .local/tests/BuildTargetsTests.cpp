// Build targets (Core/Model/Settings/BuildTargets.h): renderers stay within
// what a system has, the project file round-trips them, and a project from
// before them exports with the renderer its game used.
#include "Core/ProjectLoader.h"
#include "Core/Serialization/BuildTargetsXml.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using Engine::Model::BuildTargetSettings;
using Engine::Serialization::JoinRenderers;

namespace
{
void Require(bool value, const char* what)
{
    if (value) return;
    std::fprintf(stderr, "BuildTargetsTests failed: %s\n", what);
    std::exit(1);
}

Engine::Model::ProjectSettings Load(const std::string& group)
{
    const auto path = std::filesystem::temp_directory_path() / "BuildTargetsTests.proj";
    std::ofstream(path) << "<Project><PropertyGroup><GameRenderingAPI>Vulkan</GameRenderingAPI>" << group << "</PropertyGroup></Project>";
    auto settings = Engine::Core::ProjectLoader{}.LoadProject(path.string());
    std::filesystem::remove(path);
    return settings;
}

std::string Renderers(const Engine::Model::ProjectSettings& settings, const char* target)
{
    const auto* found = Engine::Model::FindBuildTarget(settings.buildTargets, target);
    Require(found != nullptr, "target exists");
    return JoinRenderers(found->renderers);
}
}

int main()
{
#ifdef _WIN32
    const std::string system = "Windows", usualWindow = "Win32";
#else
    const std::string system = "Linux", usualWindow = "SDL3";
#endif
    Require(Engine::Model::CurrentBuildTarget() == system, "the system this program was built for");
    for (const auto& info : Engine::Model::BuildTargetTable()) Require(!info.renderers.empty(), "every target has a renderer");

    BuildTargetSettings forLinux{ "Linux", { "DirectX12", "Vulkan", "Vulkan" }, 77 };
    forLinux.Normalize();
    Require(JoinRenderers(forLinux.renderers) == "Vulkan", "only renderers the system has, each once");
    Require(forLinux.graphicsProfile == 5, "profile clamps");
    BuildTargetSettings none{ "Windows", {} };
    none.Normalize();
    Require(none.renderers.size() == 3, "an empty list means all");
    Require(none.window == "Win32" && forLinux.window == "SDL3", "the usual window of each system");
    forLinux.window = "Win32";
    forLinux.Normalize();
    Require(forLinux.window == "SDL3", "only windows the system has");

    Require(Engine::Model::AppIdProblem("com.mystudio.game2").empty() && Engine::Model::AppIdProblem("a.b").empty(), "good app ids");
    for (const char* bad : { "", "game", "com..game", ".com.game", "com.game.", "com.2game", "com.my-game", "com.my game", "com.my_game" })
        Require(!Engine::Model::AppIdProblem(bad).empty(), "bad app ids");
    Require(Engine::Model::TestAppId("2D Card-Game!") == "com.example.game2dcardgame" &&
        Engine::Model::AppIdProblem(Engine::Model::TestAppId("")).empty(), "a stand-in app id from any name");

    const auto old = Load("");
    Require(Renderers(old, "Windows") == "Vulkan;DirectX12;DirectX11", "an old project starts with its game renderer");
    Require(Renderers(old, "Linux") == "Vulkan", "an old project has the other targets");
    Require(Engine::Model::CurrentGameWindow(old.buildTargets) == usualWindow, "a Windows game keeps the Windows window");

    const auto saved = Load("<BuildTargets><Target Name=\"Windows\" Renderers=\"DirectX11;Vulkan\" GraphicsProfile=\"Low\" Window=\"SDL3\"/>"
        "<Target Name=\"Android\" AppId=\"com.mystudio.game\" Orientation=\"Portrait\" Icon=\"Assets/Icon.png\"/>"
        "<Target Name=\"iOS\" Orientation=\"Upside down\"/>"
        "<Target Name=\"Amiga\" Renderers=\"Copper\"/></BuildTargets>");
    Require(Renderers(saved, "Windows") == "DirectX11;Vulkan", "saved renderers and order load");
    Require(Engine::Model::FindBuildTarget(saved.buildTargets, "Windows")->graphicsProfile == 3, "profile loads by name");
    Require(Engine::Model::CurrentGameWindow(saved.buildTargets) == "SDL3", "the chosen window loads");
    const auto& phone = *Engine::Model::FindBuildTarget(saved.buildTargets, "Android");
    Require(phone.appId == "com.mystudio.game" && phone.orientation == "Portrait" && phone.icon == "Assets/Icon.png", "a phone's settings load");
    Require(Engine::Model::FindBuildTarget(saved.buildTargets, "iOS")->orientation == "Landscape", "an unknown orientation is the usual one");
    Require(saved.buildTargets.size() == Engine::Model::BuildTargetTable().size(), "unknown targets are left out");

    pugi::xml_document document;
    auto group = document.append_child("PropertyGroup");
    Engine::Serialization::WriteBuildTargets(group, saved.buildTargets);
    Engine::Serialization::WriteBuildTargets(group, saved.buildTargets);
    auto read = Engine::Model::DefaultBuildTargets();
    Engine::Serialization::ReadBuildTargets(group.child("BuildTargets"), read);
    Require(std::distance(group.children("BuildTargets").begin(), group.children("BuildTargets").end()) == 1, "written once");
    for (size_t i = 0; i < read.size(); ++i)
        Require(read[i].renderers == saved.buildTargets[i].renderers && read[i].window == saved.buildTargets[i].window &&
            read[i].appId == saved.buildTargets[i].appId && read[i].orientation == saved.buildTargets[i].orientation &&
            read[i].icon == saved.buildTargets[i].icon &&
            read[i].graphicsProfile == saved.buildTargets[i].graphicsProfile, "round trip");
    std::printf("BuildTargetsTests passed\n");
    return 0;
}
