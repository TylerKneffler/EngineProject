#include "Core/EngineExtensions.h"

#include "Core/Model/Settings/SceneSettings.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace Engine
{
namespace
{
std::vector<ContentPreparer>& Preparers()
{
    static std::vector<ContentPreparer> preparers;
    return preparers;
}

std::vector<ProjectSceneSetting>& Settings()
{
    static std::vector<ProjectSceneSetting> settings;
    return settings;
}

std::vector<std::string>& FoliageShaders()
{
    static std::vector<std::string> shaders;
    return shaders;
}

Engine::Rendering::VertexBendSource& BendSource()
{
    static Engine::Rendering::VertexBendSource source;
    return source;
}
}

void EngineExtensions::RegisterContentPreparer(std::string name,
    std::function<void(Engine::Scene::Scene&, Engine::Graphics::IGraphicsProvider*)> prepare)
{
    if (!prepare) throw std::invalid_argument("A content preparer needs a function");
    Preparers().push_back({std::move(name), std::move(prepare)});
}

const std::vector<ContentPreparer>& EngineExtensions::ContentPreparers()
{
    EnsureRegistered();
    return Preparers();
}

void EngineExtensions::RegisterSceneSetting(ProjectSceneSetting setting)
{
    if (setting.key.empty()) throw std::invalid_argument("A scene setting needs a key");
    Settings().push_back(std::move(setting));
}

const std::vector<ProjectSceneSetting>& EngineExtensions::SceneSettings()
{
    EnsureRegistered();
    return Settings();
}

float EngineExtensions::SceneSetting(const Engine::Model::SceneSettings& settings, const std::string& key)
{
    if (const auto found = settings.projectValues.find(key); found != settings.projectValues.end())
        return found->second;
    for (const auto& setting : SceneSettings())
        if (setting.key == key) return setting.defaultValue;
    throw std::invalid_argument("Unknown scene setting " + key);
}

void EngineExtensions::RegisterFoliageShader(std::string shader)
{
    FoliageShaders().push_back(std::move(shader));
}

bool EngineExtensions::IsFoliageShader(const std::string& shader)
{
    EnsureRegistered();
    const auto& shaders = FoliageShaders();
    return std::find(shaders.begin(), shaders.end(), shader) != shaders.end();
}

void EngineExtensions::SetVertexBendSource(Engine::Rendering::VertexBendSource source)
{
    if (!source.capture || !source.select) throw std::invalid_argument("A vertex bend source needs both functions");
    BendSource() = std::move(source);
}

const Engine::Rendering::VertexBendSource& EngineExtensions::VertexBendSource()
{
    EnsureRegistered();
    return BendSource();
}

void EngineExtensions::EnsureRegistered()
{
    static const bool registered = [] { RegisterProjectEngineExtensions(); return true; }();
    (void)registered;
}
}
