#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "image/ImageData.h"
#include "world/Position.h"

namespace eld::floor { class FloorLoader; }
namespace eld::location { class LocationLoader; }
namespace eld::sprite { class SpriteLoader; }
namespace eld::texture { class TextureLoader; }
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
    const eld::floor::FloorLoader& floors, const eld::texture::TextureLoader& textures,
    const eld::location::LocationLoader& locations, const eld::sprite::SpriteLoader& sprites,
    std::span<const ClassicMinimapSceneryOverride> overrides = {});

}
