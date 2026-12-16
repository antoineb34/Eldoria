#pragma once

#include <map>
#include <string>
#include <variant>
#include <vector>
#include "image/ImageSelection.h"

namespace eld::forge {

struct Fill { std::string selection; graphics::Rgba colour; };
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

using ImageOperation = std::variant<Fill, ReplaceColour, HueShift, Saturation, Brightness, Contrast,
                                    Crop, Resize, Rotate, FlipHorizontal, FlipVertical, Blit, ReplaceRaster, ApplyMask,
                                    DuplicateFrame, ReorderFrames>;

}

namespace eld::forge {

using ImageSelections = std::map<std::string, ImageSelection, std::less<>>;

graphics::RgbaImage blankImage(std::uint32_t width, std::uint32_t height, graphics::Rgba fill = {});
void applyImageOperation(graphics::RgbaImage& image, ImageSelections& selections, const ImageOperation& operation);

}
