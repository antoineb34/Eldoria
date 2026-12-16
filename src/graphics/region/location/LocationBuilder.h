#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include <span>

#include "PlacedLocation.h"

#include "model/ModelStore.h"
#include "model/ModelLibrary.h"
#include "render/scene/RenderScene.h"
#include "world/region/Region.h"

namespace eld::graphics {

class LocationAppearanceBuilder;

std::shared_ptr<const render::RenderModel> buildPlacedLocationModel(
    LocationAppearanceBuilder& appearances, const world::Location& location,
    std::uint8_t modelType, int modelRotation);

eld::render::Transform locationRenderTransform(const eld::world::Region& region, const eld::world::Location& location);

struct CameraDependentLocation {
    std::uint8_t scenePlane = 0;
    std::size_t locationIndex = 0;

    eld::render::RenderObject inset;
    eld::render::RenderObject outset;
};


struct LocationBuildResult {
    std::vector<PlacedLocation> objects;

    // Classic shape-8 wall decorations select one of two
    // placements depending on camera orientation.
    std::vector<CameraDependentLocation>
        cameraDependent;

    std::size_t locations = 0;
    std::size_t modelVariants = 0;
    std::size_t missingDefinitions = 0;
    std::size_t missingModels = 0;
};


class LocationBuilder {
public:
    LocationBuildResult build(
        eld::world::TerrainOrigin origin,
        std::span<const eld::world::Location> placements,
        std::size_t scenePlane,

        const eld::assets::model::ModelStore& models,
        eld::graphics::ModelLibrary& modelLibrary
    ) const;
    LocationBuildResult build(
        const eld::world::Region& region,
        std::size_t scenePlane,

        const eld::assets::model::ModelStore& models,
        eld::graphics::ModelLibrary& modelLibrary
    ) const;
};

}
