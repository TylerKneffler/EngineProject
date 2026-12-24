#include "Editor/Core/CreateObjectPresets.h"

#include "Core/Components/Lighting/Light.h"
#include "Core/Components/Lighting/LightProbe.h"
#include "Core/Components/Particles/ParticleEmitter.h"
#include "Core/Components/Path/SplinePath.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteAnimationManager.h"
#include "Core/Components/Sprite/Tilemap.h"
#include "Core/Components/Sprite/SpriteText.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Core/EditorExtensions.h"
#include "Editor/Core/PrimitiveObjectFactory.h"
#include "Editor/UI/IEditorUi.h"

#include <glm/gtc/constants.hpp>

#include <cctype>
#include <exception>

namespace Engine::Editor
{
namespace
{
std::string Plain(std::string_view name)
{
    std::string plain;
    for (const char letter : name)
        if (std::isalnum(static_cast<unsigned char>(letter)))
            plain += static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
    return plain;
}

template<typename T>
std::function<Engine::Core::Object*(Engine::Scene::Scene&)> With(const char* name)
{
    return [name](Engine::Scene::Scene& scene)
    {
        Engine::Core::Object* object = scene.AddObject(name);
        object->AddComponent<T>();
        return object;
    };
}

CreateObjectItem LightItem(const char* name, const char* tooltip, Engine::Components::Light::Type type)
{
    CreateObjectItem item;
    item.menu = "Lighting";
    item.label = name;
    item.tooltip = tooltip;
    item.create = [name, type](Engine::Scene::Scene& scene)
    {
        Engine::Core::Object* object = scene.AddObject(name);
        auto* light = object->AddComponent<Engine::Components::Light>();
        light->lightType = static_cast<int>(type);
        if (type == Engine::Components::Light::Type::Directional)
        {
            light->intensity = 1.f;
            object->transform.rotation = { .87f, -.5f, 0.f }; // radians, down and to the side
        }
        else
        {
            object->transform.position = { 0., 3., 0. };
            if (type == Engine::Components::Light::Type::Spot)
                object->transform.rotation = { glm::half_pi<float>(), 0.f, 0.f }; // straight down
        }
        return object;
    };
    return item;
}
}

std::vector<CreateObjectItem> BuiltInCreateItems()
{
    using Type = Engine::Components::Light::Type;
    CreateObjectItem path;
    path.label = "Path";
    path.tooltip = "A curve through points that you place by clicking the ground (SplinePath)";
    path.create = With<::SplinePath>("Path");
    path.editPath = true;
    CreateObjectItem particles;
    particles.menu = "2D";
    particles.label = "2D Particles";
    particles.tooltip = "A particle emitter set up for a 2D view: flat, all round, no gravity, shrinking away";
    particles.create = [](Engine::Scene::Scene& scene)
    {
        Engine::Core::Object* object = scene.AddObject("2D Particles");
        auto* emitter = object->AddComponent<Engine::Components::ParticleEmitter>();
        emitter->flat = true;
        emitter->spreadDegrees = 180.f;
        emitter->speedVariation = 0.5f;
        emitter->gravity = glm::vec3(0.f);
        emitter->endSize = 0.f;
        emitter->blendMode = static_cast<int>(Engine::Components::ParticleEmitter::BlendMode::Alpha);
        return object;
    };
    return {
        std::move(path),
        std::move(particles),
        LightItem("Directional Light", "Lights the whole scene from its rotation, like the sun", Type::Directional),
        LightItem("Point Light", "Lights all round, within its range", Type::Point),
        LightItem("Spot Light", "Lights a cone along its forward axis", Type::Spot) };
}

std::vector<CreateObjectPreset> CreateObjectPresets()
{
    std::vector<CreateObjectPreset> presets;
    presets.push_back({ "Empty", "", "", [](Engine::Scene::Scene& scene) { return scene.AddObject("GameObject"); } });
    for (const PrimitiveObjectDefinition& primitive : PrimitiveObjectDefinitions())
        presets.push_back({ primitive.name, "3D", "", [name = std::string(primitive.name)](Engine::Scene::Scene& scene)
            { return CreatePrimitiveObject(scene, name); } });
    presets.push_back({ "Sprite", "2D", "", [](Engine::Scene::Scene& scene)
    {
        Engine::Core::Object* object = scene.AddObject("Sprite");
        auto* manager = object->AddComponent<Engine::Components::SpriteAnimationManager>();
        object->AddComponent<Engine::Components::Sprite>()->SetAnimationManager(manager);
        return object;
    } });
    presets.push_back({ "Tilemap", "2D", "", With<Engine::Components::Tilemap>("Tilemap") });
    presets.push_back({ "Text", "2D", "", [](Engine::Scene::Scene& scene)
    {
        Engine::Core::Object* object = scene.AddObject("Text");
        object->AddComponent<Engine::Components::Sprite>();
        object->AddComponent<Engine::Components::SpriteText>()->Refresh();
        return object;
    } });
    presets.push_back({ "Particle Emitter", "", "", With<Engine::Components::ParticleEmitter>("Particle Emitter") });
    presets.push_back({ "Light Probe", "Lighting", "", With<Engine::Components::LightProbe>("Light Probe") });
    presets.push_back({ "Light Probe Volume", "Lighting", "",
        With<Engine::Components::LightProbeGroup>("Light Probe Volume") });
    for (const CreateObjectItem& item : EditorExtensions::CreateItems())
        presets.push_back({ item.label, item.menu, item.failure, item.create, item.editPath });
    return presets;
}

Engine::Core::Object* CreateObjectFromPreset(Engine::Scene::Scene& scene,
    std::string_view name, std::string& error, bool* editPath)
{
    for (const CreateObjectPreset& preset : CreateObjectPresets())
    {
        if (Plain(preset.name) != Plain(name)) continue;
        const size_t before = scene.GetObjects().size();
        try
        {
            Engine::Core::Object* created = preset.create(scene);
            if (created && editPath) *editPath = preset.editPath;
            if (!created) error = preset.failure.empty() ? "Could not create " + preset.name : preset.failure;
            return created;
        }
        catch (const std::exception& failure)
        {
            // A half-made object is the last one added.
            while (scene.GetObjects().size() > before)
                scene.RemoveObject(scene.GetObjects().back().get());
            error = "Could not create " + preset.name + ": " + failure.what();
            return nullptr;
        }
    }
    error = "Nothing called '" + std::string(name) + "' can be created";
    return nullptr;
}

std::string PresetFromMenu(const EditorUiContextMenuResult& menu)
{
    if (menu.createItem >= 0) return EditorExtensions::CreateItems().at(size_t(menu.createItem)).label;
    if (!menu.primitive3D.empty()) return menu.primitive3D;
    if (menu.addSpriteRequested) return "Sprite";
    if (menu.addParticleEmitterRequested) return "Particle Emitter";
    if (menu.addLightProbeRequested) return "Light Probe";
    if (menu.addLightProbeGroupRequested) return "Light Probe Volume";
    return menu.addRequested ? "Empty" : "";
}
}
