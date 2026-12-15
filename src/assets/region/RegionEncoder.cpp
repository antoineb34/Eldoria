#include "RegionEncoder.h"

#include "map/LocationSpawnEncoder.h"
#include "map/TerrainEncoder.h"

namespace eld::region {

RegionEncoder::Payloads RegionEncoder::encode(const RegionData& region) const {
    return {
        eld::map::TerrainEncoder{}.encode(region),
        eld::map::LocationSpawnEncoder{}.encode(region.locations),
    };
}

RegionEncoder::Payloads RegionEncoder::encode(
    std::span<const std::uint8_t> originalTerrain,
    const RegionData& region
) const {
    return {
        eld::map::TerrainEncoder{}.encode(originalTerrain, region),
        eld::map::LocationSpawnEncoder{}.encode(region.locations),
    };
}

}
