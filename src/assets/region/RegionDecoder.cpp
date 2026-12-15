#include "RegionDecoder.h"

#include <exception>
#include <stdexcept>
#include <string>

#include "map/LocationSpawnDecoder.h"
#include "map/TerrainDecoder.h"

namespace eld::region {

RegionData RegionDecoder::decode(std::uint16_t id,
                                 std::span<const std::uint8_t> terrain,
                                 std::span<const std::uint8_t> locations) const {
    auto region = [&] {
        try {
            return eld::map::TerrainDecoder{}.decode(terrain, id);
        } catch (const std::exception& error) {
            throw std::runtime_error("Failed to decode map terrain for region " +
                                     std::to_string(id) + ": " + error.what());
        }
    }();

    try {
        region.locations = eld::map::LocationSpawnDecoder{}.decode(locations);
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode map locations for region " +
                                 std::to_string(id) + ": " + error.what());
    }
    return region;
}

}
