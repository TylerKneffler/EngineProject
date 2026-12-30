#pragma once

#include "Core/Scene/Scene.h"
#include "Editor/Core/Importers/PsdFile.h"
#include "Editor/Core/Importers/PsdImporter.h"
#include <cstdint>
#include <filesystem>
#include <glm/glm.hpp>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Engine::Components { class Sprite; }
namespace Engine::Core { class Object; }

namespace Engine::Editor
{
// Makes the objects and images of a layered drawing's layers, and keeps what it made of each: importing the drawing
// again (PsdImporter::Update) compares the two.
class PsdLayerWriter
{
public:
    static constexpr float LayerStep = .001f;       // between two layers: the nearer one is in front
    static constexpr const char* RecordKey = "psdLayers";   // in the prefab's asset record

    // A layer or group as it was drawn.
    struct Placed
    {
        std::string key, group;         // its name after those of the groups around it; the key of its group
        std::string name, file;         // its object and, but for groups, its image
        std::string clip;               // the key of what it is clipped to
        std::string blend = "Alpha";
        uint32_t id = 0;                // the program's number for it, if it writes them
        glm::vec2 place { 0.f }, size { 0.f };      // its middle, from that of the canvas, in units
        float alpha = 1.f;
        bool visible = true;
        bool gone = false;              // was in an earlier drawing; its object is still there, switched off
        std::string image;              // the whole path
        Engine::Core::Object* object = nullptr;
        bool Group() const { return file.empty(); }
    };
    static std::string Save(const std::vector<Placed>& layers, const glm::vec2& canvas);
    static std::vector<Placed> Load(const std::string& text, glm::vec2& canvas);
    static std::string Lower(std::string text);

    PsdLayerWriter(const PsdFile& file, const PsdImporter::Options& options, const std::string& source, const std::filesystem::path& folder);
    // Everything below one object, in a scene of the writer's own.
    Engine::Core::Object* Root(const std::string& name);
    const std::vector<Placed>& Layers() const { return m_layers; }      // from the lowest up, a group before what is in it
    glm::vec2 SizeOf(const Engine::Components::Sprite& sprite) const;
    size_t Sprites() const { return m_sizes.size(); }
    size_t Clipped() const { return m_clipped; }

    // What the engine cannot do as the drawing has it, with the layers that is about.
    struct Notes
    {
        void Add(const char* reason, const std::string& layer) { m_layers[reason].push_back(layer); }
        std::string Text() const;
    private:
        std::map<std::string, std::vector<std::string>> m_layers;
    };
    Notes notes;

private:
    using Layer = PsdFile::Layer;
    // What the groups around a layer do to it.
    struct Around
    {
        std::vector<const Layer*> masks;
        float opacity = 1.f;
        std::string blend = "norm";
        Engine::Core::Object* clip = nullptr;
        std::string clipKey, key, name;     // the group's
    };

    void Count(const std::vector<Layer>& layers);
    glm::vec2 Place(const PsdFile::Area& area) const;
    std::string Name(const Layer& layer, const std::string& group);
    std::string Key(const Layer& layer, const Around& around);
    std::string Blend(const std::string& blend, const std::string& name);
    void Add(const std::vector<Layer>& layers, Engine::Core::Object& parent, const glm::vec2& origin, const Around& around);
    Engine::Core::Object* AddGroup(const Layer& layer, Engine::Core::Object& parent, const glm::vec2& origin, Around own, const std::string& key);
    Engine::Core::Object* AddSprite(const Layer& layer, Engine::Core::Object& parent, const glm::vec2& origin, const Around& own, const std::string& key);

    Engine::Scene::Scene m_scene;
    const PsdFile& m_file;
    const PsdImporter::Options& m_options;
    const std::string& m_source;
    const std::filesystem::path& m_folder;
    std::vector<Placed> m_layers;
    std::unordered_set<std::string> m_names, m_files, m_keys;
    std::unordered_map<const Engine::Components::Sprite*, glm::vec2> m_sizes;
    size_t m_total = 0, m_done = 0, m_clipped = 0;
};
}
