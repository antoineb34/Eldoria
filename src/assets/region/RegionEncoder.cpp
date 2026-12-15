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

}
