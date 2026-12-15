#pragma once

#include <array>
#include <cstddef>
#include <stdexcept>

#include "map/MapTile.h"

namespace eld::map {

struct TerrainData {
    std::array<MapTile, RegionTileCount> tiles{};

    MapTile& operator[](std::size_t index) {
        return tiles[index];
    }

    const MapTile& operator[](std::size_t index) const {
        return tiles[index];
    }

    MapTile& at(std::size_t index) {
        return tiles.at(index);
    }

    const MapTile& at(std::size_t index) const {
        return tiles.at(index);
    }

    MapTile& tile(
        std::size_t plane,
        std::size_t x,
        std::size_t y
    ) {
        return tiles[checkedTileIndex(plane, x, y)];
    }

    const MapTile& tile(
        std::size_t plane,
        std::size_t x,
        std::size_t y
    ) const {
        return tiles[checkedTileIndex(plane, x, y)];
    }

private:
    static std::size_t checkedTileIndex(
        std::size_t plane,
        std::size_t x,
        std::size_t y
    ) {
        if (plane >= PlaneCount || x >= RegionSize || y >= RegionSize) {
            throw std::out_of_range("Terrain tile coordinates are outside the region");
        }
        return tileIndex(plane, x, y);
    }
};

}
