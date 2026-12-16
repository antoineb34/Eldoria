#include "metadata/RegionIndexEncoder.h"

#include <bitset>
#include <limits>
#include <stdexcept>
#include <string>

#include "binary/ByteWriter.h"

namespace eld::assets::metadata {

std::vector<std::uint8_t> RegionIndexEncoder::encode(const RegionIndex& index) const {
    std::bitset<std::numeric_limits<std::uint16_t>::max() + 1u> regions;
    eld::binary::ByteWriter writer;
    for (const auto& entry : index.entries) {
        if (regions.test(entry.regionId)) {
            throw std::invalid_argument("Region index contains duplicate region " + std::to_string(entry.regionId));
        }
        regions.set(entry.regionId);
        writer.writeU16(entry.regionId);
        writer.writeU16(entry.terrainFileId);
        writer.writeU16(entry.locationFileId);
        writer.writeU8(entry.shouldPreload ? 1 : 0);
    }
    return writer.takeData();
}

} // namespace eld::assets::metadata
