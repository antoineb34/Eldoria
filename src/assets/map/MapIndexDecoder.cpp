#include "map/MapIndexDecoder.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>

#include "archive/ArchiveReader.h"
#include "binary/ByteReader.h"
#include "cache/Cache.h"

namespace eld::map {

MapIndexData MapIndexDecoder::decode(
    std::span<const std::uint8_t> payload
) const {
    constexpr std::size_t RecordSize = 7;

    if (payload.empty()) {
        throw std::runtime_error("Map index is empty");
    }

    if (payload.size() % RecordSize != 0) {
        throw std::runtime_error("Map index has an invalid size");
    }

    eld::binary::ByteReader reader(payload);

    MapIndexData index;
    index.entries.reserve(payload.size() / RecordSize);

    while (!reader.atEnd()) {
        MapIndexEntry entry;

        entry.regionId = reader.readU16();
        entry.terrainFileId = reader.readU16();
        entry.locationFileId = reader.readU16();
        entry.shouldPreload = reader.readU8() != 0;

        index.entries.push_back(entry);
    }

    std::sort(
        index.entries.begin(),
        index.entries.end(),
        [](const MapIndexEntry& a, const MapIndexEntry& b) {
            return a.regionId < b.regionId;
        }
    );

    const auto duplicate = std::adjacent_find(
        index.entries.begin(),
        index.entries.end(),
        [](const MapIndexEntry& a, const MapIndexEntry& b) {
            return a.regionId == b.regionId;
        }
    );

    if (duplicate != index.entries.end()) {
        throw std::runtime_error(
            "Map index contains duplicate regions"
        );
    }

    return index;
}

const MapIndexEntry* MapIndexData::find(std::uint16_t id) const {
    const auto entry = std::lower_bound(entries.begin(), entries.end(), id,
        [](const MapIndexEntry& candidate, std::uint16_t regionId) {
            return candidate.regionId < regionId;
        });
    return entry != entries.end() && entry->regionId == id ? &*entry : nullptr;
}

MapIndexData readMapIndex(const eld::cache::Cache& cache) {
    const auto archive = eld::archive::ArchiveReader{}.read(cache.open(eld::cache::IndexId::Config), 5);
    const auto& file = archive.get("map_index");
    try {
        return MapIndexDecoder{}.decode(file.payload);
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode map index: " + std::string(error.what()));
    }
}

}
