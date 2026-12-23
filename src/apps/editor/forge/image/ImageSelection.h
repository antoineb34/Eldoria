#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>
#include "image/RgbaImage.h"

namespace eld::forge {

struct Point {
    std::uint32_t x, y;
    bool operator==(const Point&) const = default;
};
struct Rectangle {
    Point origin;
    std::uint32_t width, height;
    bool operator==(const Rectangle&) const = default;
};
struct EntireImage {};
struct Ellipse { Rectangle bounds; };
struct Polygon { std::vector<Point> points; };
struct MatchingColour { graphics::Rgba colour; };
struct ColourRange { graphics::Rgba colour; std::uint8_t tolerance; };
struct ConnectedRegion { Point seed; std::uint8_t tolerance; };
struct BitmapMask { std::uint32_t width, height; std::vector<std::uint8_t> pixels; };
using SelectionShape = std::variant<EntireImage, Rectangle, Ellipse, Polygon, MatchingColour,
                                    ColourRange, ConnectedRegion, BitmapMask>;

struct Selection {
    std::string name;
    SelectionShape shape;
};

struct ImageSelection {
    BitmapMask mask;
    std::size_t count = 0;
    std::optional<Rectangle> bounds;
};

ImageSelection selectPixels(const graphics::RgbaImage& image, const SelectionShape& shape);
BitmapMask connectedPixels(const graphics::RgbaImage& image, ConnectedRegion region, const BitmapMask* boundary = nullptr);
bool withinColour(graphics::Rgba pixel, graphics::Rgba colour, std::uint8_t tolerance);

}
