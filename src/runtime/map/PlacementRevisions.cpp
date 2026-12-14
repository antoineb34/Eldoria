#include "PlacementRevisions.h"

#include <array>
#include <cerrno>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <system_error>

#include <fcntl.h>
#include <openssl/evp.h>
#include <sys/file.h>
#include <unistd.h>
#include <zlib.h>

#include "archive/Archive.h"
#include "binary/ByteWriter.h"
#include "binary/Compression.h"
#include "cache/Cache.h"
#include "cache/Sector.h"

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

auto packed(const eld::map::MapLocationSpawn& spawn)
{
    return (int{spawn.plane} << 12) | (int{spawn.x} << 6) | spawn.y;
}

void copyCache(const fs::path& from, const fs::path& to)
{
    fs::create_directory(to);
    for (const auto* name : CacheFiles) {
        fs::copy_file(from / name, to / name);
        fs::permissions(to / name, fs::perms::owner_write, fs::perm_options::add);
    }
    const auto dat = to / CacheFiles.front();
    const auto size = fs::file_size(dat);
    constexpr auto sectorSize = eld::cache::Sector::TotalSize;
    fs::resize_file(dat, (size + sectorSize - 1) / sectorSize * sectorSize);
}

void updateMetadata(eld::cache::Store& maps, const eld::archive::Archive& archive,
                    ByteWriter& versions, ByteWriter& checksums, std::uint16_t file,
                    const std::vector<std::uint8_t>& bytes)
{
    const auto versionOffset = std::size_t{file} * 2;
    const auto crcOffset = std::size_t{file} * 4;
    const auto& oldVersions = archive.get("map_version").payload;
    unsigned version = 0;
    if (versionOffset + 2 <= oldVersions.size()) {
        version = (unsigned{oldVersions[versionOffset]} << 8) | oldVersions[versionOffset + 1];
    }
    version = version % 65535 + 1;
    auto compressed = eld::binary::compress(bytes, CompressionType::Gzip);
    const auto crc = crc32_z(0, compressed.data(), compressed.size());
    compressed.push_back(static_cast<std::uint8_t>(version >> 8));
    compressed.push_back(static_cast<std::uint8_t>(version));
    maps.update(file, {std::move(compressed), CompressionType::None});
    if (versions.size() < versionOffset + 2) {
        versions.resize(versionOffset + 2);
    }
    if (checksums.size() < crcOffset + 4) {
        checksums.resize(crcOffset + 4);
    }
    versions.setU16(versionOffset, version);
    checksums.setU32(crcOffset, static_cast<std::uint32_t>(crc));
}

void writeArchive(eld::cache::Store& config, const eld::archive::Archive& archive,
                  const ByteWriter& versions, const ByteWriter& checksums)
{
    ByteWriter table;
    ByteWriter data;
    table.writeU16(static_cast<std::uint16_t>(archive.count()));
    for (const auto& member : archive.list()) {
        const auto& bytes = member.id == archive.get("map_version").id ? versions.data()
            : member.id == archive.get("map_crc").id ? checksums.data() : member.payload;
        table.writeU32(member.nameHash);
        table.writeU24(bytes.size());
        table.writeU24(bytes.size());
        data.writeBytes(bytes);
    }
    ByteWriter result;
    result.writeU24(table.size() + data.size());
    result.writeU24(table.size() + data.size());
    result.writeBytes(table.data());
    result.writeBytes(data.data());
    config.update(5, {result.takeData(), CompressionType::None});
}

} // namespace

std::vector<std::uint8_t> encodeLocationSpawns(const eld::map::MapLocationData& spawns)
{
    ByteWriter out;
    int object = -1;
    int position = 0;
    for (const auto& spawn : spawns) {
        if (spawn.plane > 3 || spawn.x > 63 || spawn.y > 63 || spawn.type > 63 || spawn.rotation > 3) {
            throw std::invalid_argument("Location placement is outside the native field range");
        }
        if (spawn.id != object) {
            if (object >= 0) {
                out.writeU8(0);
            }
            const int delta = spawn.id - object;
            if (delta < 1 || delta > 32767) {
                throw std::invalid_argument("Location definition delta cannot be encoded");
            }
            out.writeUnsignedSmart(delta);
            object = spawn.id;
            position = 0;
        }
        const auto next = packed(spawn);
        if (next < position) {
            throw std::invalid_argument("Location positions must be in native order");
        }
        out.writeUnsignedSmart(next - position + 1);
        position = next;
        out.writeU8(static_cast<std::uint8_t>(spawn.type * 4 + spawn.rotation));
    }
    if (object >= 0) {
        out.writeU8(0);
    }
    out.writeU8(0);
    return out.takeData();
}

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
    const FileDescriptor lock(root_ / ".save.lock", O_CREAT | O_RDWR | O_NOFOLLOW);
    if (::flock(lock.get(), LOCK_EX | LOCK_NB) != 0) {
        throw std::runtime_error("Another editor is publishing a revision");
    }
    if (readLatest(root_) != expectedLatest_ || fingerprint(cache_) != fingerprint_) {
        throw std::runtime_error("The workspace changed. Reopen it before saving");
    }

    const auto terrainPayloads = editor.terrainPayloads();
    std::map<std::uint16_t, std::vector<std::uint8_t>> locationPayloads;
    for (const auto region : editor.changedRegions()) {
        locationPayloads.emplace(region, encodeLocationSpawns(editor.spawns(region)));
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
            writeArchive(config, archive, versions, checksums);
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

        const auto write = [](const fs::path& path, const auto& emit) {
            std::ofstream out(path);
            out.exceptions(std::ios::failbit | std::ios::badbit);
            emit(out);
            out.close();
            sync(path);
        };
        const auto savedFingerprint = fingerprint(destination);
        write(stage / "placements.txt", [&](auto& out) {
            out << "eldoria-placement-1 " << savedFingerprint << ' ' << editor.nextId() << '\n';
            for (const auto& [region, ids] : editor.identities()) {
                out << region << ' ' << ids.size();
                for (const auto id : ids) {
                    out << ' ' << static_cast<std::uint64_t>(id);
                }
                out << '\n';
            }
        });
        write(stage / "groups.txt", [&](auto& out) {
            out << "eldoria-placement-groups-1 " << savedFingerprint << ' '
                << editor.nextGroupId() << ' ' << editor.groups().size() << '\n';
            for (const auto& [id, group] : editor.groups()) {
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
        for (const auto* file : CacheFiles) {
            sync(destination / file);
        }
        sync(destination, true);
        sync(stage, true);
        if (fingerprint(cache_) != fingerprint_) {
            throw std::runtime_error("The source cache changed during save");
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
