#pragma once

#include <cstddef>
#include <memory>
#include <span>

#include "minimap/Minimap.h"

namespace eld::floor { class FloorStore; }
namespace eld::location { struct LocationDefinition; }
namespace eld::assets::image { class SpriteStore; class TextureStore; }
namespace eld::world { class World; }

namespace eld::graphics {

struct MinimapSceneryOverride {
    std::uint16_t regionId;
    std::size_t locationIndex;
    // An empty definition hides the authored placement.
    std::shared_ptr<const eld::location::LocationDefinition> definition;

    bool operator==(const MinimapSceneryOverride&) const = default;
};

class MinimapBuilder {
public:
    Minimap build(
        const eld::world::World& world, int effectivePlane,
        const eld::floor::FloorStore& floors, const eld::assets::image::TextureStore& textures,
        const eld::assets::image::SpriteStore& sprites,
        std::span<const MinimapSceneryOverride> overrides = {}) const;
};

}
