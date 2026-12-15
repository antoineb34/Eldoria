#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "image/ImageData.h"
#include "world/Position.h"

namespace eld::floor { class FloorStore; }
namespace eld::location { class LocationStore; }
namespace eld::sprite { class SpriteStore; }
namespace eld::texture { class TextureStore; }
namespace eld::world { class World; }

namespace eld::graphics {

inline constexpr int ClassicMinimapPixelsPerTile = 4;

struct ClassicMinimapSceneryOverride {
    std::uint16_t regionId;
    std::size_t locationIndex;
    // An empty ID hides the authored placement.
    std::optional<std::uint16_t> definitionId;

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
    eld::image::ImageData image;
    std::vector<ClassicMinimapIcon> icons;
};

ClassicMinimapMap buildClassicMinimapMap(
    const eld::world::World& world, int effectivePlane,
    const eld::floor::FloorStore& floors, const eld::texture::TextureStore& textures,
    const eld::location::LocationStore& locations, const eld::sprite::SpriteStore& sprites,
    std::span<const ClassicMinimapSceneryOverride> overrides = {});

}
