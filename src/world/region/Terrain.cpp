#include "world/region/Terrain.h"

#include <stdexcept>

namespace eld::world {

namespace {

std::size_t index(Position position, int size) {
    if (position.x < 0 || position.x >= size || position.y < 0 || position.y >= size) {
        throw std::out_of_range("Local position is outside the terrain grid");
    }
    return static_cast<std::size_t>(position.x * size + position.y);
}

constexpr int Width = Terrain::BorderWidth;
constexpr int Size = Terrain::Size;
constexpr int Span = Size + 2 * Width;
constexpr int BorderCount = 2 * Width * (Span + Size);

// West and east strips include the diagonal corners. South and north fit between them.
std::optional<std::size_t> borderIndex(Position p) {
    if (p.x < -Width || p.x >= Size + Width || p.y < -Width || p.y >= Size + Width) {
        return std::nullopt;
    }
    if (p.x < 0 || p.x >= Size) {
        const int column = p.x < 0 ? p.x + Width : p.x - Size + Width;
        return static_cast<std::size_t>(column * Span + p.y + Width);
    }
    if (p.y < 0 || p.y >= Size) {
        const int row = p.y < 0 ? p.y + Width : p.y - Size + Width;
        return static_cast<std::size_t>(2 * Width * Span + row * Size + p.x);
    }
    return std::nullopt;
}

}

Terrain::Terrain() : Terrain(0) {}

Terrain::Terrain(std::uint8_t scenePlane) : tiles_(TileCount), corners_(CornerCount) {
    for (int x = 0; x < CornerSize; ++x) {
        for (int y = 0; y < CornerSize; ++y) {
            corner({x, y}).position = {x, y};
        }
    }
    for (int x = 0; x < Size; ++x) {
        for (int y = 0; y < Size; ++y) {
            auto& cell = tile({x, y});
            cell.position = {x, y};
            cell.scenePlane = scenePlane;
            cell.corners = {{{x, y}, {x + 1, y}, {x + 1, y + 1}, {x, y + 1}}};
        }
    }
}

bool Terrain::contains(Position position) {
    return position.x >= 0 && position.x < Size && position.y >= 0 && position.y < Size;
}

Tile& Terrain::tile(Position position) { return tiles_.at(index(position, Size)); }
const Tile& Terrain::tile(Position position) const { return tiles_.at(index(position, Size)); }
Corner& Terrain::corner(Position position) { return corners_.at(index(position, CornerSize)); }
const Corner& Terrain::corner(Position position) const { return corners_.at(index(position, CornerSize)); }

void Terrain::setBorderSample(Position p, float height, std::optional<FloorId> underlay) {
    const auto slot = borderIndex(p);
    if (!slot) {
        throw std::out_of_range("Expected a position in the terrain border");
    }
    if (border_.empty()) {
        border_.resize(BorderCount);
    }
    border_[*slot] = {height, underlay};
}

std::optional<float> Terrain::sampleHeight(Position p) const {
    if (contains(p)) {
        return corner(p).height;
    }
    const auto slot = borderIndex(p);
    if (slot && !border_.empty() && border_[*slot].height) {
        return border_[*slot].height;
    }
    // Keep the existing outer corner when this particular neighbor is missing.
    if (p.x >= 0 && p.y >= 0 && p.x < CornerSize && p.y < CornerSize) {
        return corner(p).height;
    }
    return std::nullopt;
}

std::optional<FloorId> Terrain::sampleUnderlay(Position p) const {
    if (contains(p)) {
        return tile(p).surface.underlay;
    }
    const auto slot = borderIndex(p);
    if (slot && !border_.empty()) {
        return border_[*slot].underlay;
    }
    return std::nullopt;
}

TerrainCornerHeights Terrain::cornerHeights(Position position) const {
    const auto& corners = tile(position).corners;
    return {corner(corners[0]).height, corner(corners[1]).height,
            corner(corners[2]).height, corner(corners[3]).height};
}

float TerrainCornerHeights::average() const {
    return (southwest + southeast + northeast + northwest) * 0.25f;
}

float Terrain::heightAt(Position position, TileLocalPosition local) const {
    if (local.x < 0.0f || local.x > 1.0f || local.y < 0.0f || local.y > 1.0f) {
        throw std::out_of_range("Tile-local position must be between 0 and 1");
    }
    const auto heights = cornerHeights(position);
    const float south = heights.southwest + (heights.southeast - heights.southwest) * local.x;
    const float north = heights.northwest + (heights.northeast - heights.northwest) * local.x;
    return south + (north - south) * local.y;
}

}
