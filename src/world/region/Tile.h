#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "world/Position.h"
#include "world/location/Location.h"
#include "world/region/Position.h"

namespace eld::world {

using FloorId = std::uint16_t;

struct TileSurface {
    std::optional<FloorId> underlay;
    std::optional<FloorId> overlay;
    std::uint8_t shape = 0;
    QuarterTurn rotation = QuarterTurn::Zero;

    std::uint8_t overlayShape() const { return overlay ? shape + 1 : 0; }
};

struct TileFlags {
    bool solid = false;
    bool bridge = false;
    bool roof = false;
    bool forceLevelZero = false;
    bool lowMemoryHidden = false;
    bool unknown20 = false;
};

struct Tile {
    Position position;
    std::array<Position, 4> corners; // SW, SE, NE, NW
    TileSurface surface;
    TileFlags flags;
    std::vector<Location> locations;
    std::uint8_t scenePlane = 0;
};

}
