#include "PlacementRevisions.h"

#include <array>
#include <algorithm>
#include <cerrno>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>

#include <fcntl.h>
#include <openssl/evp.h>
#include <sys/file.h>
#include <unistd.h>
#include <zlib.h>

#include "archive/Archive.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "binary/Compression.h"
#include "cache/Cache.h"
#include "map/LocationSpawnEncoder.h"
#include "map/MapIndexDecoder.h"
#include "map/MapIndexEncoder.h"
#include "map/TerrainEncoder.h"
#include "model/ModelLoader.h"
#include "texture/TextureLoader.h"

namespace eld::runtime::map {
namespace {
namespace fs = std::filesystem;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;

constexpr std::array CacheFiles{
    "main_file_cache.dat", "main_file_cache.idx0", "main_file_cache.idx1",
    "main_file_cache.idx2", "main_file_cache.idx3", "main_file_cache.idx4"
};

class FileDescriptor {
public:
    FileDescriptor(const fs::path& path, int flags) : fd_(::open(path.c_str(), flags, 0600))
    {
        if (fd_ < 0) {
            throw std::system_error(errno, std::generic_category(), path.string());
        }
    }
    ~FileDescriptor() { ::close(fd_); }
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;
    int get() const { return fd_; }
private:
    int fd_;
};

void sync(const fs::path& path, bool directory = false)
{
    const FileDescriptor file(path, O_RDONLY | (directory ? O_DIRECTORY : 0));
    if (::fsync(file.get()) != 0) {
        throw std::system_error(errno, std::generic_category(), path.string());
    }
}

std::string fingerprint(const fs::path& root)
{
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> digest(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!digest || EVP_DigestInit_ex(digest.get(), EVP_sha256(), nullptr) != 1) {
        throw std::runtime_error("Cannot initialize cache fingerprint");
    }

    std::array<char, 65536> buffer;
    for (const auto* name : CacheFiles) {
        const auto file = root / name;
        std::ifstream input(file, std::ios::binary);
        if (!input) {
            throw std::runtime_error("Cannot open " + file.string());
        }
        const auto header = std::string(name) + ":" + std::to_string(fs::file_size(file)) + "\n";
        if (EVP_DigestUpdate(digest.get(), header.data(), header.size()) != 1) {
            throw std::runtime_error("Cannot update cache fingerprint");
        }
        while (input.read(buffer.data(), buffer.size()) || input.gcount() != 0) {
            if (EVP_DigestUpdate(digest.get(), buffer.data(), input.gcount()) != 1) {
                throw std::runtime_error("Cannot update cache fingerprint");
            }
        }
        if (!input.eof() || input.bad()) {
            throw std::runtime_error("Cannot read " + file.string());
        }
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> bytes;
    unsigned size = 0;
    if (EVP_DigestFinal_ex(digest.get(), bytes.data(), &size) != 1) {
        throw std::runtime_error("Cannot finish cache fingerprint");
    }
    std::ostringstream result;
    result << std::hex << std::setfill('0');
    for (unsigned i = 0; i < size; ++i) {
        result << std::setw(2) << static_cast<unsigned>(bytes[i]);
    }
    return result.str();
}

bool revisionName(const std::string& name)
{
    return name.size() == 15 && name.starts_with("revision-") &&
        name.find_first_not_of("0123456789", 9) == std::string::npos;
}

std::string readLatest(const fs::path& root)
{
    if (!fs::exists(root / "LATEST")) {
        return {};
    }
    std::ifstream input(root / "LATEST");
    std::string revision;
    if (!(input >> revision) || !revisionName(revision)) {
        throw std::runtime_error("Invalid editor LATEST pointer");
    }
    return revision;
}

void copyCache(const fs::path& from, const fs::path& to)
{
    fs::create_directory(to);
    for (const auto* name : CacheFiles) {
        fs::copy_file(from / name, to / name);
        fs::permissions(to / name, fs::perms::owner_write, fs::perm_options::add);
    }
}

struct VersionedMapPayload {
    std::vector<std::uint8_t> bytes;
    std::uint32_t checksum;
};

VersionedMapPayload versionMapPayload(std::span<const std::uint8_t> bytes, std::uint16_t version)
{
    auto compressed = eld::binary::compress(bytes, CompressionType::Gzip);
    const auto checksum = static_cast<std::uint32_t>(crc32_z(0, compressed.data(), compressed.size()));
    compressed.push_back(static_cast<std::uint8_t>(version >> 8));
    compressed.push_back(static_cast<std::uint8_t>(version));
    return {std::move(compressed), checksum};
}

void writeMapMetadata(ByteWriter& versions, ByteWriter& checksums, std::uint16_t file,
                      std::uint16_t version, std::uint32_t checksum)
{
    const auto versionOffset = std::size_t{file} * 2;
    const auto crcOffset = std::size_t{file} * 4;
    versions.resize(std::max(versions.size(), versionOffset + 2));
    checksums.resize(std::max(checksums.size(), crcOffset + 4));
    versions.setU16(versionOffset, version);
    checksums.setU32(crcOffset, checksum);
}

void updateMetadata(eld::cache::Store& maps, const eld::archive::Archive& archive,
                    ByteWriter& versions, ByteWriter& checksums, std::uint16_t file,
                    const std::vector<std::uint8_t>& bytes)
{
    const auto versionOffset = std::size_t{file} * 2;
    const auto& oldVersions = archive.get("map_version").payload;
    unsigned previousVersion = 0;
    if (versionOffset + 2 <= oldVersions.size()) {
        previousVersion = (unsigned{oldVersions[versionOffset]} << 8) | oldVersions[versionOffset + 1];
    }
    const auto version = static_cast<std::uint16_t>(previousVersion % 65535 + 1);
    auto payload = versionMapPayload(bytes, version);
    maps.update(file, {std::move(payload.bytes), CompressionType::None});
    writeMapMetadata(versions, checksums, file, version, payload.checksum);
}

bool hasMapMetadata(std::span<const std::uint8_t> table, std::uint16_t file, std::size_t width)
{
    const auto offset = std::size_t{file} * width;
    return offset + width <= table.size() &&
           std::ranges::any_of(table.subspan(offset, width), [](auto byte) { return byte != 0; });
}

constexpr std::uint16_t InitialMapVersion = 1;

std::uint16_t appendMapFile(eld::cache::Store& maps, std::span<const std::uint8_t> bytes,
                            const std::set<std::uint16_t>& indexedFiles,
                            ByteWriter& versions, ByteWriter& checksums)
{
    auto payload = versionMapPayload(bytes, InitialMapVersion);
    const auto file = maps.create({std::move(payload.bytes), CompressionType::None},
                                  eld::cache::FileIdAllocationPolicy::Append);
    if (indexedFiles.contains(file) || hasMapMetadata(versions.data(), file, 2) ||
        hasMapMetadata(checksums.data(), file, 4)) {
        throw std::runtime_error("New map file ID is already reserved: " + std::to_string(file));
    }
    writeMapMetadata(versions, checksums, file, InitialMapVersion, payload.checksum);
    return file;
}

void verifyNewMapFile(const eld::cache::Store& maps, std::uint16_t file,
                      std::span<const std::uint8_t> versions, std::span<const std::uint8_t> checksums)
{
    using eld::binary::ByteReader;
    const auto stored = maps.get(file);
    const auto bytes = stored.getBytes(eld::cache::CompressionState::Compressed);
    const auto versionOffset = std::size_t{file} * 2;
    const auto crcOffset = std::size_t{file} * 4;
    if (stored.getCompressionType() != CompressionType::Gzip || bytes.size() < 2 ||
        versionOffset + 2 > versions.size() || crcOffset + 4 > checksums.size() ||
        ByteReader(versions.subspan(versionOffset, 2)).readU16() != InitialMapVersion ||
        ByteReader(std::span(bytes).last(2)).readU16() != InitialMapVersion ||
        ByteReader(checksums.subspan(crcOffset, 4)).readU32() != crc32_z(0, bytes.data(), bytes.size() - 2)) {
        throw std::runtime_error("New map file version or CRC differs after readback: " + std::to_string(file));
    }
}

void registerNativeRegions(const fs::path& destination, std::span<const RegionRegistration> regions,
                           const eld::world::TilePosition& spawn)
{
    using namespace eld::map;
    using eld::cache::IndexId;
    const eld::cache::Cache cache(destination);
    auto maps = cache.open(IndexId::Maps);
    auto config = cache.open(IndexId::Config);
    const auto archive = eld::archive::load(config, 5);
    const auto& sourceIndex = archive.get("map_index");
    const auto& sourceVersions = archive.get("map_version");
    const auto& sourceChecksums = archive.get("map_crc");
    constexpr std::size_t FileIdCount = std::size_t{std::numeric_limits<std::uint16_t>::max()} + 1;
    if (sourceVersions.payload.size() % 2 || sourceVersions.payload.size() > FileIdCount * 2 ||
        sourceChecksums.payload.size() % 4 || sourceChecksums.payload.size() > FileIdCount * 4) {
        throw std::runtime_error("Native map version or CRC table has an invalid size");
    }

    const auto original = sourceIndex.payload.empty() ? MapIndexData{} : MapIndexDecoder{}.decode(sourceIndex.payload);
    std::set<std::uint16_t> regionIds;
    std::set<std::uint16_t> indexedFiles;
    for (const auto& entry : original.entries) {
        regionIds.insert(entry.regionId);
        indexedFiles.insert(entry.terrainFileId);
        indexedFiles.insert(entry.locationFileId);
    }
    MapIndexData added;
    added.entries.reserve(regions.size());
    for (const auto& region : regions) {
        const auto entry = MapIndexEntry::fromCoordinates(region.regionX, region.regionY, 0, 0, region.shouldPreload);
        if (!regionIds.insert(entry.regionId).second) {
            throw std::invalid_argument("Map region is already indexed: " + std::to_string(entry.regionId));
        }
        added.entries.push_back(entry);
    }
    if (spawn.x < 0 || spawn.y < 0 || spawn.plane < 0 ||
        static_cast<std::size_t>(spawn.plane) >= PlaneCount) {
        throw std::invalid_argument("Playtest spawn is outside native map coordinates");
    }
    const auto spawnRegion = eld::world::World::regionId(eld::world::World::regionCoordAt(spawn));
    if (!spawnRegion || !regionIds.contains(*spawnRegion)) {
        throw std::invalid_argument("Playtest spawn must be in an indexed region");
    }

    ByteWriter versions(sourceVersions.payload);
    ByteWriter checksums(sourceChecksums.payload);
    for (std::size_t i = 0; i < regions.size(); ++i) {
        auto& entry = added.entries[i];
        const auto terrain = TerrainEncoder{}.encode(regions[i].terrain, entry.regionId);
        const auto locations = LocationSpawnEncoder{}.encode(regions[i].locations);
        entry.terrainFileId = appendMapFile(maps, terrain, indexedFiles, versions, checksums);
        entry.locationFileId = appendMapFile(maps, locations, indexedFiles, versions, checksums);
    }
    ByteWriter index(sourceIndex.payload);
    index.writeBytes(MapIndexEncoder{}.encode(added));
    eld::archive::ArchiveWriter writer(archive);
    writer.replace(sourceIndex.id, index.data());
    writer.replace(sourceVersions.id, versions.data());
    writer.replace(sourceChecksums.id, checksums.data());
    config.update(5, {writer.serialize(), CompressionType::None});

    const eld::cache::Cache coldCache(destination);
    const MapLoader reopened(coldCache);
    const auto coldMaps = coldCache.open(IndexId::Maps);
    const auto readback = eld::archive::load(coldCache.open(IndexId::Config), 5);
    const auto& readVersions = readback.get("map_version").payload;
    const auto& readChecksums = readback.get("map_crc").payload;
    if (readback.get("map_index").payload != index.data() || readVersions != versions.data() ||
        readChecksums != checksums.data()) {
        throw std::runtime_error("Native map tables differ after region registration");
    }
    for (std::size_t i = 0; i < regions.size(); ++i) {
        const auto& entry = added.entries[i];
        const auto* coldEntry = reopened.findEntry(entry.regionId);
        if (!coldEntry || *coldEntry != entry || reopened.terrain(entry.regionId).tiles != regions[i].terrain.tiles ||
            reopened.locations(entry.regionId) != regions[i].locations) {
            throw std::runtime_error("New native map region differs after readback: " + std::to_string(entry.regionId));
        }
        verifyNewMapFile(coldMaps, entry.terrainFileId, readVersions, readChecksums);
        verifyNewMapFile(coldMaps, entry.locationFileId, readVersions, readChecksums);
    }
}

void write(const fs::path& path, const auto& emit)
{
    std::ofstream out(path);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    emit(out);
    out.close();
    sync(path);
}

void writeState(const fs::path& stage, const PlacementIdentities& identities, std::uint64_t nextId,
                const PlacementGroups& groups, std::uint64_t nextGroupId, eld::world::TilePosition spawn)
{
    const auto savedFingerprint = fingerprint(stage / "cache");
    write(stage / "placements.txt", [&](auto& out) {
        out << "eldoria-placement-1 " << savedFingerprint << ' ' << nextId << '\n';
        for (const auto& [region, ids] : identities) {
            out << region << ' ' << ids.size();
            for (const auto id : ids) {
                out << ' ' << static_cast<std::uint64_t>(id);
            }
            out << '\n';
        }
    });
    write(stage / "groups.txt", [&](auto& out) {
        out << "eldoria-placement-groups-1 " << savedFingerprint << ' '
            << nextGroupId << ' ' << groups.size() << '\n';
        for (const auto& [id, group] : groups) {
            out << static_cast<std::uint64_t>(id) << ' ' << std::quoted(group.name) << ' '
                << group.pivot.x << ' ' << group.pivot.y << ' ' << group.pivot.sourcePlane
                << ' ' << group.members.size();
            for (const auto member : group.members) {
                out << ' ' << static_cast<std::uint64_t>(member);
            }
            out << '\n';
        }
    });
    write(stage / "spawn.txt", [&](auto& out) { out << spawn.x << ' ' << spawn.y << ' ' << spawn.plane << '\n'; });
}

constexpr auto BindingsFile = "scenery-bindings.json";
constexpr auto BindingsDigestFile = "scenery-bindings.sha256";

std::string bindingDigest(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Could not open static scenery bindings");
    }
    const std::string bytes{std::istreambuf_iterator<char>(input), {}};
    std::array<unsigned char, 32> digest{};
    unsigned size = 0;
    if (bytes.empty() || EVP_Digest(bytes.data(), bytes.size(), digest.data(), &size, EVP_sha256(), nullptr) != 1 ||
        size != digest.size()) {
        throw std::runtime_error("Could not fingerprint static scenery bindings");
    }
    std::ostringstream hex;
    for (const auto byte : digest) {
        hex << std::hex << std::setfill('0') << std::setw(2) << static_cast<unsigned>(byte);
    }
    return hex.str();
}

std::optional<std::string> verifyBindingSidecar(const fs::path& revision)
{
    const auto bindings = revision / BindingsFile;
    const auto digest = revision / BindingsDigestFile;
    const auto bindingsStatus = fs::symlink_status(bindings);
    const auto digestStatus = fs::symlink_status(digest);
    if (!fs::exists(bindingsStatus) && !fs::exists(digestStatus)) {
        return std::nullopt; // Revisions predating static registration have no binding file.
    }
    if (!fs::is_regular_file(bindingsStatus) || !fs::is_regular_file(digestStatus)) {
        throw std::runtime_error("Static scenery binding sidecar is incomplete or invalid");
    }

    std::ifstream input(digest);
    std::string expected, extra;
    if (!(input >> expected) || (input >> extra) || input.bad() || expected != bindingDigest(bindings)) {
        throw std::runtime_error("Static scenery binding sidecar fingerprint differs");
    }
    return expected;
}

void copyBindingSidecar(const fs::path& from, const fs::path& stage, const std::string& seal)
{
    for (const auto* file : {BindingsFile, BindingsDigestFile}) {
        fs::copy_file(from / file, stage / file);
        sync(stage / file);
    }
    if (verifyBindingSidecar(stage) != seal) {
        throw std::runtime_error("Staged static scenery binding sidecar differs");
    }
}

void writeBindingSidecar(const fs::path& source, const fs::path& stage)
{
    const auto destination = stage / BindingsFile;
    fs::copy_file(source, destination);
    sync(destination);
    write(stage / BindingsDigestFile, [&](auto& out) { out << bindingDigest(destination) << '\n'; });
}

void verifyRegistration(const fs::path& parent, const fs::path& result, std::uint16_t modelId,
                        std::uint16_t locationId, const std::set<std::uint16_t>& textureIds)
{
    const eld::cache::Cache source(parent), staged(result);
    using eld::cache::CompressionState;
    using eld::cache::IndexId;
    for (const auto id : {IndexId::Maps, IndexId::Models}) {
        const auto before = source.open(id);
        const auto after = staged.open(id);
        const auto originals = before.list();
        if (after.list().size() != originals.size() + (id == IndexId::Models ? 1 : 0)) {
            throw std::runtime_error("Registration changed existing map or model allocation");
        }
        for (const auto& entry : originals) {
            if (!after.contains(entry.fileId) ||
                before.get(entry.fileId).getBytes(CompressionState::Compressed) !=
                    after.get(entry.fileId).getBytes(CompressionState::Compressed)) {
                throw std::runtime_error("Registration changed an existing map or model payload");
            }
        }
        if (id == IndexId::Models && (before.contains(modelId) || !after.contains(modelId))) {
            throw std::runtime_error("Registration model ID is missing or already occupied");
        }
    }

    const auto config = eld::archive::load(staged.open(IndexId::Config), 5);
    const auto compressed = staged.open(IndexId::Models).get(modelId).getBytes(CompressionState::Compressed);
    const auto& versions = config.get("model_version").payload;
    const auto& checksums = config.get("model_crc").payload;
    const auto& flags = config.get("model_index").payload;
    const auto versionOffset = std::size_t{modelId} * 2;
    const auto checksumOffset = std::size_t{modelId} * 4;
    if (compressed.size() < 2 || versionOffset + 2 > versions.size() ||
        checksumOffset + 4 > checksums.size() || modelId >= flags.size()) {
        throw std::runtime_error("Registration model update metadata is incomplete");
    }
    using eld::binary::ByteReader;
    ByteReader version(std::span{versions}.subspan(versionOffset, 2));
    ByteReader trailer(std::span{compressed}.last(2));
    ByteReader checksum(std::span{checksums}.subspan(checksumOffset, 4));
    if (version.readU16() != trailer.readU16() ||
        checksum.readU32() != crc32_z(0, compressed.data(), compressed.size() - 2)) {
        throw std::runtime_error("Registration model version or CRC differs from its native payload");
    }

    const eld::location::LocationLoader oldLocations(source), locations(staged);
    if (oldLocations.contains(locationId) || locations.listIds().size() != oldLocations.listIds().size() + 1) {
        throw std::runtime_error("Registration did not append a unique location");
    }
    const auto& location = locations.data(locationId);
    if (location.name.empty() || location.name == "null" || location.models.size() != 1 ||
        location.models.front().id != modelId || location.models.front().type.value_or(10) != 10) {
        throw std::runtime_error("Registration requires a named static shape-10 location with the allocated model");
    }

    const eld::model::ModelLoader models(staged);
    const auto& model = models.get(modelId);
    const eld::texture::TextureLoader oldTextures(source), textures(staged);
    std::set<std::uint16_t> referenced;
    for (const auto& face : model.faces) {
        if (face.textureId) {
            referenced.insert(*face.textureId);
        }
    }
    if (referenced != textureIds) {
        throw std::runtime_error("Registration texture dependencies disagree with the native model");
    }
    for (const auto id : textureIds) {
        if (oldTextures.contains(id) || textures.get(id).pixels.empty()) {
            throw std::runtime_error("Registration texture is empty or already occupied");
        }
    }
}

} // namespace

PlacementRevisions::PlacementRevisions(fs::path workspace, fs::path baseCache, const std::string& requestedRevision)
    : root_(fs::weakly_canonical(workspace)), cache_(fs::weakly_canonical(baseCache))
{
    const auto relative = root_.lexically_relative(cache_);
    if (root_ == cache_ || (!relative.empty() && *relative.begin() != "..")) {
        throw std::invalid_argument("Editor workspace must be outside the base cache");
    }
    fs::create_directories(root_);
    expectedLatest_ = readLatest(root_);
    revision_ = requestedRevision.empty() ? expectedLatest_ : requestedRevision;
    if (revision_ == "base") {
        revision_.clear();
    }
    if (!revision_.empty()) {
        if (!revisionName(revision_)) {
            throw std::invalid_argument("Invalid editor revision name");
        }
        bindingSeal_ = verifyBindingSidecar(root_ / revision_);
        cache_ = fs::canonical(root_ / revision_ / "cache");
        std::ifstream input(root_ / revision_ / "placements.txt");
        std::string format;
        if (!(input >> format >> fingerprint_ >> nextId_) || format != "eldoria-placement-1" ||
            fingerprint_ != fingerprint(cache_)) {
            throw std::runtime_error("Editor revision fingerprint or identity file is invalid");
        }
        unsigned region = 0;
        std::size_t count = 0;
        while (input >> region >> count) {
            if (region > 65535 || count > 1'000'000 || identities_.contains(region)) {
                throw std::runtime_error("Invalid placement identities in revision");
            }
            auto& ids = identities_[static_cast<std::uint16_t>(region)];
            for (std::size_t i = 0; i < count; ++i) {
                std::uint64_t id;
                if (!(input >> id)) {
                    throw std::runtime_error("Incomplete placement identities in revision");
                }
                ids.push_back(PlacementId{id});
            }
        }
        if (!input.eof()) {
            throw std::runtime_error("Invalid trailing placement identities in revision");
        }
        const auto groupPath = root_ / revision_ / "groups.txt";
        if (fs::exists(groupPath)) {
            std::ifstream groupFile(groupPath);
            std::string version, groupFingerprint;
            std::size_t groupCount = 0;
            if (!(groupFile >> version >> groupFingerprint >> nextGroupId_ >> groupCount) ||
                version != "eldoria-placement-groups-1" || groupFingerprint != fingerprint_ ||
                groupCount > 1'000'000) {
                throw std::runtime_error("Invalid group sidecar header");
            }
            for (std::size_t index = 0; index < groupCount; ++index) {
                std::uint64_t id = 0;
                std::size_t count = 0;
                PlacementGroup group{};
                if (!(groupFile >> id >> std::quoted(group.name) >> group.pivot.x >> group.pivot.y >>
                      group.pivot.sourcePlane >> count) || count < 2 || count > 1'000'000) {
                    throw std::runtime_error("Invalid group sidecar record");
                }
                group.id = PlacementGroupId{id};
                for (std::size_t member = 0; member < count; ++member) {
                    std::uint64_t placementId = 0;
                    if (!(groupFile >> placementId)) {
                        throw std::runtime_error("A group has an incomplete membership list");
                    }
                    group.members.push_back(PlacementId{placementId});
                }
                if (!groups_.emplace(group.id, std::move(group)).second) {
                    throw std::runtime_error("Duplicate group identity in revision");
                }
            }
            groupFile >> std::ws;
            if (!groupFile.eof()) {
                throw std::runtime_error("Invalid trailing group records in revision");
            }
        }
    } else {
        fingerprint_ = fingerprint(cache_);
    }
}

std::string PlacementRevisions::save(const PlacementEditor& editor,
                                     const eld::world::World& world, eld::world::TilePosition spawn)
{
    return publish([&](const fs::path& stage) {
        const auto terrainPayloads = editor.terrainPayloads();
        std::map<std::uint16_t, std::vector<std::uint8_t>> locationPayloads;
        for (const auto region : editor.changedRegions()) {
            locationPayloads.emplace(region, eld::map::LocationSpawnEncoder{}.encode(editor.spawns(region)));
        }
        const auto destination = stage / "cache";
        copyCache(cache_, destination);
        const eld::cache::Cache cache(destination);
        eld::map::MapLoader base(cache);
        const auto sourceStore = eld::cache::Cache(cache_).open(eld::cache::IndexId::Maps);
        auto maps = cache.open(eld::cache::IndexId::Maps);
        auto config = cache.open(eld::cache::IndexId::Config);
        const auto archive = eld::archive::load(config, 5);
        ByteWriter versions(archive.get("map_version").payload);
        ByteWriter checksums(archive.get("map_crc").payload);
        std::set<std::uint16_t> changedFiles;
        const auto applyPayloads = [&](const auto& payloads, bool terrain) {
            for (const auto& [region, bytes] : payloads) {
                const auto* owner = base.findEntry(region);
                if (!owner) {
                    throw std::runtime_error("Unknown native map region " + std::to_string(region));
                }
                const auto file = terrain ? owner->terrainFileId : owner->locationFileId;
                for (const auto& entry : base.entries()) {
                    if ((entry.terrainFileId == file && (!terrain || entry.regionId != region)) ||
                        (entry.locationFileId == file && (terrain || entry.regionId != region))) {
                        throw std::runtime_error("Region " + std::to_string(region) + " shares its native map file");
                    }
                }
                changedFiles.insert(file);
                updateMetadata(maps, archive, versions, checksums, file, bytes);
            }
        };
        applyPayloads(terrainPayloads, true);
        applyPayloads(locationPayloads, false);
        if (!changedFiles.empty()) {
            eld::archive::ArchiveWriter writer(archive);
            writer.replace(archive.get("map_version").id, versions.data());
            writer.replace(archive.get("map_crc").id, checksums.data());
            config.update(5, {writer.serialize(), CompressionType::None});
        }

        const eld::map::MapLoader reopened(cache);
        const eld::location::LocationLoader definitions(cache);
        const auto readbackArchive = eld::archive::load(config, 5);
        if (readbackArchive.get("map_version").payload != versions.data() ||
            readbackArchive.get("map_crc").payload != checksums.data()) {
            throw std::runtime_error("Native map metadata differs after readback");
        }
        for (const auto& [region, bytes] : locationPayloads) {
            if (reopened.locations(region) != editor.spawns(region)) {
                throw std::runtime_error("Native placement readback differs in region " + std::to_string(region));
            }
        }
        for (const auto& [region, bytes] : terrainPayloads) {
            const auto file = reopened.findEntry(region)->terrainFileId;
            if (maps.get(file).getBytes(eld::cache::CompressionState::Decompressed) != bytes) {
                throw std::runtime_error("Native terrain readback differs in region " + std::to_string(region));
            }
            // Decode even if this edited region is outside the loaded world window.
            reopened.terrain(region);
        }
        for (const auto file : changedFiles) {
            const auto compressed = maps.get(file).getBytes(eld::cache::CompressionState::Compressed);
            const auto offset = std::size_t{file} * 4;
            const auto& table = checksums.data();
            const auto crc = (std::uint32_t{table.at(offset)} << 24) |
                (std::uint32_t{table.at(offset + 1)} << 16) |
                (std::uint32_t{table.at(offset + 2)} << 8) | table.at(offset + 3);
            const auto& version = versions.data();
            if (compressed.size() < 2 || crc32_z(0, compressed.data(), compressed.size() - 2) != crc ||
                compressed[compressed.size() - 2] != version.at(std::size_t{file} * 2) ||
                compressed.back() != version.at(std::size_t{file} * 2 + 1)) {
                throw std::runtime_error("Native map CRC differs after readback");
            }
        }
        for (const auto& entry : sourceStore.list()) {
            if (!changedFiles.contains(entry.fileId) &&
                sourceStore.get(entry.fileId).getBytes(eld::cache::CompressionState::Compressed) !=
                maps.get(entry.fileId).getBytes(eld::cache::CompressionState::Compressed)) {
                throw std::runtime_error("An untouched native map payload differs after save");
            }
        }
        for (const auto region : world.loadedRegionIds()) {
            const auto loaded = RegionBuilder{}.build(region, reopened, definitions);
            if (loaded.collision != world.region(region)->collision) {
                throw std::runtime_error("Native collision readback differs in region " + std::to_string(region));
            }
        }

        writeState(stage, editor.identities(), editor.nextId(), editor.groups(), editor.nextGroupId(), spawn);
        if (bindingSeal_) {
            copyBindingSidecar(root_ / revision_, stage, *bindingSeal_);
        }
    });
}

std::string PlacementRevisions::adoptRegistration(const fs::path& registration,
                                                  std::optional<eld::world::TilePosition> baseSpawn)
{
    return publish([&](const fs::path& stage) {
        std::ifstream input(registration / "adoption.txt");
        std::string version, parent, before, after;
        std::uint16_t modelId = 0, locationId = 0;
        std::size_t textureCount = 0;
        if (!(input >> version >> parent >> before >> after >> modelId >> locationId >> textureCount) ||
            version != "eldoria-static-registration-1" || textureCount > 64 ||
            parent != (revision_.empty() ? "base" : revision_) || revision_ != expectedLatest_ ||
            before != fingerprint_) {
            throw std::runtime_error("Static registration was planned against a different workspace head");
        }
        std::set<std::uint16_t> textures;
        for (std::size_t i = 0; i < textureCount; ++i) {
            std::uint16_t texture = 0;
            if (!(input >> texture) || !textures.insert(texture).second) {
                throw std::runtime_error("Invalid static registration texture allocation");
            }
        }
        input >> std::ws;
        if (!input.eof()) {
            throw std::runtime_error("Unexpected static registration receipt data");
        }
        const auto destination = stage / "cache";
        copyCache(registration / "cache", destination);
        if (fingerprint(destination) != after) {
            throw std::runtime_error("Staged static registration cache fingerprint differs");
        }
        verifyRegistration(cache_, destination, modelId, locationId, textures);
        if (!revision_.empty()) {
            std::ifstream spawnFile(root_ / revision_ / "spawn.txt");
            eld::world::TilePosition previous{};
            if (!(spawnFile >> previous.x >> previous.y >> previous.plane)) {
                throw std::runtime_error("Could not preserve the playtest spawn");
            }
            baseSpawn = previous;
        }
        if (!baseSpawn) {
            throw std::runtime_error("First static registration requires a playtest spawn");
        }
        const eld::cache::Cache staged(destination);
        const eld::map::MapLoader maps(staged);
        const eld::location::LocationLoader locations(staged);
        const auto region = eld::world::World::regionId(eld::world::World::regionCoordAt(*baseSpawn));
        if (!region || !maps.contains(*region) ||
            RegionBuilder{}.build(*region, maps, locations).collision.blocked(*baseSpawn)) {
            throw std::runtime_error("Static registration playtest spawn is absent or blocked");
        }
        const PlacementEditor validated(maps, locations, identities_, nextId_, groups_, nextGroupId_);
        writeState(stage, validated.identities(), validated.nextId(), validated.groups(), validated.nextGroupId(), *baseSpawn);
        writeBindingSidecar(registration / BindingsFile, stage);
    });
}

std::string PlacementRevisions::registerRegions(std::span<const RegionRegistration> regions,
                                                std::optional<eld::world::TilePosition> baseSpawn)
{
    if (regions.empty()) {
        throw std::invalid_argument("Region registration requires at least one new region");
    }
    if (revision_ != expectedLatest_) {
        throw std::runtime_error("Region registration requires the current workspace head");
    }
    if (revision_.empty() && !baseSpawn) {
        throw std::invalid_argument("First region registration requires a playtest spawn");
    }
    return publish([&](const fs::path& stage) {
        auto spawn = baseSpawn.value_or(eld::world::TilePosition{});
        if (!revision_.empty()) {
            std::ifstream spawnFile(root_ / revision_ / "spawn.txt");
            if (!(spawnFile >> spawn.x >> spawn.y >> spawn.plane)) {
                throw std::runtime_error("Could not preserve the playtest spawn");
            }
        }
        const auto destination = stage / "cache";
        copyCache(cache_, destination);
        registerNativeRegions(destination, regions, spawn);
        writeState(stage, identities_, nextId_, groups_, nextGroupId_, spawn);
        if (bindingSeal_) {
            copyBindingSidecar(root_ / revision_, stage, *bindingSeal_);
        }
    });
}

std::string PlacementRevisions::publish(const std::function<void(const fs::path&)>& prepare)
{
    const FileDescriptor lock(root_ / ".save.lock", O_CREAT | O_RDWR | O_NOFOLLOW);
    if (::flock(lock.get(), LOCK_EX | LOCK_NB) != 0) {
        throw std::runtime_error("Another editor is publishing a revision");
    }
    if (readLatest(root_) != expectedLatest_ || fingerprint(cache_) != fingerprint_) {
        throw std::runtime_error("The workspace changed. Reopen it before saving");
    }

    if (!revision_.empty() && verifyBindingSidecar(root_ / revision_) != bindingSeal_) {
        throw std::runtime_error("Static scenery binding sidecar changed. Reopen before saving");
    }

    std::string name;
    for (unsigned i = 1; i < 1'000'000; ++i) {
        std::ostringstream next;
        next << "revision-" << std::setfill('0') << std::setw(6) << i;
        if (!fs::exists(root_ / next.str())) {
            name = next.str();
            break;
        }
    }
    if (name.empty()) {
        throw std::runtime_error("No revision names available");
    }
    auto pattern = (root_ / ".save-XXXXXX").string();
    if (!::mkdtemp(pattern.data())) {
        throw std::system_error(errno, std::generic_category(), "Create editor staging directory");
    }
    const fs::path stage(pattern);
    try {
        prepare(stage);
        const auto destination = stage / "cache";
        for (const auto* file : CacheFiles) {
            sync(destination / file);
        }
        sync(destination, true);
        sync(stage, true);
        if (fingerprint(cache_) != fingerprint_) {
            throw std::runtime_error("The source cache changed during save");
        }
        if (!revision_.empty() && verifyBindingSidecar(root_ / revision_) != bindingSeal_) {
            throw std::runtime_error("Static scenery binding sidecar changed during save");
        }
        const auto pointer = root_ / (".latest-" + stage.filename().string());
        write(stage / "latest", [&](auto& out) { out << name << '\n'; });
        fs::create_hard_link(stage / "latest", pointer);
        try {
            fs::rename(stage, root_ / name);
            sync(root_, true);
            fs::rename(pointer, root_ / "LATEST");
            sync(root_, true);
        } catch (...) {
            std::error_code ignored;
            fs::remove(pointer, ignored);
            throw;
        }
        expectedLatest_ = name;
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(stage, ignored);
        throw;
    }
    return name;
}

} // namespace eld::runtime::map
