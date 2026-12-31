// PsdFile: layers of Photoshop files, written here byte by byte in every kind of packing.
// PsdImporter: a prefab of them, and taking over what changed in the drawing later.
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Editor/Core/Importers/PsdFile.h"
#include "Editor/Core/Importers/PsdImporter.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <miniz.h>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <objbase.h>
#endif

using Engine::Editor::PsdFile;
using Bytes = std::vector<uint8_t>;

namespace
{
int failures = 0;
void Check(bool condition, int line)
{
    if (!condition) { std::fprintf(stderr, "FAILED line %d\n", line); ++failures; }
}
#define CHECK(condition) Check((condition), __LINE__)

enum Packing { Raw, Runs, Zip, ZipDifferences };
struct Out
{
    Bytes bytes;
    void Number(uint64_t value, int count) { for (int i = count; i-- > 0;) bytes.push_back(static_cast<uint8_t>(value >> (8 * i))); }
    void Text(const std::string& text) { bytes.insert(bytes.end(), text.begin(), text.end()); }
    void Add(const Bytes& more) { bytes.insert(bytes.end(), more.begin(), more.end()); }
    void Block(const Bytes& more, int lengthBytes = 4) { Number(more.size(), lengthBytes); Add(more); }
};

struct Source
{
    std::string name;
    PsdFile::Area area;
    std::string blend = "norm";
    uint8_t opacity = 255;
    bool visible = true, clipped = false;
    int section = 0;                                    // lsct: 1 open folder, 3 its end
    std::vector<std::pair<int, std::function<int(int, int)>>> channels;    // value (0-255) at column, row
    PsdFile::Area mask;
    uint8_t outside = 0;
    std::vector<uint16_t> wide;                         // its name in UTF-16
    std::string extra;                                  // an adjustment's key
    int fill = 255;
    uint32_t id = 0;
};

struct Format { int depth = 8; bool large = false; Packing packing = Raw; int mode = 3; };

Bytes Plane(const Format& format, const PsdFile::Area& area, const std::function<int(int, int)>& value)
{
    const int columns = area.Width(), rows = area.Height(), size = format.depth / 8;
    std::vector<Bytes> lines(rows);
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x)
        {
            const unsigned sample = size == 1 ? value(x, y) : value(x, y) * 257;
            for (int i = size; i-- > 0;) lines[y].push_back(static_cast<uint8_t>(sample >> (8 * i)));
        }
    Out out;
    out.Number(format.packing, 2);
    if (format.packing == Raw) for (const auto& line : lines) out.Add(line);
    else if (format.packing == Runs)
    {
        std::vector<Bytes> packed;
        for (const auto& line : lines)
        {
            Bytes to;
            for (size_t at = 0; at < line.size();)
            {
                size_t run = 1;
                while (at + run < line.size() && run < 128 && line[at + run] == line[at]) ++run;
                if (run > 1) { to.push_back(static_cast<uint8_t>(1 - static_cast<int>(run))); to.push_back(line[at]); }
                else { to.push_back(0); to.push_back(line[at]); }
                at += run;
            }
            to.push_back(128);  // means nothing
            packed.push_back(to);
        }
        for (const auto& line : packed) out.Number(line.size(), format.large ? 4 : 2);
        for (const auto& line : packed) out.Add(line);
    }
    else
    {
        Bytes all;
        for (auto& line : lines)
        {
            if (format.packing == ZipDifferences)
                for (int x = columns; x-- > 1;)
                    if (size == 1) line[x] = static_cast<uint8_t>(line[x] - line[x - 1]);
                    else
                    {
                        const int by = (line[2 * x] << 8 | line[2 * x + 1]) - (line[2 * x - 2] << 8 | line[2 * x - 1]);
                        line[2 * x] = static_cast<uint8_t>(by >> 8);
                        line[2 * x + 1] = static_cast<uint8_t>(by);
                    }
            all.insert(all.end(), line.begin(), line.end());
        }
        Bytes packed(mz_compressBound(static_cast<mz_ulong>(all.size())));
        mz_ulong length = static_cast<mz_ulong>(packed.size());
        CHECK(mz_compress(packed.data(), &length, all.data(), static_cast<mz_ulong>(all.size())) == MZ_OK);
        packed.resize(length);
        out.Add(packed);
    }
    return out.bytes;
}

void Area(Out& out, const PsdFile::Area& area)
{ for (const int side : { area.top, area.left, area.bottom, area.right }) out.Number(static_cast<uint32_t>(side), 4); }

Bytes Write(const Format& format, int width, int height, const std::vector<Source>& layers)
{
    const int wide = format.large ? 8 : 4;
    Out records, pixels;
    records.Number(layers.size(), 2);
    for (const auto& layer : layers)
    {
        std::vector<std::pair<int, Bytes>> channels;
        for (const auto& [id, value] : layer.channels) channels.emplace_back(id, Plane(format, id == -2 ? layer.mask : layer.area, value));
        Area(records, layer.area);
        records.Number(channels.size(), 2);
        for (const auto& [id, bytes] : channels) { records.Number(static_cast<uint16_t>(id), 2); records.Number(bytes.size(), wide); pixels.Add(bytes); }
        records.Text("8BIM" + layer.blend);
        records.Number(layer.opacity, 1);
        records.Number(layer.clipped, 1);
        records.Number(layer.visible ? 0 : 2, 1);
        records.Number(0, 1);
        Out extra, mask;
        if (!layer.mask.Empty()) { Area(mask, layer.mask); mask.Number(layer.outside, 1); mask.Number(0, 3); }
        extra.Block(mask.bytes);
        extra.Block({});
        extra.Number(layer.name.size(), 1);
        extra.Text(layer.name);
        while (extra.bytes.size() % 4 != (4 + mask.bytes.size() + 4) % 4) extra.Number(0, 1);
        const auto block = [&](const char* key, const Out& data) { extra.Text(std::string("8BIM") + key); extra.Block(data.bytes); };
        if (!layer.wide.empty()) { Out name; name.Number(layer.wide.size(), 4); for (const auto letter : layer.wide) name.Number(letter, 2); block("luni", name); }
        if (layer.section) { Out section; section.Number(layer.section, 4); section.Text("8BIMpass"); block("lsct", section); }
        if (!layer.extra.empty()) { Out data; data.Number(0, 4); block(layer.extra.c_str(), data); }
        if (layer.id) { Out data; data.Number(layer.id, 4); block("lyid", data); }
        if (layer.fill != 255) { Out data; data.Number(layer.fill, 1); data.Number(0, 3); block("iOpa", data); }
        records.Block(extra.bytes);
    }
    records.Add(pixels.bytes);
    if (records.bytes.size() % 2) records.Number(0, 1);
    Out all;
    if (format.depth == 16) // in a block of their own, after no layers and no global mask
    {
        all.Number(0, wide);
        all.Number(0, 4);
        all.Text("8BIMLr16");
        all.Block(records.bytes, wide);
    }
    else all.Block(records.bytes, wide);
    Out file;
    file.Text("8BPS");
    file.Number(format.large ? 2 : 1, 2);
    file.Number(0, 6);
    file.Number(3, 2);
    file.Number(height, 4);
    file.Number(width, 4);
    file.Number(format.depth, 2);
    file.Number(format.mode, 2);
    file.Number(0, 4);
    file.Block({ 1, 2, 3, 4 });     // some image resource
    file.Block(all.bytes, wide);
    file.Number(0, 2);
    return file.bytes;
}

int Red(int x, int y) { return (x * 37 + y * 11) & 255; }
int Green(int x, int) { return x < 3 ? 200 : 10; }
int Blue(int, int y) { return y * 20; }
int Alpha(int x, int y) { return x == y ? 0 : 255; }

void Packings()
{
    for (const int depth : { 8, 16 })
        for (const bool large : { false, true })
            for (const Packing packing : { Raw, Runs, Zip, ZipDifferences })
            {
                Source layer;
                layer.name = "Eye";
                layer.area = { -2, 1, 5, 6 };
                layer.channels = { { -1, Alpha }, { 0, Red }, { 1, Green }, { 2, Blue } };
                const auto file = PsdFile::Read(Write({ depth, large, packing }, 10, 8, { layer }));
                CHECK(file.width == 10 && file.height == 8 && file.layers.size() == 1);
                const auto image = file.Pixels(file.layers[0]);
                CHECK(image.area.left == -2 && image.area.top == 1 && image.rgba.size() == 7u * 5u * 4u);
                bool same = image.rgba.size() == 7u * 5u * 4u;
                for (int y = 0; same && y < 5; ++y)
                    for (int x = 0; x < 7; ++x)
                    {
                        const uint8_t* at = &image.rgba[(y * 7 + x) * 4];
                        same = same && at[0] == Red(x, y) && at[1] == Green(x, y) && at[2] == Blue(x, y) && at[3] == Alpha(x, y);
                    }
                CHECK(same);
                if (!same) std::fprintf(stderr, "  %d bits%s, packing %d\n", depth, large ? ", large" : "", packing);
            }
}

void Tree()
{
    const auto full = [](int, int) { return 255; };
    const auto pixel = [&](const char* name) { Source layer; layer.name = name; layer.area = { 0, 0, 2, 2 }; layer.channels = { { -1, full }, { 0, full }, { 1, full }, { 2, full } }; return layer; };
    Source end, face = pixel("Face"), shade = pixel("Shade"), group, light, top = pixel("top");
    end.section = 3;
    shade.clipped = true;
    shade.blend = "mul ";
    shade.opacity = 128;
    shade.fill = 128;
    group.name = "Head";
    group.section = 1;
    group.visible = false;
    group.mask = { 0, 0, 1, 2 };
    group.outside = 128;
    group.channels = { { -2, [](int, int y) { return y ? 0 : 255; } } };
    light.name = "Curves 1";
    light.extra = "curv";
    top.wide = { 0x76EE, 0xD83D, 0xDE00, 0 }; // an eye in Japanese, and a letter of two parts
    const auto file = PsdFile::Read(Write({}, 4, 4, { end, face, shade, group, light, top }));
    CHECK(file.layers.size() == 3);
    if (file.layers.size() != 3) return;
    const auto& head = file.layers[0];
    CHECK(head.group && !head.visible && head.name == "Head" && head.blend == "pass" && head.children.size() == 2);
    CHECK(head.children[0].name == "Face" && !head.children[0].clipped && head.children[1].clipped && head.children[1].blend == "mul ");
    CHECK(head.children[1].opacity > .24f && head.children[1].opacity < .26f);
    CHECK(file.layers[1].adjustment && !head.children[0].adjustment);
    CHECK(file.layers[2].name == "\xE7\x9B\xAE\xF0\x9F\x98\x80");
    // The group's mask on its layer: inside its area, and beyond it.
    auto image = file.Pixels(head.children[0]);
    file.ApplyMask(head, image);
    CHECK(image.rgba[3] == 255 && image.rgba[7] == 128 && image.rgba[11] == 0 && image.rgba[15] == 128);
}

void Gray()
{
    Source layer;
    layer.area = { 0, 0, 2, 1 };
    layer.channels = { { 0, [](int x, int) { return 50 + x; } } };
    Format format;
    format.mode = 1;
    const auto file = PsdFile::Read(Write(format, 2, 1, { layer }));
    CHECK((file.Pixels(file.layers[0]).rgba == Bytes { 50, 50, 50, 255, 51, 51, 51, 255 }));
}

// Whatever is wrong with a file, it ends with a reason.
void Damaged()
{
    const auto reason = [](Bytes bytes)
    {
        try { const auto file = PsdFile::Read(std::move(bytes)); for (const auto& layer : file.layers) file.Pixels(layer); }
        catch (const std::runtime_error& error) { return std::string(error.what()); }
        return std::string();
    };
    CHECK(reason({ 1, 2, 3 }) == "This is not a Photoshop file");
    Source layer;
    layer.area = { 0, 0, 8, 8 };
    layer.channels = { { 0, Red }, { 1, Green }, { 2, Blue } };
    Format colors;
    colors.mode = 4;
    CHECK(reason(Write(colors, 8, 8, { layer })).find("RGB") != std::string::npos);
    CHECK(reason(Write({}, 8, 8, {})).find("no layers") != std::string::npos);
    for (const Packing packing : { Raw, Runs, Zip })
    {
        const Bytes good = Write({ 8, false, packing }, 8, 8, { layer });
        CHECK(reason(good).empty());
        for (size_t length = 0; length + 3 < good.size(); length += 7) CHECK(!reason(Bytes(good.begin(), good.begin() + length)).empty());
        // Any one byte changed: a reason or another picture, never a crash.
        for (size_t at = 0; at < good.size(); ++at)
            for (const int value : { 0, 127, 255 }) { Bytes bad = good; bad[at] = static_cast<uint8_t>(value); reason(std::move(bad)); }
    }
}

// ---- The prefab, and a later version of the drawing ----
using namespace Engine::Components;
using Engine::Core::Object;
using Engine::Serialization::SceneSerializer;

Source Part(const char* name, uint32_t id, PsdFile::Area area, int red, const char* blend = "norm")
{
    Source layer;
    layer.name = name;
    layer.id = id;
    layer.area = area;
    layer.blend = blend;
    layer.channels = { { -1, [](int, int) { return 255; } }, { 0, [red](int, int) { return red; } }, { 1, Red }, { 2, Blue } };
    return layer;
}
Source Fold(const char* name, uint32_t id, int section) { Source layer; layer.name = name; layer.id = id; layer.section = section; return layer; }

struct Loaded
{
    Engine::Scene::Scene scene;
    Object* root = nullptr;
    explicit Loaded(const std::string& path) { root = SceneSerializer::InstantiatePrefab(scene, path); }
    Object* Find(const char* name) const
    {
        Object* found = nullptr;
        const std::function<void(Object&)> look = [&](Object& object) { if (!found && object.name == name) found = &object; for (auto* child : object.Children) look(*child); };
        if (root) look(*root);
        return found;
    }
};
bool Near(float a, float b, float by = 1e-3f) { return std::abs(a - b) <= by; }
// The middle of its image, for one of `size` units, where nothing around it is turned or larger.
glm::vec2 Middle(const Object& object, const glm::vec2& size)
{
    const auto* sprite = object.GetComponent<Sprite>();
    return glm::vec2(object.transform.GetWorldMatrix()[3]) + (glm::vec2(.5f) - glm::vec2(sprite->pivotX, sprite->pivotY)) * size;
}

void Updates(const std::filesystem::path& folder, bool rigged)
{
    namespace fs = std::filesystem;
    using Engine::Editor::PsdImporter;
    const std::string drawing = (folder / (rigged ? "Rigged.psd" : "Plain.psd")).string();
    const auto draw = [&](int width, int height, const std::vector<Source>& layers) { const auto bytes = Write({}, width, height, layers); std::ofstream(drawing, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())); };
    const std::vector<Source> first {
        Part("Shirt", 1, { 60, 150, 140, 200 }, 200), Part("Cape", 2, { 20, 150, 50, 190 }, 90),
        Fold("", 3, 3), Part("Face", 4, { 60, 40, 140, 140 }, 220), Part("Eye White L", 5, { 104, 80, 130, 96 }, 250), Part("Iris L", 6, { 112, 82, 122, 94 }, 40),
        Part("Hair Front", 7, { 50, 30, 150, 70 }, 60), Fold("Head", 8, 1) };
    draw(200, 200, first);
    PsdImporter::Options options;
    options.rig = rigged;
    const auto made = PsdImporter::Import(drawing, folder.string(), options);
    CHECK(made.success);
    if (!made.success) { std::fprintf(stderr, "%s\n", made.message.c_str()); return; }
    CHECK(PsdImporter::Update(made.prefabPath, {}).message == "Nothing in the drawing has changed.");

    // What somebody does to it in the editor.
    size_t bones = 0, parameters = 0;
    glm::mat4 rest(1.f);
    std::vector<glm::vec2> turn;
    {
        Loaded prefab(made.prefabPath);
        CHECK(prefab.Find("Hair Front") && prefab.Find("Face"));
        prefab.Find("Hair Front")->name = "Fringe";
        prefab.Find("Face")->GetComponent<Sprite>()->alpha = .5f;
        prefab.Find("Shirt")->transform.position.y -= .1f;
        if (rigged)
        {
            bones = prefab.root->GetComponent<Skeleton>()->jointNodes.size();
            parameters = prefab.root->GetComponent<ControlRig>()->parameters.size();
            rest = prefab.Find("Face")->transform.GetWorldMatrix();
            turn = prefab.Find("Face")->GetComponent<SpriteWarp>()->shapes.front().offsets;
        }
        CHECK(SceneSerializer::SavePrefab(*prefab.root, made.prefabPath));
    }

    // The face goes further to the right, the fringe has another name and place, the shirt another blend mode, a nose is new,
    // the cape is gone, and the canvas has grown on one side.
    const auto right = [](Source layer, int by) { layer.area.left += by; layer.area.right += by; return layer; };
    const std::vector<Source> second {
        right(Part("Shirt", 1, { 60, 150, 140, 200 }, 200, "mul "), 40),
        Fold("", 3, 3), right(Part("Face", 4, { 60, 40, 150, 140 }, 220), 40), right(Part("Nose", 9, { 96, 100, 104, 110 }, 180), 40),
        right(Part("Eye White L", 5, { 104, 80, 130, 96 }, 250), 40), right(Part("Iris L", 6, { 112, 82, 122, 94 }, 40), 40),
        right(Part("Bangs", 7, { 50, 26, 150, 66 }, 60), 40), Fold("Head", 8, 1) };
    draw(280, 200, second);
    const auto again = PsdImporter::Update(made.prefabPath, {});
    CHECK(again.success);
    if (!again.success) { std::fprintf(stderr, "%s\n", again.message.c_str()); return; }
    {
        Loaded prefab(made.prefabPath);
        auto *face = prefab.Find("Face"), *nose = prefab.Find("Nose"), *fringe = prefab.Find("Fringe"), *shirt = prefab.Find("Shirt"), *cape = prefab.Find("Cape");
        CHECK(face && nose && fringe && shirt && cape && !prefab.Find("Bangs"));
        if (!face || !nose || !fringe || !shirt || !cape) return;
        // Images have a clear edge of 2 pixels.
        CHECK(Near(Middle(*face, { .94f, 1.04f }).x, .05f) && Near(Middle(*face, { .94f, 1.04f }).y, .1f));
        CHECK(Near(Middle(*fringe, { 1.04f, .44f }).y, .54f) && Near(Middle(*nose, { .12f, .14f }).x, 0.f));
        CHECK(Near(face->GetComponent<Sprite>()->alpha, .5f) && shirt->GetComponent<Sprite>()->blend == "Multiply" && Near(shirt->transform.position.y, -.85f));
        CHECK(!cape->enabled && face->enabled && nose->enabled && nose->Parent == face->Parent && nose->Parent->name == "Head");
        const auto depth = [](const Object* object) { return object->transform.GetWorldMatrix()[3].z; };
        CHECK(depth(nose) < depth(face) && depth(nose) > depth(prefab.Find("Eye White L")));
        CHECK(fs::exists(fs::path(made.prefabPath).parent_path() / "Layers" / "Nose.png") && fs::exists(fs::path(made.prefabPath).parent_path() / "Layers" / "Nose.png.meta"));
        if (rigged)
        {
            auto* skeleton = prefab.root->GetComponent<Skeleton>();
            const auto& nodes = prefab.root->GetComponent<Model>()->ResolveNodes();
            CHECK(skeleton->jointNodes.size() == bones + 1 && skeleton->inverseBindMatrices.size() == bones + 1 && nodes[skeleton->jointNodes.back()] == nose);
            CHECK(prefab.root->GetComponent<ControlRig>()->parameters.size() == parameters && nose->GetComponent<SpriteWarp>());
            // The bone has not moved, and the face turns as before: at its left edge, and at what was its right one.
            CHECK(face->transform.GetWorldMatrix() == rest);
            const auto* warp = face->GetComponent<SpriteWarp>();
            const auto& now = warp->shapes.front().offsets;
            for (const float x : { 0.f, .5f, 1.f })
            {
                const float by = SpriteWarp::Sample(now, warp->columns, warp->rows, { x * .84f / .94f, .5f }).x * .94f;
                CHECK(Near(by, SpriteWarp::Sample(turn, warp->columns, warp->rows, { x, .5f }).x * .84f, .01f));
            }
        }
        else CHECK(Near(face->GetComponent<Sprite>()->pivotX, .5f));
    }
    CHECK(PsdImporter::Update(made.prefabPath, {}).message == "Nothing in the drawing has changed.");

    // Back to the first one with the cape in front, and then that twice as large in pixels: the same places as at first.
    std::vector<Source> third = first;
    std::swap(third[0], third[1]);
    draw(200, 200, third);
    const auto last = PsdImporter::Update(made.prefabPath, {});
    CHECK(last.success && last.message.find("gone") != std::string::npos);
    for (auto& layer : third) layer.area = { layer.area.left * 2 + 2, layer.area.top * 2 + 2, layer.area.right * 2 - 2, layer.area.bottom * 2 - 2 };
    for (auto& layer : third) if (layer.section) layer.area = {};
    draw(400, 400, third);
    const auto large = PsdImporter::Update(made.prefabPath, {});
    CHECK(large.success && large.note.find("times as large") != std::string::npos);
    Loaded prefab(made.prefabPath);
    auto *face = prefab.Find("Face"), *cape = prefab.Find("Cape");
    CHECK(cape && cape->enabled && prefab.Find("Nose") && !prefab.Find("Nose")->enabled);
    CHECK(face && Near(Middle(*face, { .84f, 1.04f }).x, 0.f, .03f) && Near(face->GetComponent<Sprite>()->pixelsPerUnit, 200.f, 4.f));

    CHECK(!PsdImporter::Update(made.prefabPath, (folder / "none.psd").string()).success);
    CHECK(!PsdImporter::Update(drawing, {}).success);
}

// Layers that change places, and nothing else.
void Order(const std::filesystem::path& folder)
{
    using Engine::Editor::PsdImporter;
    const std::string drawing = (folder / "Order.psd").string();
    // Groups and layers of one name become objects with names of their own.
    std::vector<Source> alike;
    for (int i = 0; i < 2; ++i) for (auto& layer : { Fold("", 0, 3), Part("Same", 0, { 10, 10, 30, 30 }, 10), Fold("Group", 0, 1) }) alike.push_back(layer);
    {
        const auto bytes = Write({}, 64, 64, alike);
        const std::string twice = (folder / "Twice.psd").string();
        std::ofstream(twice, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        Loaded prefab(PsdImporter::Import(twice, folder.string(), {}).prefabPath);
        CHECK(prefab.Find("Group") && prefab.Find("Group 2") && prefab.Find("Same") && prefab.Find("Group 2 Same"));
    }
    std::vector<Source> layers { Part("One", 1, { 10, 10, 30, 30 }, 10), Part("Two", 2, { 20, 20, 50, 50 }, 20), Part("Three", 3, { 30, 30, 60, 60 }, 30) };
    const auto draw = [&] { const auto bytes = Write({}, 64, 64, layers); std::ofstream(drawing, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())); };
    draw();
    const auto made = PsdImporter::Import(drawing, folder.string(), {});
    CHECK(made.success);
    std::swap(layers[0], layers[2]);
    layers[1].clipped = true;
    draw();
    CHECK(PsdImporter::Update(made.prefabPath, {}).message.find("another order") != std::string::npos);
    Loaded prefab(made.prefabPath);
    auto *one = prefab.Find("One"), *two = prefab.Find("Two"), *three = prefab.Find("Three");
    CHECK(one && two && three);
    if (!one || !two || !three) return;
    CHECK(three->transform.position.z > two->transform.position.z && two->transform.position.z > one->transform.position.z);
    CHECK(two->GetComponent<Sprite>()->clipTo.IsAssigned() && Engine::Core::ResolveComponentReference<Transform>(two, two->GetComponent<Sprite>()->clipTo) == &three->transform);
}

void Prefabs()
{
    namespace fs = std::filesystem;
#ifdef _WIN32
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
#endif
    const fs::path folder = fs::temp_directory_path() / ("PsdFileTests_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(folder);
    Updates(folder, false);
    Updates(folder, true);
    Order(folder);
    std::error_code ignored;
    fs::remove_all(folder, ignored);
#ifdef _WIN32
    if (SUCCEEDED(com)) CoUninitialize();
#endif
}
}

int main()
{
    Packings(); Tree(); Gray(); Damaged(); Prefabs();
    std::printf(failures ? "%d FAILED\n" : "PsdFile tests passed\n", failures);
    return failures != 0;
}
