#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "PlacedLocation.h"
#include "render/model/ModelManager.h"

namespace eld::graphics {

struct LocationIndexRange {
    std::size_t locationIndex;
    std::uint32_t firstIndex;
    std::uint32_t indexCount;
};

struct LocationBatch {
    eld::render::ModelResource model;
    // Ranges describe triangle indices in the batch's single mesh.
    std::vector<LocationIndexRange> placements;
};

struct LocationBatchBuildResult {
    std::vector<LocationBatch> batches;
    std::vector<PlacedLocation> passthroughObjects;
    std::size_t sourceObjects = 0;
    std::size_t batchedObjects = 0;
    std::size_t batchSections = 0;
};

class LocationBatchBuilder {
public:
    LocationBatchBuildResult build(
        std::span<const PlacedLocation> objects, const eld::render::ModelManager& models
    ) const;
};

}
