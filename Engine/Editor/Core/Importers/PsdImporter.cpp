#include "Editor/Core/Importers/PsdImporter.h"
#include "Core/AssetRecord.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/SpriteRigBuilder.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include "Editor/Core/Importers/ModelAssetWriterSupport.h"
#include "Editor/Core/Importers/PsdFile.h"
#include "Editor/Core/Importers/PsdLayerWriter.h"
#include <algorithm>
#include <cmath>

namespace Engine::Editor
{
namespace
{
namespace fs = std::filesystem;
using Engine::Components::Sprite;
using Engine::Core::Object;
constexpr const char* UnitKey = "psdPixelsPerUnit";
constexpr const char* HiddenKey = "psdHiddenLayers";
constexpr const char* RigKey = "psdRig";
}

PsdImporter::Options PsdImporter::Options::From(const Settings& settings)
{
    Options options;
    const auto read = [&](const char* key, auto& value)
    {
        const auto found = settings.find(key);
        if (found == settings.end()) return;
        if constexpr (std::is_same_v<std::decay_t<decltype(value)>, bool>) { if (const auto* saved = std::get_if<bool>(&found->second)) value = *saved; }
        else if (const auto* saved = std::get_if<double>(&found->second)) value = static_cast<float>(*saved);
    };
    read(UnitKey, options.pixelsPerUnit);
    read(HiddenKey, options.hidden);
    read(RigKey, options.rig);
    return options;
}

PsdImporter::Settings PsdImporter::Options::Save() const
{ return { { UnitKey, static_cast<double>(pixelsPerUnit) }, { HiddenKey, hidden }, { RigKey, rig } }; }

Engine::Model::ModelImportResult PsdImporter::Import(const std::string& source, const std::string& assetsDirectory, const Options& options)
{
    Engine::Model::ModelImportResult result;
    fs::path output;
    try
    {
        const auto file = PsdFile::Load(fs::path(source));
        AssetJobCheckpoint(.05f);
        const std::string name = ModelAssetWriterSupport::SafeName(fs::path(source).stem().string(), "Drawing");
        output = ModelAssetWriterSupport::UniqueDirectory(assetsDirectory, name);
        const fs::path layers = output / "Layers", prefab = output / (output.filename().string() + ".prefab");
        fs::create_directories(layers);
        PsdLayerWriter writer(file, options, source, layers);
        auto* root = writer.Root(output.filename().string());
        if (!writer.Sprites()) throw std::runtime_error("There is nothing on the layers of this file.");
        std::string note = std::to_string(writer.Sprites()) + " layers of a " + std::to_string(file.width) + " x " + std::to_string(file.height) + " drawing" +
            (writer.Clipped() ? ", " + std::to_string(writer.Clipped()) + " of them clipped" : "");
        if (const auto more = writer.notes.Text(); !more.empty()) note += "\n" + more;
        if (options.rig)
        {
            Engine::Components::SpriteRigBuilder::Settings settings;
            settings.sizeOf = [&](const Sprite& sprite) { return writer.SizeOf(sprite); };
            auto* rig = root->AddComponent<Engine::Components::ControlRig>();
            Engine::Components::SpriteRigBuilder::GroupHead(*rig, settings);
            const auto rigged = Engine::Components::SpriteRigBuilder::Build(*rig, settings);
            note += "\n" + rigged.message;
        }
        AssetJobCheckpoint(.95f);
        if (!Engine::Serialization::SceneSerializer::SavePrefab(*root, prefab.string())) throw std::runtime_error("Could not save prefab: " + prefab.string());
        auto record = options.Save();
        record["importer"] = std::string("psd");
        record[PsdLayerWriter::RecordKey] = PsdLayerWriter::Save(writer.Layers(), glm::vec2(file.width, file.height));
        Engine::Core::AssetRecord::Ensure(prefab, source, record);
        AssetJobCheckpoint(1.f);
        result.success = true;
        result.prefabPath = result.primaryAssetPath = prefab.generic_string();
        result.outputDirectory = output.generic_string();
        result.message = "Imported " + fs::path(source).filename().string();
        result.note = std::move(note);
        Engine::Core::EngineLog(Engine::Core::EngineLogLevel::Info, "[Import] " + result.message + " to " + result.prefabPath);
    }
    catch (const std::exception& error)
    {
        // Only the folder this import made.
        std::error_code ignored;
        if (!output.empty()) fs::remove_all(output, ignored);
        result.message = error.what();
    }
    return result;
}
}
