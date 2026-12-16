#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <vector>

#include "world/collision/CollisionMap.h"
#include "world/region/Plane.h"

namespace eld::world {

class Region {
public:
    static constexpr std::size_t PlaneCount = 4;
    using Terrains = std::array<Terrain, PlaneCount>;

    explicit Region(std::uint16_t regionId);
    Region(std::uint16_t regionId, Terrains terrains, std::vector<Location> locations = {});

    const std::array<Plane, PlaneCount>& planes() const { return planes_; }
    const Plane& plane(std::size_t level) const { return planes_.at(level); }
    static TerrainOrigin originFor(std::uint16_t id);
    TerrainOrigin origin() const { return originFor(id); }
    static constexpr std::size_t width() { return Terrain::Size; }
    static constexpr std::size_t height() { return Terrain::Size; }

    // Absolute source-layer access for consumers spanning more than one plane.
    TerrainLayerPosition layerPosition(std::size_t level, int x, int y) const;
    bool contains(TerrainLayerPosition position) const;
    const Tile& tile(TerrainLayerPosition position) const;
    TerrainCornerHeights cornerHeights(TerrainLayerPosition position) const;
    float heightAt(TerrainLayerPosition position, TileLocalPosition local) const;

    const Location& location(std::size_t ordinal) const;
    auto locations() const {
        return std::views::iota(std::size_t{0}, locationAnchors_.size()) |
            std::views::transform([this](std::size_t ordinal) -> const Location& { return location(ordinal); });
    }

    std::uint16_t id;
    CollisionMap collision;

private:
    struct LocationAnchor {
        Position position;
        std::uint8_t level;
        std::size_t index;
    };

    Position localPosition(TerrainLayerPosition position) const;

    std::array<Plane, PlaneCount> planes_;
    // Values, so copies and moves still address their own tile-owned locations.
    std::vector<LocationAnchor> locationAnchors_;
};

}
