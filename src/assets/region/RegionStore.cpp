#include "RegionStore.h"

#include <algorithm>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include <zlib.h>

#include "RegionDecoder.h"
#include "RegionEncoder.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "binary/Compression.h"
#include "map/MapIndexDecoder.h"
#include "map/MapIndexEncoder.h"

namespace eld::region {
namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::archive::Archive;
using eld::binary::ByteReader;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using eld::map::MapIndexData;
using eld::map::MapIndexEntry;

constexpr std::uint16_t MapArchiveId = 5;
constexpr std::size_t FileIdCount = std::size_t{std::numeric_limits<std::uint16_t>::max()} + 1;
constexpr std::size_t MaximumMapFileSize = 0xffffff;
constexpr std::size_t VersionSize = 2;
constexpr std::size_t ChecksumSize = 4;

struct MapMetadata {
    ByteWriter versions;
    ByteWriter checksums;
};

MapIndexData readIndex(const Archive& archive) {
    const auto& payload = archive.get("map_index").payload;
    return payload.empty() ? MapIndexData{} : eld::map::MapIndexDecoder{}.decode(payload);
}

MapMetadata readMetadata(const Archive& archive) {
    const auto& versions = archive.get("map_version").payload;
    const auto& checksums = archive.get("map_crc").payload;
    if (versions.size() % VersionSize || versions.size() > FileIdCount * VersionSize ||
        checksums.size() % ChecksumSize || checksums.size() > FileIdCount * ChecksumSize) {
        throw std::runtime_error("Native map version or CRC table has an invalid size");
    }
    return {ByteWriter(versions), ByteWriter(checksums)};
}

bool referencesFile(const MapIndexEntry& entry, std::uint16_t fileId) {
    return entry.terrainFileId == fileId || entry.locationFileId == fileId;
}

bool hasMetadata(std::span<const std::uint8_t> table, std::size_t offset, std::size_t size) {
    return offset + size <= table.size() &&
        std::ranges::any_of(table.subspan(offset, size), [](std::uint8_t byte) { return byte != 0; });
}

void requireUnreserved(const MapIndexData& index, const MapMetadata& metadata, std::uint16_t fileId) {
    if (hasMetadata(metadata.versions.data(), std::size_t{fileId} * VersionSize, VersionSize) ||
        hasMetadata(metadata.checksums.data(), std::size_t{fileId} * ChecksumSize, ChecksumSize) ||
        std::ranges::any_of(index.entries, [fileId](const auto& entry) { return referencesFile(entry, fileId); })) {
        throw std::runtime_error("Native map file ID is already reserved: " + std::to_string(fileId));
    }
}

Bytes encodeMapFile(std::span<const std::uint8_t> payload, std::uint16_t fileId, MapMetadata& metadata) {
    const auto versionOffset = std::size_t{fileId} * VersionSize;
    const auto checksumOffset = std::size_t{fileId} * ChecksumSize;
    const auto& versions = metadata.versions.data();
    const auto previousVersion = versionOffset + VersionSize <= versions.size()
        ? ByteReader(std::span(versions).subspan(versionOffset, VersionSize)).readU16() : 0;
    const auto version = static_cast<std::uint16_t>(previousVersion % std::numeric_limits<std::uint16_t>::max() + 1);

    auto bytes = eld::binary::compress(payload, CompressionType::Gzip);
    const auto checksum = static_cast<std::uint32_t>(crc32_z(0, bytes.data(), bytes.size()));
    bytes.push_back(static_cast<std::uint8_t>(version >> 8));
    bytes.push_back(static_cast<std::uint8_t>(version));
    if (bytes.size() > MaximumMapFileSize) {
        throw std::length_error("Native map payload exceeds the 24-bit cache file size for ID " +
                                std::to_string(fileId));
    }

    metadata.versions.resize(std::max(metadata.versions.size(), versionOffset + VersionSize));
    metadata.checksums.resize(std::max(metadata.checksums.size(), checksumOffset + ChecksumSize));
    metadata.versions.setU16(versionOffset, version);
    metadata.checksums.setU32(checksumOffset, checksum);
    return bytes;
}

Bytes encodeMapArchive(const Archive& original, MapMetadata metadata, std::optional<Bytes> mapIndex = std::nullopt) {
    eld::archive::ArchiveWriter writer(original);
    if (mapIndex) {
        writer.replace(original.get("map_index").id, std::move(*mapIndex));
    }
    writer.replace(original.get("map_version").id, metadata.versions.takeData());
    writer.replace(original.get("map_crc").id, metadata.checksums.takeData());
    return writer.serializePreservingMembers(original);
}

}

RegionStore::RegionStore(const eld::cache::Cache& cache)
    : maps_(cache.open(eld::cache::IndexId::Maps)),
      config_(cache.open(eld::cache::IndexId::Config)),
      index_(readIndex(eld::archive::ArchiveReader{}.read(config_, MapArchiveId))) {}

const RegionData& RegionStore::read(std::uint16_t id) const {
    if (const auto cached = regions_.find(id); cached != regions_.end()) {
        return cached->second;
    }
    const auto* entry = index_.find(id);
    if (!entry) {
        throw std::out_of_range("Map region does not exist: " + std::to_string(id));
    }

    const auto terrain = maps_.get(entry->terrainFileId).decodedBytes();
    const auto locations = maps_.get(entry->locationFileId).decodedBytes();
    return regions_.emplace(id, RegionDecoder{}.decode(id, terrain, locations)).first->second;
}

bool RegionStore::contains(std::uint16_t id) const {
    return index_.find(id) != nullptr;
}

std::vector<std::uint16_t> RegionStore::listIds() const {
    std::vector<std::uint16_t> ids;
    ids.reserve(count());
    for (const auto& entry : index_.entries) {
        ids.push_back(entry.regionId);
    }
    return ids;
}

std::size_t RegionStore::count() const {
    return index_.entries.size();
}

void RegionStore::create(const RegionData& region) {
    const auto archive = eld::archive::ArchiveReader{}.read(config_, MapArchiveId);
    const auto index = readIndex(archive);
    if (index.find(region.id)) {
        throw std::invalid_argument("Map region already exists: " + std::to_string(region.id));
    }

    const auto firstSlot = maps_.slotCount();
    if (firstSlot > FileIdCount - 2) {
        throw std::runtime_error("Creating a map region requires two available append file IDs");
    }
    const MapIndexEntry entry{
        .regionId = region.id,
        .terrainFileId = static_cast<std::uint16_t>(firstSlot),
        .locationFileId = static_cast<std::uint16_t>(firstSlot + 1)
    };
    auto metadata = readMetadata(archive);
    requireUnreserved(index, metadata, entry.terrainFileId);
    requireUnreserved(index, metadata, entry.locationFileId);

    const auto payloads = RegionEncoder{}.encode(region);
    auto terrain = encodeMapFile(payloads.terrain, entry.terrainFileId, metadata);
    auto locations = encodeMapFile(payloads.locations, entry.locationFileId, metadata);
    ByteWriter indexBytes(archive.get("map_index").payload);
    indexBytes.writeBytes(eld::map::MapIndexEncoder{}.encode({{entry}}));
    auto newIndex = eld::map::MapIndexDecoder{}.decode(indexBytes.data());
    auto configFile = encodeMapArchive(archive, std::move(metadata), indexBytes.takeData());

    const auto terrainId = maps_.create({std::move(terrain), CompressionType::None},
                                        eld::cache::FileIdAllocationPolicy::Append);
    const auto locationId = maps_.create({std::move(locations), CompressionType::None},
                                          eld::cache::FileIdAllocationPolicy::Append);
    if (terrainId != entry.terrainFileId || locationId != entry.locationFileId) {
        throw std::runtime_error("Native map append IDs changed during region creation");
    }
    config_.update(MapArchiveId, {std::move(configFile), CompressionType::None});
    index_ = std::move(newIndex);
}

void RegionStore::update(const RegionData& region) {
    const auto archive = eld::archive::ArchiveReader{}.read(config_, MapArchiveId);
    auto index = readIndex(archive);
    const auto* entry = index.find(region.id);
    if (!entry) {
        throw std::out_of_range("Map region does not exist: " + std::to_string(region.id));
    }
    const auto terrainId = entry->terrainFileId;
    const auto locationId = entry->locationFileId;
    if (terrainId == locationId || std::ranges::any_of(index.entries, [&](const auto& other) {
            return other.regionId != region.id &&
                (referencesFile(other, terrainId) || referencesFile(other, locationId));
        })) {
        throw std::runtime_error("Cannot update a region with shared map files: " + std::to_string(region.id));
    }

    const auto original = maps_.get(terrainId).decodedBytes();
    // Validate both existing sector chains before replacing either one.
    maps_.get(locationId);
    const auto payloads = RegionEncoder{}.encode(original, region);
    auto metadata = readMetadata(archive);
    auto terrain = encodeMapFile(payloads.terrain, terrainId, metadata);
    auto locations = encodeMapFile(payloads.locations, locationId, metadata);
    auto configFile = encodeMapArchive(archive, std::move(metadata));
    const auto cached = regions_.find(region.id);
    std::optional<RegionData> updated;
    if (cached != regions_.end()) {
        updated.emplace(region);
    }

    maps_.update(terrainId, {std::move(terrain), CompressionType::None});
    maps_.update(locationId, {std::move(locations), CompressionType::None});
    config_.update(MapArchiveId, {std::move(configFile), CompressionType::None});
    index_ = std::move(index);
    if (updated) {
        cached->second = std::move(*updated);
    }
}

}
