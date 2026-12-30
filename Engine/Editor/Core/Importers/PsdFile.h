#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Engine::Editor
{
// The layers of a Photoshop file (.psd, .psb), as Photoshop, Clip Studio Paint, Krita and others write them:
// 8 or 16 bits a channel, in RGB or gray. Text and shapes come as the pixels the program stored for them;
// layer effects and adjustment layers are not in those.
class PsdFile
{
public:
    // Places are pixels of the canvas, right and bottom not included.
    struct Area
    {
        int left = 0, top = 0, right = 0, bottom = 0;
        int Width() const { return right > left ? right - left : 0; }
        int Height() const { return bottom > top ? bottom - top : 0; }
        bool Empty() const { return !Width() || !Height(); }
    };
    struct Channel { int id = 0; size_t offset = 0, length = 0; };
    // A layer mask: how much of the layer shows, `outside` beyond its area.
    struct Mask { Area area; uint8_t outside = 0; bool enabled = false; };
    struct Layer
    {
        std::string name;               // UTF-8
        std::string blend = "norm";     // Photoshop's four letters: "norm", "mul ", "pass"
        uint32_t id = 0;                // the program's number for it, 0 if there is none
        Area area;
        float opacity = 1.f;            // with the fill opacity
        bool visible = true;
        bool clipped = false;           // shows only on the layer or group below it
        bool group = false;
        bool adjustment = false;        // changes what is below it and has no pixels of its own
        Mask mask;
        std::vector<Channel> channels;
        std::vector<Layer> children;    // from the lowest up
    };
    struct Image { Area area; std::vector<uint8_t> rgba; };

    // Throws std::runtime_error with what is wrong, or not supported.
    static PsdFile Load(const std::filesystem::path& path);
    static PsdFile Read(std::vector<uint8_t> bytes);

    int width = 0, height = 0;
    std::vector<Layer> layers;          // from the lowest up

    // The layer's own pixels with its mask, without its opacity; not multiplied by alpha.
    Image Pixels(const Layer& layer) const;
    // Takes `mask`, of the layer it belongs to, off an image (a group's mask covers all in it).
    void ApplyMask(const Layer& owner, Image& image) const;

private:
    std::vector<uint8_t> Plane(const Channel& channel, const Area& area) const;
    std::vector<uint8_t> m_bytes;
    int m_depth = 8;
    bool m_gray = false, m_large = false;
};
}
