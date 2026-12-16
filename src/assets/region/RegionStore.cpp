#include "RegionStore.h"

#include <algorithm>
#include <limits>
#include <set>
#include <system_error>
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
#include "metadata/RegionIndexDecoder.h"
#include "metadata/RegionIndexEncoder.h"

namespace eld::assets::region {
namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::archive::Archive;
using eld::binary::ByteReader;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using eld::assets::metadata::RegionIndex;
using eld::assets::metadata::RegionIndexEntry;

constexpr std::uint16_t MetadataArchiveId = 5;
constexpr std::size_t FileIdCount = std::size_t{std::numeric_limits<std::uint16_t>::max()} + 1;
constexpr std::size_t MaximumFileSize = 0xffffff;
constexpr std::size_t VersionSize = 2;
constexpr std::size_t ChecksumSize = 4;

struct RegionMetadata {
    ByteWriter versions;
    ByteWriter checksums;
};

const archive::ArchiveFile& member(const Archive& archive, std::string_view name) {
    const auto& result = archive.get(name);
    if (std::ranges::count(archive.list(), result.nameHash, &archive::ArchiveFile::nameHash) != 1) {
        throw std::runtime_error("Duplicate native region metadata member " + std::string(name));
    }
    return result;
}

RegionIndex readIndex(const Archive& archive) {
    return metadata::RegionIndexDecoder{}.decode(member(archive, "map_index").payload);
}

RegionMetadata readMetadata(const Archive& archive) {
    const auto& versions = member(archive, "map_version").payload;
    const auto& checksums = member(archive, "map_crc").payload;
    if (versions.size() % VersionSize || versions.size() > FileIdCount * VersionSize ||
        checksums.size() % ChecksumSize || checksums.size() > FileIdCount * ChecksumSize) {
        throw std::runtime_error("Native region version or CRC table has an invalid size");
    }
    return {ByteWriter(versions), ByteWriter(checksums)};
}

bool referencesFile(const RegionIndexEntry& entry, std::uint16_t fileId) {
    return entry.terrainFileId == fileId || entry.locationFileId == fileId;
}

bool hasMetadata(std::span<const std::uint8_t> table, std::size_t offset, std::size_t size) {
    return offset + size <= table.size() &&
        std::ranges::any_of(table.subspan(offset, size), [](std::uint8_t byte) { return byte != 0; });
}

void requireUnreserved(const RegionIndex& index, const RegionMetadata& metadata, std::uint16_t fileId) {
    if (hasMetadata(metadata.versions.data(), std::size_t{fileId} * VersionSize, VersionSize) ||
        hasMetadata(metadata.checksums.data(), std::size_t{fileId} * ChecksumSize, ChecksumSize) ||
        std::ranges::any_of(index.entries, [fileId](const auto& entry) { return referencesFile(entry, fileId); })) {
        throw std::runtime_error("Native region file ID is already reserved: " + std::to_string(fileId));
    }
}

Bytes encodeFile(std::span<const std::uint8_t> payload, std::uint16_t fileId, RegionMetadata& metadata) {
    const auto versionOffset = std::size_t{fileId} * VersionSize;
    const auto checksumOffset = std::size_t{fileId} * ChecksumSize;
    const auto previousVersion = versionOffset + VersionSize <= metadata.versions.size()
        ? ByteReader(std::span(metadata.versions.data()).subspan(versionOffset, VersionSize)).readU16() : 0;
    const auto version = static_cast<std::uint16_t>(previousVersion % std::numeric_limits<std::uint16_t>::max() + 1);

    auto bytes = eld::binary::compress(payload, CompressionType::Gzip);
    const auto checksum = static_cast<std::uint32_t>(crc32_z(0, bytes.data(), bytes.size()));
    bytes.push_back(static_cast<std::uint8_t>(version >> 8));
    bytes.push_back(static_cast<std::uint8_t>(version));
    if (bytes.size() > MaximumFileSize) {
        throw std::length_error("Native region payload exceeds the 24-bit cache file size for ID " +
                                std::to_string(fileId));
    }

    metadata.versions.resize(std::max(metadata.versions.size(), versionOffset + VersionSize));
    metadata.checksums.resize(std::max(metadata.checksums.size(), checksumOffset + ChecksumSize));
    metadata.versions.setU16(versionOffset, version);
    metadata.checksums.setU32(checksumOffset, checksum);
    return bytes;
}

Bytes encodeArchive(const Archive& original, RegionMetadata metadata, std::optional<Bytes> index = std::nullopt) {
    eld::archive::ArchiveWriter writer(original);
    if (index) {
        writer.replace(original.get("map_index").id, std::move(*index));
    }
    writer.replace(original.get("map_version").id, metadata.versions.takeData());
    writer.replace(original.get("map_crc").id, metadata.checksums.takeData());
    return writer.serializePreservingMembers(original, archive::ArchiveReplacementCompression::Preserve);
}


bool sameEntry(cache::IndexEntry a, cache::IndexEntry b) {
    return a.size == b.size && a.firstSector == b.firstSector;
}

void requireExclusive(const RegionIndex& index, const RegionIndexEntry& association) {
    if (association.terrainFileId == association.locationFileId ||
        std::ranges::any_of(index.entries, [&](const auto& other) {
            return other.regionId != association.regionId &&
                (referencesFile(other, association.terrainFileId) || referencesFile(other, association.locationFileId));
        })) {
        throw std::runtime_error("Cannot modify a region with aliased native files: " + std::to_string(association.regionId));
    }
}

void verifyFile(const cache::File& file, const RegionMetadata& metadata) {
    const auto bytes = file.storedBytes();
    const auto versionOffset = std::size_t{file.id()} * VersionSize;
    const auto checksumOffset = std::size_t{file.id()} * ChecksumSize;
    if (bytes.size() < VersionSize || metadata.versions.size() < versionOffset + VersionSize ||
        metadata.checksums.size() < checksumOffset + ChecksumSize) {
        throw std::runtime_error("Missing version or CRC for published region file " + std::to_string(file.id()));
    }
    const auto version = ByteReader(std::span(metadata.versions.data()).subspan(versionOffset)).readU16();
    const auto checksum = ByteReader(std::span(metadata.checksums.data()).subspan(checksumOffset)).readU32();
    if (version == 0 || ByteReader(std::span(bytes).last(VersionSize)).readU16() != version ||
        crc32_z(0, bytes.data(), bytes.size() - VersionSize) != checksum || file.compression() != CompressionType::Gzip) {
        throw std::runtime_error("Version or CRC mismatch for published region file " + std::to_string(file.id()));
    }
}

}

RegionStore::RegionStore(const cache::Cache& cache)
    : cache_(cache), maps_(cache.open(cache::IndexId::Maps)), config_(cache.open(cache::IndexId::Config)),
      index_(readIndex(archive::ArchiveReader{}.read(config_, MetadataArchiveId))) {}

std::shared_ptr<const Region> RegionStore::load(const RegionIndexEntry& association) const {
    const auto id = association.regionId;
    if (const auto cached = regions_.find(id); cached != regions_.end()) {
        return cached->second.region;
    }
    try {
        const auto terrain = maps_.get(association.terrainFileId);
        const auto locations = maps_.get(association.locationFileId);
        auto region = std::make_shared<const Region>(
            RegionDecoder{}.decode(id, terrain.decodedBytes(), locations.decodedBytes()));
        regions_.emplace(id, Snapshot{region, terrain.entry(), locations.entry()});
        return region;
    } catch (const std::exception& error) {
        throw std::runtime_error("Invalid native assets for region " + std::to_string(id) +
            " (terrain " + std::to_string(association.terrainFileId) + ", locations " +
            std::to_string(association.locationFileId) + "): " + error.what());
    }
}

std::shared_ptr<const Region> RegionStore::read(RegionId id) const {
    if (auto region = find(id)) {
        return region;
    }
    throw std::out_of_range("Region does not exist: " + std::to_string(id));
}

std::shared_ptr<const Region> RegionStore::find(RegionId id) const {
    const std::lock_guard lock(mutex_);
    const auto* association = index_.find(id);
    return association ? load(*association) : nullptr;
}

bool RegionStore::contains(RegionId id) const {
    const std::lock_guard lock(mutex_);
    return index_.find(id) != nullptr;
}

std::vector<RegionId> RegionStore::listIds() const {
    const std::lock_guard lock(mutex_);
    std::vector<RegionId> ids;
    ids.reserve(index_.entries.size());
    for (const auto& entry : index_.entries) {
        ids.push_back(entry.regionId);
    }
    return ids;
}

std::size_t RegionStore::count() const {
    const std::lock_guard lock(mutex_);
    return index_.entries.size();
}

RegionIndex RegionStore::index() const {
    const std::lock_guard lock(mutex_);
    return index_;
}

void RegionStore::refreshIndex(RegionIndex index) {
    std::erase_if(regions_, [&](const auto& record) {
        const auto* old = index_.find(record.first);
        const auto* current = index.find(record.first);
        if (!old || !current || *old != *current) {
            return true;
        }
        const auto terrain = maps_.find(current->terrainFileId);
        const auto locations = maps_.find(current->locationFileId);
        return !terrain || !locations || !sameEntry(record.second.terrain, terrain->indexEntry) ||
            !sameEntry(record.second.locations, locations->indexEntry);
    });
    index_ = std::move(index);
}

void RegionStore::refresh() {
    const std::lock_guard lock(mutex_);
    refreshIndex(readIndex(archive::ArchiveReader{}.read(config_, MetadataArchiveId)));
}

void RegionStore::create(RegionId id, const Region& region) {
    if (id != region.id) {
        throw std::invalid_argument("Native region identity does not match the requested identity");
    }
    const RegionEdit edit{region, nullptr};
    publish(std::span(&edit, 1));
}

void RegionStore::update(RegionId id, const Region& region, std::shared_ptr<const Region> expected) {
    if (id != region.id || !expected || expected->id != id) {
        throw std::invalid_argument("Native region update requires a matching baseline");
    }
    if (!contains(id)) throw std::out_of_range("Region does not exist: " + std::to_string(id));
    const RegionEdit edit{region, std::move(expected)};
    publish(std::span(&edit, 1));
}

void RegionStore::publish(std::span<const RegionEdit> edits,
                          std::span<const std::shared_ptr<const Region>> dependencies,
                          std::span<const RegionId> absentDependencies,
                          const std::function<void(const cache::Cache&)>& preflight) {
    if (edits.empty()) {
        return;
    }
    const std::lock_guard lock(mutex_);
    std::set<RegionId> affected;
    for (const auto& edit : edits) {
        if (!affected.insert(edit.region.id).second || (edit.expected && edit.expected->id != edit.region.id)) {
            throw std::invalid_argument("Duplicate or mismatched native region edit");
        }
    }
    struct VerifiedRegion {
        RegionIndexEntry association;
        const Region* authored;
        bool terrainWritten;
        bool locationsWritten;
    };
    std::vector<VerifiedRegion> verified;
    RegionIndex verifiedIndex;
    const archive::ArchiveReader reader;
    try {
        cache_.editStaged([&](const cache::Cache& stage) {
            if (preflight) preflight(stage);
            auto maps = stage.open(cache::IndexId::Maps);
            auto config = stage.open(cache::IndexId::Config);
            const auto archiveFile = config.get(MetadataArchiveId);
            const auto archive = reader.read(archiveFile);
            const auto index = readIndex(archive);
            auto regionMetadata = readMetadata(archive);
            ByteWriter indexBytes(member(archive, "map_index").payload);
            std::size_t nextFile = maps.slotCount();
            std::vector<RegionIndexEntry> created;
            const auto ensureBaseline = [&](const Region& expected, const RegionIndexEntry& current,
                                            const cache::File& terrain, const cache::File& locations,
                                            const Region& decoded) {
                const auto old = regions_.find(expected.id);
                if (old != regions_.end() && old->second.region.get() == &expected &&
                    (*index_.find(expected.id) != current || !sameEntry(old->second.terrain, terrain.entry()) ||
                     !sameEntry(old->second.locations, locations.entry()))) {
                    throw cache::WriteConflict();
                }
                if (decoded != expected) {
                    throw cache::WriteConflict();
                }
            };

            for (const auto id : absentDependencies) {
                if (index.find(id)) throw cache::WriteConflict();
            }
            for (const auto& dependency : dependencies) {
                if (!dependency) {
                    throw std::invalid_argument("Region publication dependency requires a baseline");
                }
                const auto* current = index.find(dependency->id);
                if (!current) {
                    throw cache::WriteConflict();
                }
                const auto terrain = maps.get(current->terrainFileId);
                const auto locations = maps.get(current->locationFileId);
                ensureBaseline(*dependency, *current, terrain, locations,
                    RegionDecoder{}.decode(dependency->id, terrain.decodedBytes(), locations.decodedBytes()));
            }

            for (const auto& edit : edits) {
                const auto id = edit.region.id;
                const auto* current = index.find(id);
                RegionIndexEntry association;
                bool terrainWritten = true;
                bool locationsWritten = true;
                if (edit.expected) {
                    if (!current) {
                        throw cache::WriteConflict();
                    }
                    association = *current;
                    requireExclusive(index, association);
                    const auto previousTerrain = maps.get(association.terrainFileId);
                    const auto previousLocations = maps.get(association.locationFileId);
                    const auto originalTerrain = previousTerrain.decodedBytes();
                    const auto originalLocations = previousLocations.decodedBytes();
                    const auto original = RegionDecoder{}.decode(id, originalTerrain, originalLocations);
                    ensureBaseline(*edit.expected, association, previousTerrain, previousLocations, original);
                    const auto payloads = RegionEncoder{}.encode(originalTerrain, edit.region);
                    terrainWritten = original.tiles != edit.region.tiles;
                    locationsWritten = original.locations != edit.region.locations;
                    if (terrainWritten) {
                        maps.replace(previousTerrain, {encodeFile(payloads.terrain, association.terrainFileId, regionMetadata),
                                                       CompressionType::None});
                    }
                    if (locationsWritten) {
                        maps.replace(previousLocations, {encodeFile(payloads.locations, association.locationFileId, regionMetadata),
                                                         CompressionType::None});
                    }
                } else {
                    if (current) {
                        throw std::invalid_argument("Region already exists: " + std::to_string(id));
                    }
                    if (nextFile > FileIdCount - 2) {
                        throw std::runtime_error("Creating a region requires two available append file IDs");
                    }
                    association = {id, static_cast<std::uint16_t>(nextFile), static_cast<std::uint16_t>(nextFile + 1)};
                    nextFile += 2;
                    requireUnreserved(index, regionMetadata, association.terrainFileId);
                    requireUnreserved(index, regionMetadata, association.locationFileId);
                    const auto payloads = RegionEncoder{}.encode(edit.region);
                    const auto append = [&](std::uint16_t fileId, const Bytes& bytes) {
                        if (maps.create({encodeFile(bytes, fileId, regionMetadata), CompressionType::None},
                                        cache::FileIdAllocationPolicy::Append) != fileId) {
                            throw cache::WriteConflict();
                        }
                    };
                    append(association.terrainFileId, payloads.terrain);
                    append(association.locationFileId, payloads.locations);
                    created.push_back(association);
                }
                verified.push_back({association, &edit.region, terrainWritten, locationsWritten});
            }

            if (std::ranges::any_of(verified, [](const auto& result) {
                return result.terrainWritten || result.locationsWritten;
            })) {
                std::optional<Bytes> indexPayload;
                if (!created.empty()) {
                    indexBytes.writeBytes(metadata::RegionIndexEncoder{}.encode({std::move(created)}));
                    indexPayload = indexBytes.takeData();
                }
                config.replace(archiveFile, {encodeArchive(archive, std::move(regionMetadata), std::move(indexPayload)),
                                             reader.wrapperCompression(archiveFile)});
            }
        }, [&](const cache::Cache& cold) {
            const auto maps = cold.open(cache::IndexId::Maps);
            const auto archive = reader.read(cold.open(cache::IndexId::Config), MetadataArchiveId);
            verifiedIndex = readIndex(archive);
            const auto metadata = readMetadata(archive);
            for (const auto& candidate : verified) {
                const auto& association = candidate.association;
                const auto* current = verifiedIndex.find(association.regionId);
                if (!current || *current != association) {
                    throw std::runtime_error("Published region index differs from the prepared associations");
                }
                const auto terrain = maps.get(current->terrainFileId);
                const auto locations = maps.get(current->locationFileId);
                if (candidate.terrainWritten) verifyFile(terrain, metadata);
                if (candidate.locationsWritten) verifyFile(locations, metadata);
                if (RegionDecoder{}.decode(current->regionId, terrain.decodedBytes(), locations.decodedBytes()) !=
                    *candidate.authored) {
                    throw std::runtime_error("Published region differs from the authored snapshot");
                }
            }
        });
        refreshIndex(std::move(verifiedIndex));
    } catch (const std::system_error&) {
        regions_.clear();
        throw;
    }
}

}
