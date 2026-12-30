#include "Editor/Core/Importers/PsdLayerWriter.h"
#include "Core/AssetRecord.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Scene/Object.h"
#include "Core/Serialization/Json.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include "Editor/Core/Importers/ModelAssetWriterSupport.h"
#include "Editor/Core/Paint/PngPaintWriter.h"
#include <algorithm>
#include <iterator>
#include <utility>

namespace Engine::Editor
{
namespace
{
namespace fs = std::filesystem;
using Engine::Components::Sprite;
using Engine::Core::Object;
using Engine::Serialization::JsonValue;
constexpr int LargestImage = 16384;     // of the graphics devices

// Cuts the image to what can be seen, and a little around it for the filter. False: nothing can.
bool Trim(PsdFile::Image& image)
{
    const int columns = image.area.Width(), rows = image.area.Height();
    PsdFile::Area seen { columns, rows, 0, 0 };
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x)
            if (image.rgba[(static_cast<size_t>(y) * columns + x) * 4 + 3] > 1)
                seen = { std::min(seen.left, x), std::min(seen.top, y), std::max(seen.right, x + 1), std::max(seen.bottom, y + 1) };
    if (seen.Empty()) return false;
    constexpr int Margin = 2;
    PsdFile::Image cut;
    cut.area = { image.area.left + seen.left - Margin, image.area.top + seen.top - Margin, image.area.left + seen.right + Margin, image.area.top + seen.bottom + Margin };
    const size_t across = cut.area.Width();
    cut.rgba.resize(across * cut.area.Height() * 4);
    for (int y = seen.top; y < seen.bottom; ++y)
        std::copy_n(image.rgba.begin() + (static_cast<size_t>(y) * columns + seen.left) * 4, static_cast<size_t>(seen.Width()) * 4,
            cut.rgba.begin() + (static_cast<size_t>(y - seen.top + Margin) * across + Margin) * 4);
    image = std::move(cut);
    return true;
}

// Colours for what cannot be seen, from what is near: a filter mixes them in along the edges.
void FillClear(std::vector<uint8_t>& rgba, int columns, int rows)
{
    struct Level { int columns, rows; std::vector<glm::vec4> cells; };     // colour times weight, weight
    std::vector<Level> levels { { columns, rows, std::vector<glm::vec4>(static_cast<size_t>(columns) * rows) } };
    for (size_t i = 0; i < levels[0].cells.size(); ++i)
    {
        const float weight = rgba[i * 4 + 3] / 255.f;
        levels[0].cells[i] = glm::vec4(glm::vec3(rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]) * weight, weight);
    }
    while (levels.back().columns > 1 || levels.back().rows > 1)
    {
        const auto& fine = levels.back();
        Level coarse { (fine.columns + 1) / 2, (fine.rows + 1) / 2, {} };
        coarse.cells.resize(static_cast<size_t>(coarse.columns) * coarse.rows);
        for (int y = 0; y < fine.rows; ++y)
            for (int x = 0; x < fine.columns; ++x) coarse.cells[static_cast<size_t>(y / 2) * coarse.columns + x / 2] += fine.cells[static_cast<size_t>(y) * fine.columns + x];
        levels.push_back(std::move(coarse));
    }
    for (size_t level = levels.size() - 1; level-- > 0;)
    {
        auto& fine = levels[level];
        const auto& coarse = levels[level + 1];
        for (int y = 0; y < fine.rows; ++y)
            for (int x = 0; x < fine.columns; ++x)
                if (auto& cell = fine.cells[static_cast<size_t>(y) * fine.columns + x]; cell.w <= 0.f)
                    if (const auto& around = coarse.cells[static_cast<size_t>(y / 2) * coarse.columns + x / 2]; around.w > 0.f) cell = around / around.w * 1e-3f;
    }
    for (size_t i = 0; i < levels[0].cells.size(); ++i)
        if (const auto& cell = levels[0].cells[i]; !rgba[i * 4 + 3] && cell.w > 0.f)
            for (int channel = 0; channel < 3; ++channel) rgba[i * 4 + channel] = static_cast<uint8_t>(std::clamp(cell[channel] / cell.w + .5f, 0.f, 255.f));
}

// The layer's content on the canvas, for a group's middle.
void Cover(const PsdFile::Layer& layer, PsdFile::Area& area)
{
    if (!layer.group && !layer.area.Empty())
        area = area.Empty() ? layer.area : PsdFile::Area { std::min(area.left, layer.area.left), std::min(area.top, layer.area.top),
            std::max(area.right, layer.area.right), std::max(area.bottom, layer.area.bottom) };
    for (const auto& child : layer.children) Cover(child, area);
}

// Its name for an object, and in a key.
std::string Clean(const PsdFile::Layer& layer)
{
    std::string name;
    for (const char letter : layer.name) name += letter == '/' || letter == '\\' ? ' ' : static_cast<unsigned char>(letter) < ' ' ? ' ' : letter;
    const size_t first = name.find_first_not_of(' ');
    return first == std::string::npos ? std::string(layer.group ? "Group" : "Layer") : name.substr(first, name.find_last_not_of(' ') - first + 1);
}
}

std::string PsdLayerWriter::Lower(std::string text)
{
    for (char& letter : text) if (letter >= 'A' && letter <= 'Z') letter += 'a' - 'A';
    return text;
}

std::string PsdLayerWriter::Notes::Text() const
{
    std::string text;
    for (const auto& [reason, names] : m_layers)
    {
        text += (text.empty() ? "" : "\n") + std::string(reason) + ": ";
        for (size_t i = 0; i < names.size() && i < 6; ++i) text += (i ? ", " : "") + names[i];
        if (names.size() > 6) text += " and " + std::to_string(names.size() - 6) + " more";
    }
    return text;
}

std::string PsdLayerWriter::Save(const std::vector<Placed>& layers, const glm::vec2& canvas)
{
    const auto pair = [](const glm::vec2& value) { return std::move(JsonValue::MakeArray().Push(JsonValue(value.x)).Push(JsonValue(value.y))); };
    JsonValue list = JsonValue::MakeArray();
    for (const auto& layer : layers)
    {
        JsonValue item = JsonValue::MakeObject();
        item.Set("key", JsonValue(layer.key)).Set("group", JsonValue(layer.group)).Set("name", JsonValue(layer.name)).Set("place", pair(layer.place));
        if (!layer.Group())
            item.Set("file", JsonValue(layer.file)).Set("size", pair(layer.size)).Set("clip", JsonValue(layer.clip)).Set("blend", JsonValue(layer.blend)).Set("alpha", JsonValue(layer.alpha));
        if (layer.id) item.Set("id", JsonValue(static_cast<double>(layer.id)));
        if (!layer.visible) item.Set("visible", JsonValue(false));
        if (layer.gone) item.Set("gone", JsonValue(true));
        list.Push(std::move(item));
    }
    JsonValue root = JsonValue::MakeObject();
    root.Set("canvas", pair(canvas)).Set("layers", std::move(list));
    return Engine::Serialization::JsonWriteCompact(root);
}

std::vector<PsdLayerWriter::Placed> PsdLayerWriter::Load(const std::string& text, glm::vec2& canvas)
{
    std::vector<Placed> layers;
    if (text.empty()) return layers;
    const JsonValue root = Engine::Serialization::JsonParse(text);
    const auto pair = [](const JsonValue& value) { return value.IsArray() && value.ArraySize() == 2 ? glm::vec2(value.ArrayAt(0).AsFloat(), value.ArrayAt(1).AsFloat()) : glm::vec2(0.f); };
    const auto word = [](const JsonValue& value) { return value.IsString() ? value.AsString() : std::string(); };
    canvas = pair(root["canvas"]);
    const auto& list = root["layers"];
    for (size_t i = 0; list.IsArray() && i < list.ArraySize(); ++i)
    {
        const auto& item = list.ArrayAt(i);
        Placed layer;
        layer.key = word(item["key"]);
        layer.group = word(item["group"]);
        layer.name = word(item["name"]);
        layer.file = word(item["file"]);
        layer.clip = word(item["clip"]);
        if (item["blend"].IsString()) layer.blend = item["blend"].AsString();
        layer.place = pair(item["place"]);
        layer.size = pair(item["size"]);
        if (item["alpha"].IsNumber()) layer.alpha = item["alpha"].AsFloat();
        if (item["id"].IsNumber()) layer.id = static_cast<uint32_t>(item["id"].AsDouble());
        layer.visible = !item["visible"].IsBool() || item["visible"].AsBool();
        layer.gone = item["gone"].IsBool() && item["gone"].AsBool();
        if (!layer.key.empty()) layers.push_back(std::move(layer));
    }
    return layers;
}

PsdLayerWriter::PsdLayerWriter(const PsdFile& file, const PsdImporter::Options& options, const std::string& source, const fs::path& folder)
    : m_file(file), m_options(options), m_source(source), m_folder(folder) { Count(file.layers); }

Object* PsdLayerWriter::Root(const std::string& name)
{
    auto* root = m_scene.AddObject(name);
    m_names.insert(Lower(name));
    Add(m_file.layers, *root, glm::vec2(0.f), {});
    return root;
}

glm::vec2 PsdLayerWriter::SizeOf(const Sprite& sprite) const
{
    const auto found = m_sizes.find(&sprite);
    return found == m_sizes.end() ? glm::vec2(0.f) : found->second;
}

void PsdLayerWriter::Count(const std::vector<Layer>& layers)
{ for (const auto& layer : layers) { ++m_total; Count(layer.children); } }

glm::vec2 PsdLayerWriter::Place(const PsdFile::Area& area) const
{ return glm::vec2((area.left + area.right - m_file.width) * .5f, (m_file.height - area.top - area.bottom) * .5f) / m_options.pixelsPerUnit; }

// Controls and clips find objects by name, so each gets one of its own.
std::string PsdLayerWriter::Name(const Layer& layer, const std::string& group)
{
    std::string name = Clean(layer);
    if (m_names.insert(Lower(name)).second) return name;
    if (!group.empty()) name = group + " " + name;
    std::string own = name;
    for (int number = 2; !m_names.insert(Lower(own)).second; ++number) own = name + " " + std::to_string(number);
    return own;
}

std::string PsdLayerWriter::Key(const Layer& layer, const Around& around)
{
    const std::string key = (around.key.empty() ? "" : around.key + "/") + Clean(layer);
    std::string own = key;
    for (int number = 2; !m_keys.insert(own).second; ++number) own = key + "/#" + std::to_string(number);
    return own;
}

std::string PsdLayerWriter::Blend(const std::string& blend, const std::string& name)
{
    static constexpr std::pair<const char*, const char*> Known[] {
        { "mul ", "Multiply" }, { "lddg", "Additive" }, { "scrn", "Screen" }, { "over", "Overlay" }, { "sLit", "Soft Light" },
        { "hLit", "Hard Light" }, { "dark", "Darken" }, { "lite", "Lighten" }, { "div ", "Color Dodge" }, { "idiv", "Color Burn" }, { "diff", "Difference" } };
    const auto known = std::find_if(std::begin(Known), std::end(Known), [&](const auto& one) { return blend == one.first; });
    if (known != std::end(Known)) return known->second;
    if (blend != "norm" && blend != "pass" && blend != "diss") notes.Add("Drawn as normal layers, as the engine does not have their blend mode", name);
    return "Alpha";
}

void PsdLayerWriter::Add(const std::vector<Layer>& layers, Object& parent, const glm::vec2& origin, const Around& around)
{
    // What the clipped layers above it are clipped to. Its opacity counts for them too.
    const Layer* base = nullptr;
    Object* baseObject = nullptr;
    std::string baseKey;
    bool hides = false;     // there is nothing on it, so they show nowhere
    for (const auto& layer : layers)
    {
        AssetJobCheckpoint(.05f + .85f * static_cast<float>(m_done++) / static_cast<float>(std::max<size_t>(m_total, 1)));
        if (layer.adjustment) { notes.Add("Left out, as they only adjust the layers below them", layer.name); continue; }
        if (layer.clipped && hides) { notes.Add("Left out, as they were clipped to a layer that is empty or left out", layer.name); continue; }
        const bool clipped = layer.clipped && base;
        const std::string key = Key(layer, around);
        Around own = around;
        own.opacity *= layer.opacity * (clipped ? base->opacity : 1.f);
        if (clipped) { own.clip = baseObject; own.clipKey = baseKey; }
        Object* object = nullptr;
        if (layer.visible || m_options.hidden) object = layer.group ? AddGroup(layer, parent, origin, own, key) : AddSprite(layer, parent, origin, own, key);
        if (object) object->enabled = layer.visible;
        if (!layer.clipped) { base = object ? &layer : nullptr; baseObject = object; baseKey = key; hides = !object; }
    }
}

Object* PsdLayerWriter::AddGroup(const Layer& layer, Object& parent, const glm::vec2& origin, Around own, const std::string& key)
{
    PsdFile::Area area;
    Cover(layer, area);
    if (area.Empty()) return nullptr;
    const glm::vec2 at = Place(area);
    auto* object = ModelAssetWriterSupport::AddChild(m_scene, &parent, Name(layer, own.name));
    object->transform.position = glm::vec3(at - origin, 0.f);
    Placed placed;
    placed.key = key;
    placed.group = own.key;
    placed.name = object->name;
    placed.id = layer.id;
    placed.place = at;
    placed.visible = layer.visible;
    placed.object = object;
    m_layers.push_back(std::move(placed));
    if (layer.mask.enabled) own.masks.push_back(&layer);
    if (layer.blend != "pass" && layer.blend != "norm") own.blend = layer.blend;
    own.key = key;
    own.name = object->name;
    Add(layer.children, *object, at, own);
    return object;
}

Object* PsdLayerWriter::AddSprite(const Layer& layer, Object& parent, const glm::vec2& origin, const Around& own, const std::string& key)
{
    auto image = m_file.Pixels(layer);
    for (const auto* owner : own.masks) m_file.ApplyMask(*owner, image);
    if (image.area.Empty() || !Trim(image)) { notes.Add("Left out, as nothing is on them", layer.name); return nullptr; }
    const int columns = image.area.Width(), rows = image.area.Height();
    const std::string name = Name(layer, own.name);
    if (columns > LargestImage || rows > LargestImage)
        throw std::runtime_error("The layer '" + name + "' is " + std::to_string(columns) + " x " + std::to_string(rows) + " pixels. Images can have up to " +
            std::to_string(LargestImage) + " each way.");
    FillClear(image.rgba, columns, rows);
    // Names in other alphabets stay on the object; every program can open the file.
    const bool plain = std::all_of(name.begin(), name.end(), [](char letter) { return static_cast<unsigned char>(letter) < 128; });
    const std::string file = plain ? ModelAssetWriterSupport::SafeName(name, "Layer") : "Layer " + std::to_string(m_sizes.size() + 1);
    fs::path path = m_folder / (file + ".png");
    for (int number = 2; !m_files.insert(Lower(path.filename().string())).second; ++number) path = m_folder / (file + "_" + std::to_string(number) + ".png");
    std::string error;
    if (!Paint::SavePng(path, static_cast<uint32_t>(columns), static_cast<uint32_t>(rows), image.rgba, error)) throw std::runtime_error(error);
    Engine::Core::AssetRecord::Ensure(path, m_source, { { "importer", std::string("psd-layer") } });

    Placed placed;
    placed.key = key;
    placed.group = own.key;
    placed.name = name;
    placed.file = path.filename().string();
    placed.image = path.generic_string();
    placed.clip = own.clipKey;
    placed.blend = Blend(layer.blend == "norm" ? own.blend : layer.blend, name);
    placed.id = layer.id;
    placed.place = Place(image.area);
    placed.size = glm::vec2(columns, rows) / m_options.pixelsPerUnit;
    placed.alpha = own.opacity;
    placed.visible = layer.visible;

    auto* object = placed.object = ModelAssetWriterSupport::AddChild(m_scene, &parent, name);
    object->transform.position = glm::vec3(placed.place - origin, -LayerStep * static_cast<float>(m_sizes.size()));
    auto* sprite = object->AddComponent<Sprite>();
    sprite->image = placed.image;
    sprite->pixelsPerUnit = m_options.pixelsPerUnit;
    sprite->lit = false;    // the light is in the drawing
    sprite->alpha = placed.alpha;
    sprite->blend = placed.blend;
    if (own.clip) { sprite->SetClip(own.clip); ++m_clipped; }
    m_sizes[sprite] = placed.size;
    m_layers.push_back(std::move(placed));
    return object;
}
}
