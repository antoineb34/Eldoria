#pragma once

#include <cstdint>
#include <vector>

#include "image/RgbaImage.h"
#include "world/Position.h"

namespace eld::graphics {

inline constexpr int MinimapPixelsPerTile = 4;

struct MinimapIcon {
    eld::world::TilePosition tile;
    std::uint16_t spriteId;
};

struct Minimap {
    // The origin is southwest and image rows run north to south.
    // Uncovered pixels have zero alpha. Icons stay separate so they can face up on screen.
    eld::world::TerrainOrigin origin;
    eld::graphics::RgbaImage image;
    std::vector<MinimapIcon> icons;
};

}
