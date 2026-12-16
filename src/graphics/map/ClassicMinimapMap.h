#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "image/RgbaImage.h"
#include "world/Position.h"

namespace eld::floor { class FloorStore; }
namespace eld::location { struct LocationDefinition; }
namespace eld::assets::image { class SpriteStore; }
namespace eld::assets::image { class TextureStore; }
namespace eld::world { class World; }

namespace eld::graphics {

inline constexpr int ClassicMinimapPixelsPerTile = 4;

struct ClassicMinimapSceneryOverride {
    std::uint16_t regionId;
    std::size_t locationIndex;
    // An empty definition hides the authored placement.
    std::shared_ptr<const eld::location::LocationDefinition> definition;

    bool operator==(const ClassicMinimapSceneryOverride&) const = default;
};

struct ClassicMinimapIcon {
    eld::world::TilePosition tile;
    std::uint16_t spriteId;
};

struct ClassicMinimapMap {
    // The origin is southwest and image rows run north to south.
    // Uncovered pixels have zero alpha. Icons stay separate so they can face up on screen.
    eld::world::TerrainOrigin origin;
    eld::graphics::RgbaImage image;
    std::vector<ClassicMinimapIcon> icons;
};

ClassicMinimapMap buildClassicMinimapMap(
    const eld::world::World& world, int effectivePlane,
    const eld::floor::FloorStore& floors, const eld::assets::image::TextureStore& textures,
    const eld::assets::image::SpriteStore& sprites,
    std::span<const ClassicMinimapSceneryOverride> overrides = {});

}
