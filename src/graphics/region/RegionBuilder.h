#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "region/location/LocationBatchBuilder.h"
#include "world/Position.h"

namespace eld::floor { class FloorStore; }
namespace eld::assets::model { class ModelStore; }
namespace eld::world { class Region; }

namespace eld::graphics {

class ModelLibrary;
class TextureLibrary;

struct RegionBuildOptions {
    std::size_t plane = 0;
    bool terrain = true;
    bool scenery = true;
    LocationBatchOptions sceneryBatch;
    // The caller presents these placements as dynamic objects.
    std::span<const std::size_t> excludedPlacements;
};

struct RegionTerrainBuild {
    eld::render::RenderObject object;
    std::vector<int> sourcePlanes;
};

struct RegionSceneryPlacement {
    std::optional<std::size_t> direct;
    std::vector<LocationIndexRange> ranges;
};

struct RegionDecoration {
    std::size_t locationIndex;
    eld::world::QuarterTurn rotation;
    eld::math::Vec3 anchor;
    eld::render::RenderObject inset;
    eld::render::RenderObject outset;
};

struct RegionSceneryBuild {
    std::vector<eld::render::RenderObject> objects;
    // One entry per object in the same order as the RenderObjects.
    std::vector<RegionSceneryPlacement> placements;
    std::vector<RegionDecoration> decorations;
};

struct RegionBuildStats {
    std::size_t terrainTriangles = 0;
    std::size_t terrainDrawSections = 0;
    std::size_t placements = 0;
    std::size_t locationInstances = 0;
    std::size_t locationParts = 0;
    std::size_t locationVariants = 0;
    std::size_t locationTriangles = 0;
    std::size_t locationDrawSections = 0;
};

struct RegionBuildResult {
    std::optional<RegionTerrainBuild> terrain;
    RegionSceneryBuild scenery;
    RegionBuildStats stats;
};

class RegionBuilder {
public:
    RegionBuilder(const eld::floor::FloorStore& floors, const eld::assets::model::ModelStore& models,
                  TextureLibrary& textures, ModelLibrary& modelLibrary);

    RegionBuildResult build(const eld::world::Region& region, eld::world::TerrainOrigin sceneOrigin,
                            const RegionBuildOptions& options = {}) const;

private:
    const eld::floor::FloorStore& floors_;
    const eld::assets::model::ModelStore& models_;
    TextureLibrary& textures_;
    ModelLibrary& modelLibrary_;
};

}
