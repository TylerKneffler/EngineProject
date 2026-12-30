#include "Editor/Core/Importers/PsdFile.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <miniz.h>
#include <stdexcept>

// The format: "Adobe Photoshop File Formats Specification". Numbers are big-endian.
namespace Engine::Editor
{
namespace
{
constexpr int LargestSide = 300000;             // of a .psb
constexpr int64_t MostPixels = 1ll << 28;       // of one layer: 1 GB as RGBA

[[noreturn]] void Broken() { throw std::runtime_error("The file is damaged or not complete"); }

struct Reader
{
    const std::vector<uint8_t>& bytes;
    size_t at = 0, end = 0;

    void Need(size_t count) const { if (at > end || count > end - at) Broken(); }
    uint8_t U8() { Need(1); return bytes[at++]; }
    uint16_t U16() { Need(2); at += 2; return static_cast<uint16_t>(bytes[at - 2] << 8 | bytes[at - 1]); }
    uint32_t U32() { const uint32_t high = U16(); return high << 16 | U16(); }
    uint64_t U64() { const uint64_t high = U32(); return high << 32 | U32(); }
    int32_t I32() { return static_cast<int32_t>(U32()); }
    size_t Length(bool large) { const uint64_t length = large ? U64() : U32(); Need(static_cast<size_t>(length)); return static_cast<size_t>(length); }
    std::string Text(size_t count) { Need(count); at += count; return std::string(bytes.begin() + (at - count), bytes.begin() + at); }
    void Skip(size_t count) { Need(count); at += count; }
    // The next `length` bytes, which this reader passes over.
    Reader Part(size_t length) { Need(length); Reader part { bytes, at, at + length }; at += length; return part; }
    size_t Left() const { return end > at ? end - at : 0; }
};

void AppendUtf8(std::string& text, uint32_t code)
{
    if (code < 0x80) text += static_cast<char>(code);
    else if (code < 0x800) { text += static_cast<char>(0xC0 | code >> 6); text += static_cast<char>(0x80 | (code & 63)); }
    else if (code < 0x10000) { text += static_cast<char>(0xE0 | code >> 12); text += static_cast<char>(0x80 | (code >> 6 & 63)); text += static_cast<char>(0x80 | (code & 63)); }
    else { text += static_cast<char>(0xF0 | code >> 18); for (const int shift : { 12, 6, 0 }) text += static_cast<char>(0x80 | (code >> shift & 63)); }
}

PsdFile::Area ReadArea(Reader& in)
{
    PsdFile::Area area;
    area.top = in.I32(); area.left = in.I32(); area.bottom = in.I32(); area.right = in.I32();
    for (const int side : { area.top, area.left, area.bottom, area.right }) if (side < -LargestSide || side > LargestSide) Broken();
    if (static_cast<int64_t>(area.Width()) * area.Height() > MostPixels) throw std::runtime_error("A layer is larger than 268 million pixels");
    return area;
}

// These say what a layer does instead of holding its pixels.
bool IsAdjustment(const std::string& key)
{
    static const char* const keys[] { "levl", "curv", "brit", "blnc", "hue ", "hue2", "selc", "mixr", "grdm", "phfl", "post", "thrs", "nvrt", "expA", "vibA", "blwh", "clrL" };
    return std::any_of(std::begin(keys), std::end(keys), [&](const char* item) { return key == item; });
}

// In .psb files the lengths of these blocks have eight bytes.
bool HasLongLength(const std::string& key)
{
    static const char* const keys[] { "LMsk", "Lr16", "Lr32", "Layr", "Mt16", "Mt32", "Mtrn", "Alph", "FMsk", "lnk2", "FEid", "FXid", "PxSD" };
    return std::any_of(std::begin(keys), std::end(keys), [&](const char* item) { return key == item; });
}

// Calls with each "8BIM" block: its key and what is in it.
template<typename Visit> void Blocks(Reader& in, bool large, Visit&& visit)
{
    while (in.Left() >= 12)
    {
        // Programs pad the blocks differently.
        const auto signature = [&] { return !std::memcmp(&in.bytes[in.at], "8BIM", 4) || !std::memcmp(&in.bytes[in.at], "8B64", 4); };
        for (int pad = 0; pad < 3 && !signature() && in.Left() > 12; ++pad) ++in.at;
        if (!signature()) return;
        in.Skip(4);
        const std::string key = in.Text(4);
        visit(key, in.Part(in.Length(large && HasLongLength(key))));
    }
}

enum class Section { None, Folder, End };
struct Record { PsdFile::Layer layer; Section section = Section::None; };

Record ReadRecord(Reader& in, bool large)
{
    Record record;
    auto& layer = record.layer;
    layer.area = ReadArea(in);
    const int channels = in.U16();
    if (channels > 60) Broken();
    for (int i = 0; i < channels; ++i)
    {
        PsdFile::Channel channel;
        channel.id = static_cast<int16_t>(in.U16());
        channel.length = static_cast<size_t>(large ? in.U64() : in.U32());
        layer.channels.push_back(channel);
    }
    if (in.Text(4) != "8BIM") Broken();
    layer.blend = in.Text(4);
    float opacity = in.U8() / 255.f;
    layer.clipped = in.U8() != 0;
    layer.visible = !(in.U8() & 2);
    in.Skip(1);
    Reader extra = in.Part(in.Length(false));
    if (Reader mask = extra.Part(extra.Length(false)); mask.Left() >= 18)
    {
        layer.mask.area = ReadArea(mask);
        layer.mask.outside = mask.U8();
        layer.mask.enabled = !(mask.U8() & 2);
    }
    extra.Skip(extra.Length(false));    // blending ranges
    const size_t letters = extra.U8();
    layer.name = extra.Text(letters);
    extra.Skip(std::min((4 - (letters + 1) % 4) % 4, extra.Left()));
    Blocks(extra, large, [&](const std::string& key, Reader data)
    {
        if (key == "luni")
        {
            std::string name;
            for (uint32_t left = data.U32(); left && data.Left() >= 2; --left)
            {
                uint32_t code = data.U16();
                if (code >= 0xD800 && code < 0xDC00 && left > 1 && data.Left() >= 2) { code = 0x10000 + ((code - 0xD800) << 10) + (data.U16() - 0xDC00); --left; }
                if (code) AppendUtf8(name, code);
            }
            layer.name = name;
        }
        else if ((key == "lsct" || key == "lsdk") && data.Left() >= 4)
        {
            const uint32_t type = data.U32();
            record.section = type == 1 || type == 2 ? Section::Folder : type == 3 ? Section::End : Section::None;
            if (record.section == Section::Folder && data.Left() >= 8) { data.Skip(4); layer.blend = data.Text(4); }
        }
        else if (key == "lyid" && data.Left() >= 4) layer.id = data.U32();
        else if (key == "iOpa" && data.Left()) opacity *= data.U8() / 255.f;
        else if (IsAdjustment(key)) layer.adjustment = true;
    });
    layer.opacity = opacity;
    return record;
}

void UnpackBits(Reader& in, uint8_t* out, size_t count)
{
    size_t done = 0;
    while (done < count && in.Left())
    {
        const int run = static_cast<int8_t>(in.U8());
        if (run == -128) continue;
        const size_t length = std::min<size_t>(run >= 0 ? run + 1 : 1 - run, count - done);
        if (run < 0) std::memset(out + done, in.U8(), length);
        else { in.Need(length); std::memcpy(out + done, &in.bytes[in.at], length); in.at += length; }
        done += length;
    }
    if (done < count) Broken();
}
}

PsdFile PsdFile::Load(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("Could not open " + path.u8string());
    std::vector<uint8_t> bytes(static_cast<size_t>(file.tellg()));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file) throw std::runtime_error("Could not read " + path.u8string());
    return Read(std::move(bytes));
}

PsdFile PsdFile::Read(std::vector<uint8_t> bytes)
{
    PsdFile file;
    file.m_bytes = std::move(bytes);
    Reader in { file.m_bytes, 0, file.m_bytes.size() };
    if (in.Left() < 26 || in.Text(4) != "8BPS") throw std::runtime_error("This is not a Photoshop file");
    const int version = in.U16();
    if (version != 1 && version != 2) throw std::runtime_error("Photoshop file version " + std::to_string(version) + " is not supported");
    file.m_large = version == 2;
    in.Skip(8);     // reserved, and the merged image's channels
    file.height = in.I32();
    file.width = in.I32();
    file.m_depth = in.U16();
    const int mode = in.U16();
    if (file.width <= 0 || file.height <= 0 || file.width > LargestSide || file.height > LargestSide) Broken();
    if (mode != 1 && mode != 3) throw std::runtime_error("Only RGB and grayscale files can be read. Save a copy in RGB color");
    if (file.m_depth != 8 && file.m_depth != 16) throw std::runtime_error("Files with " + std::to_string(file.m_depth) + " bits a channel cannot be read. Save a copy with 8 or 16");
    file.m_gray = mode == 1;
    in.Skip(in.Length(false));      // color mode
    in.Skip(in.Length(false));      // image resources

    std::vector<Record> records;
    const auto readLayers = [&](Reader part)
    {
        const int count = std::abs(static_cast<int>(static_cast<int16_t>(part.U16())));
        for (int i = 0; i < count; ++i) records.push_back(ReadRecord(part, file.m_large));
        for (auto& record : records)
            for (auto& channel : record.layer.channels)
            {
                channel.offset = part.at;
                part.Skip(channel.length);
            }
    };
    Reader all = in.Part(in.Length(file.m_large));
    if (all.Left())
    {
        Reader layers = all.Part(all.Length(file.m_large));
        if (layers.Left() >= 2) readLayers(layers);
        // With 16 bits the layers are in a block after the global mask.
        if (records.empty() && all.Left() >= 4)
        {
            all.Skip(all.Length(false));
            Blocks(all, file.m_large, [&](const std::string& key, Reader data) { if (records.empty() && (key == "Lr16" || key == "Layr") && data.Left() >= 2) readLayers(data); });
        }
    }
    if (records.empty()) throw std::runtime_error("The file has no layers, only one flat image");

    // The end of a group comes first, then what is in it, then the group.
    std::vector<std::vector<Layer>> open(1);
    for (auto& record : records)
        if (record.section == Section::End) open.emplace_back();
        else if (record.section == Section::Folder)
        {
            record.layer.group = true;
            if (open.size() > 1) { record.layer.children = std::move(open.back()); open.pop_back(); }
            open.back().push_back(std::move(record.layer));
        }
        else open.back().push_back(std::move(record.layer));
    for (; open.size() > 1; open.pop_back())
        for (auto& layer : open.back()) open[open.size() - 2].push_back(std::move(layer));
    file.layers = std::move(open.front());
    return file;
}

std::vector<uint8_t> PsdFile::Plane(const Channel& channel, const Area& area) const
{
    const size_t columns = area.Width(), rows = area.Height(), sample = m_depth / 8, row = columns * sample;
    std::vector<uint8_t> raw(row * rows), plane(columns * rows);
    if (raw.empty() || channel.length < 2) return plane;
    Reader in { m_bytes, channel.offset, channel.offset + channel.length };
    const int compression = in.U16();
    if (compression == 0)
    {
        in.Need(raw.size());
        std::memcpy(raw.data(), &m_bytes[in.at], raw.size());
    }
    else if (compression == 1)
    {
        std::vector<size_t> lengths(rows);
        for (auto& length : lengths) length = m_large ? in.U32() : in.U16();
        for (size_t y = 0; y < rows; ++y)
        {
            Reader line = in.Part(lengths[y]);
            UnpackBits(line, raw.data() + y * row, row);
        }
    }
    else if (compression == 2 || compression == 3)
    {
        mz_ulong length = static_cast<mz_ulong>(raw.size());
        if (mz_uncompress(raw.data(), &length, &m_bytes[in.at], static_cast<mz_ulong>(in.Left())) != MZ_OK || length != raw.size()) Broken();
        if (compression == 3)       // each sample is the difference to the one before it
            for (size_t y = 0; y < rows; ++y)
            {
                uint8_t* line = raw.data() + y * row;
                for (size_t x = 1; x < columns; ++x)
                    if (sample == 1) line[x] = static_cast<uint8_t>(line[x] + line[x - 1]);
                    else
                    {
                        const unsigned sum = (line[2 * x] << 8 | line[2 * x + 1]) + (line[2 * x - 2] << 8 | line[2 * x - 1]);
                        line[2 * x] = static_cast<uint8_t>(sum >> 8);
                        line[2 * x + 1] = static_cast<uint8_t>(sum);
                    }
            }
    }
    else throw std::runtime_error("A layer is compressed in an unknown way");
    if (sample == 1) return raw;
    for (size_t i = 0; i < plane.size(); ++i) plane[i] = static_cast<uint8_t>(((raw[2 * i] << 8 | raw[2 * i + 1]) * 255u + 32767u) / 65535u);
    return plane;
}

PsdFile::Image PsdFile::Pixels(const Layer& layer) const
{
    Image image;
    image.area = layer.area;
    if (layer.group || layer.area.Empty()) { image.area = {}; return image; }
    const size_t count = static_cast<size_t>(layer.area.Width()) * layer.area.Height();
    image.rgba.assign(count * 4, 0);
    for (size_t i = 0; i < count; ++i) image.rgba[i * 4 + 3] = 255;    // a background layer has no alpha
    for (const auto& channel : layer.channels)
    {
        const int to = channel.id == -1 ? 3 : m_gray ? (channel.id == 0 ? 0 : -1) : channel.id >= 0 && channel.id < 3 ? channel.id : -1;
        if (to < 0) continue;
        const auto plane = Plane(channel, layer.area);
        for (size_t i = 0; i < count; ++i) image.rgba[i * 4 + to] = plane[i];
        if (m_gray && to == 0) for (size_t i = 0; i < count; ++i) image.rgba[i * 4 + 1] = image.rgba[i * 4 + 2] = plane[i];
    }
    ApplyMask(layer, image);
    return image;
}

void PsdFile::ApplyMask(const Layer& owner, Image& image) const
{
    const auto& mask = owner.mask;
    if (!mask.enabled || image.area.Empty()) return;
    const auto channel = std::find_if(owner.channels.begin(), owner.channels.end(), [](const Channel& item) { return item.id == -2; });
    if (channel == owner.channels.end()) return;
    const auto plane = Plane(*channel, mask.area);
    const int across = image.area.Width(), maskAcross = mask.area.Width();
    for (int y = image.area.top; y < image.area.bottom; ++y)
        for (int x = image.area.left; x < image.area.right; ++x)
        {
            const bool inside = x >= mask.area.left && x < mask.area.right && y >= mask.area.top && y < mask.area.bottom;
            const unsigned shown = inside ? plane[static_cast<size_t>(y - mask.area.top) * maskAcross + (x - mask.area.left)] : mask.outside;
            auto& alpha = image.rgba[(static_cast<size_t>(y - image.area.top) * across + (x - image.area.left)) * 4 + 3];
            alpha = static_cast<uint8_t>((alpha * shown + 127u) / 255u);
        }
}
}
