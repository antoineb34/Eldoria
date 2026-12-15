#include "map/MapIndexEncoder.h"

#include <bitset>
#include <limits>
#include <stdexcept>
#include <string>

#include "binary/ByteWriter.h"

namespace eld::map {

std::vector<std::uint8_t> MapIndexEncoder::encode(const MapIndexData& index) const {
    if (index.entries.empty()) {
        throw std::invalid_argument("Map index is empty");
    }

    std::bitset<std::numeric_limits<std::uint16_t>::max() + 1u> regions;
    eld::binary::ByteWriter writer;
    for (const auto& entry : index.entries) {
        if (regions.test(entry.regionId)) {
            throw std::invalid_argument("Map index contains duplicate region " + std::to_string(entry.regionId));
        }
        regions.set(entry.regionId);
        writer.writeU16(entry.regionId);
        writer.writeU16(entry.terrainFileId);
        writer.writeU16(entry.locationFileId);
        writer.writeU8(entry.shouldPreload ? 1 : 0);
    }
    return writer.takeData();
}

} // namespace eld::map
