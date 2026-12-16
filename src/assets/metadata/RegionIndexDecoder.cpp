#include "metadata/RegionIndexDecoder.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>

#include "binary/ByteReader.h"

namespace eld::assets::metadata {

RegionIndex RegionIndexDecoder::decode(
    std::span<const std::uint8_t> payload
) const {
    constexpr std::size_t RecordSize = 7;

    if (payload.size() % RecordSize != 0) {
        throw std::runtime_error("Region index has an invalid size");
    }

    eld::binary::ByteReader reader(payload);

    RegionIndex index;
    index.entries.reserve(payload.size() / RecordSize);

    while (!reader.atEnd()) {
        RegionIndexEntry entry;

        entry.regionId = reader.readU16();
        entry.terrainFileId = reader.readU16();
        entry.locationFileId = reader.readU16();
        entry.shouldPreload = reader.readU8() != 0;

        index.entries.push_back(entry);
    }

    std::sort(
        index.entries.begin(),
        index.entries.end(),
        [](const RegionIndexEntry& a, const RegionIndexEntry& b) {
            return a.regionId < b.regionId;
        }
    );

    const auto duplicate = std::adjacent_find(
        index.entries.begin(),
        index.entries.end(),
        [](const RegionIndexEntry& a, const RegionIndexEntry& b) {
            return a.regionId == b.regionId;
        }
    );

    if (duplicate != index.entries.end()) {
        throw std::runtime_error(
            "Region index contains duplicate regions"
        );
    }

    return index;
}

const RegionIndexEntry* RegionIndex::find(std::uint16_t id) const {
    const auto entry = std::lower_bound(entries.begin(), entries.end(), id,
        [](const RegionIndexEntry& candidate, std::uint16_t regionId) {
            return candidate.regionId < regionId;
        });
    return entry != entries.end() && entry->regionId == id ? &*entry : nullptr;
}

}
