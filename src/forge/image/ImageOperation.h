#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>
#include "image/ImageSelection.h"

namespace eld::forge {

struct Fill { std::string selection; graphics::Rgba colour; };
inline constexpr std::size_t MaxStrokePoints = 4096;
inline constexpr std::uint8_t MaxStrokeRadius = 31;
struct PencilStroke {
    std::string selection;
    std::vector<Point> points;
    graphics::Rgba colour;
    std::uint8_t radius = 0;
};
struct EraseStroke {
    std::string selection;
    std::vector<Point> points;
    std::uint8_t radius = 0;
};
struct ConnectedFill {
    std::string selection;
    Point seed;
    graphics::Rgba colour;
    std::uint8_t tolerance = 0;
};
struct ReplaceColour { std::string selection; graphics::Rgba from, to; std::uint8_t tolerance = 0; };
struct HueShift { std::string selection; double degrees; };
struct Saturation { std::string selection; double amount; };
struct Brightness { std::string selection; double amount; };
struct Contrast { std::string selection; double amount; };
struct Crop { Rectangle bounds; };
enum class ResizeFilter { Nearest, Bilinear };
struct Resize { std::uint32_t width, height; ResizeFilter filter = ResizeFilter::Nearest; };
struct Rotate { int quarterTurns; };
struct FlipHorizontal {};
struct FlipVertical {};
struct Blit { graphics::RgbaImage source; Point origin; };
struct ReplaceRaster { graphics::RgbaImage source; };
struct ApplyMask { std::string selection; };
struct DuplicateFrame {};
struct ReorderFrames { std::vector<std::uint16_t> order; };
struct SelectSpriteFrame {
    std::uint16_t frame;
    std::optional<std::uint32_t> frameCount = {};
};

using ImageOperation = std::variant<Fill, ReplaceColour, HueShift, Saturation, Brightness, Contrast,
                                    Crop, Resize, Rotate, FlipHorizontal, FlipVertical, Blit, ReplaceRaster, ApplyMask,
                                    DuplicateFrame, ReorderFrames, SelectSpriteFrame,
                                    PencilStroke, EraseStroke, ConnectedFill>;

}

namespace eld::forge {

using ImageSelections = std::map<std::string, ImageSelection, std::less<>>;

graphics::RgbaImage blankImage(std::uint32_t width, std::uint32_t height, graphics::Rgba fill = {});
void applyImageOperation(graphics::RgbaImage& image, ImageSelections& selections, const ImageOperation& operation);

}
