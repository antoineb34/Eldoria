#include "model/ModelStore.h"

#include <algorithm>
#include <array>
#include <exception>
#include <filesystem>
#include <limits>
#include <random>
#include <span>
#include <stdexcept>
#include <string>

#include <zlib.h>

#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "binary/Compression.h"
#include "model/ModelDecoder.h"
#include "model/ModelEncoder.h"

namespace eld::model {
namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using eld::archive::Archive;
using eld::archive::ArchiveReader;
using eld::binary::ByteReader;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using eld::cache::IndexId;

constexpr std::uint16_t UpdateArchiveId = 5;
constexpr std::size_t IdCount = std::size_t{std::numeric_limits<ModelId>::max()} + 1;
constexpr auto DataFile = "main_file_cache.dat";
constexpr std::array PublishedFiles{DataFile, "main_file_cache.idx1", "main_file_cache.idx0"};

fs::path createStage(const fs::path& root) {
    std::random_device random;
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        const auto path = root / (".model-publication-" + std::to_string(random()));
        if (fs::create_directory(path)) {
            return path;
        }
    }
    throw std::runtime_error("Could not reserve a model publication staging directory");
}

class StagedCache {
public:
    explicit StagedCache(const eld::cache::Cache& source)
        : root_(source.rootPath()), stage_(createStage(root_)) {
        try {
            copy(root_ / DataFile);
            for (const auto& index : source.list()) {
                copy(index.path);
            }
        } catch (...) {
            cleanup();
            throw;
        }
    }

    ~StagedCache() { cleanup(); }
    StagedCache(const StagedCache&) = delete;
    StagedCache& operator=(const StagedCache&) = delete;

    const fs::path& path() const { return stage_; }

    void publish() {
        // These three replacements share a filesystem with the source.
        // The caller holds exclusive write access for the duration of publication.
        const auto backup = stage_ / "original";
        fs::create_directory(backup);
        for (const auto* name : PublishedFiles) {
            fs::create_hard_link(root_ / name, backup / name);
        }

        std::size_t installed = 0;
        try {
            for (const auto* name : PublishedFiles) {
                fs::rename(stage_ / name, root_ / name);
                ++installed;
            }
        } catch (...) {
            while (installed > 0) {
                const auto* name = PublishedFiles[--installed];
                std::error_code error;
                fs::rename(backup / name, root_ / name, error);
                if (error) {
                    recoverableStage_ = true;
                }
            }
            if (recoverableStage_) {
                throw std::runtime_error("Model publication rollback needs filesystem recovery from " + backup.string());
            }
            throw;
        }
    }

private:
    void copy(const fs::path& source) {
        const auto target = stage_ / source.filename();
        fs::copy_file(source, target);
        fs::permissions(target, fs::perms::owner_write, fs::perm_options::add);
    }

    void cleanup() noexcept {
        if (!recoverableStage_) {
            std::error_code ignored;
            fs::remove_all(stage_, ignored);
        }
    }

    fs::path root_;
    fs::path stage_;
    bool recoverableStage_ = false;
};

struct Metadata {
    ByteWriter versions;
    ByteWriter checksums;
    ByteWriter flags;
};

const eld::archive::ArchiveFile& uniqueMember(const Archive& archive, std::string_view name) {
    const auto& member = archive.get(name);
    if (std::ranges::count(archive.list(), member.nameHash, &eld::archive::ArchiveFile::nameHash) != 1) {
        throw std::runtime_error("Duplicate native model metadata member " + std::string(name));
    }
    return member;
}

Metadata readMetadata(const Archive& archive) {
    const auto& versions = uniqueMember(archive, "model_version").payload;
    const auto& checksums = uniqueMember(archive, "model_crc").payload;
    const auto& flags = uniqueMember(archive, "model_index").payload;
    if (flags.size() > IdCount || versions.size() != flags.size() * 2 || checksums.size() != flags.size() * 4) {
        throw std::runtime_error("Native model version, CRC or index table has an invalid size");
    }
    return {ByteWriter(versions), ByteWriter(checksums), ByteWriter(flags)};
}

std::uint16_t versionAt(const Metadata& metadata, ModelId id) {
    return id < metadata.flags.size()
        ? ByteReader(std::span(metadata.versions.data()).subspan(std::size_t{id} * 2, 2)).readU16() : 0;
}

std::uint32_t checksumAt(const Metadata& metadata, ModelId id) {
    return id < metadata.flags.size()
        ? ByteReader(std::span(metadata.checksums.data()).subspan(std::size_t{id} * 4, 4)).readU32() : 0;
}

std::uint32_t crc(std::span<const std::uint8_t> compressed) {
    return static_cast<std::uint32_t>(crc32_z(0, compressed.data(), compressed.size()));
}

void verifyMetadata(const Metadata& metadata, ModelId id, std::span<const std::uint8_t> stored) {
    const auto version = versionAt(metadata, id);
    if (version == 0 || stored.size() < 2 || ByteReader(stored.last(2)).readU16() != version ||
        crc(stored.first(stored.size() - 2)) != checksumAt(metadata, id)) {
        throw std::runtime_error("Native model version or CRC disagrees with payload for ID " + std::to_string(id));
    }
}

CompressionType archiveCompression(const eld::cache::File& file) {
    if (file.compression() != CompressionType::None) {
        try {
            ArchiveReader{}.read(file.storedBytes());
        } catch (const eld::archive::ArchiveReadError&) {
            return file.compression();
        }
    }
    return CompressionType::None;
}

}

ModelStore::ModelStore(const eld::cache::Cache& cache)
    : cache_(cache), store_(cache_.open(IndexId::Models)) {}

NativeModel ModelStore::get(ModelId id) const {
    const auto file = store_.get(id);
    try {
        return ModelDecoder{}.decode(file.decodedBytes());
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode model " + std::to_string(id) + ": " + error.what());
    }
}

std::optional<NativeModel> ModelStore::find(ModelId id) const {
    return contains(id) ? std::optional{get(id)} : std::nullopt;
}

std::vector<ModelId> ModelStore::listIds() const {
    const auto entries = store_.list();
    std::vector<ModelId> ids;
    ids.reserve(entries.size());
    for (const auto& entry : entries) {
        ids.push_back(entry.fileId);
    }
    return ids;
}

bool ModelStore::contains(ModelId id) const {
    return store_.contains(id);
}

std::size_t ModelStore::count() const {
    return store_.count();
}

ModelId ModelStore::create(const NativeModel& model) {
    return publish(std::nullopt, model);
}

void ModelStore::update(ModelId id, const NativeModel& model) {
    publish(id, model);
}

ModelId ModelStore::publish(std::optional<ModelId> requested, const NativeModel& model) {
    const auto payload = ModelEncoder{}.encode(model);
    const ModelDecoder decoder;
    if (decoder.decode(payload) != model) {
        throw std::runtime_error("Encoded native model differs from the supplied model");
    }

    ModelId id;
    if (requested) {
        id = *requested;
        if (!store_.contains(id)) {
            throw std::out_of_range("Cannot update an unknown native model: " + std::to_string(id));
        }
    } else {
        const auto slots = store_.slotCount();
        if (slots >= IdCount) {
            throw std::out_of_range("Native model index has no append IDs left");
        }
        id = static_cast<ModelId>(slots);
    }

    const auto configs = cache_.open(IndexId::Config);
    const ArchiveReader reader;
    const auto original = reader.read(configs, UpdateArchiveId);
    auto metadata = readMetadata(original);
    const auto previousVersion = versionAt(metadata, id);
    const auto previousCrc = checksumAt(metadata, id);
    const auto previousFlags = id < metadata.flags.size() ? metadata.flags.data()[id] : 0;
    if (requested) {
        const auto stored = store_.get(id).storedBytes();
        if (previousVersion != 0 || previousCrc != 0) {
            verifyMetadata(metadata, id, stored);
        }
    } else if (previousVersion != 0 || previousCrc != 0 || previousFlags != 0) {
        throw std::runtime_error("Native model append ID is reserved in metadata: " + std::to_string(id));
    }

    auto stored = eld::binary::compress(payload, CompressionType::Gzip);
    const auto version = static_cast<std::uint16_t>(previousVersion % (IdCount - 1) + 1);
    const auto checksum = crc(stored);
    stored.push_back(static_cast<std::uint8_t>(version >> 8));
    stored.push_back(static_cast<std::uint8_t>(version));
    const auto slots = std::max(metadata.flags.size(), std::size_t{id} + 1);
    metadata.flags.resize(slots);
    metadata.versions.resize(slots * 2);
    metadata.checksums.resize(slots * 4);
    metadata.versions.setU16(std::size_t{id} * 2, version);
    metadata.checksums.setU32(std::size_t{id} * 4, checksum);

    eld::archive::ArchiveWriter writer(original);
    writer.replace(original.get("model_version").id, metadata.versions.takeData());
    writer.replace(original.get("model_crc").id, metadata.checksums.takeData());
    writer.replace(original.get("model_index").id, metadata.flags.takeData());
    auto candidate = writer.serializePreservingMembers(original, eld::archive::ArchiveReplacementCompression::Preserve);

    StagedCache stage(cache_);
    const eld::cache::Cache staging(stage.path());
    auto models = staging.open(IndexId::Models);
    if (requested) {
        models.update(id, {std::move(stored), CompressionType::None});
    } else if (models.create({std::move(stored), CompressionType::None}, eld::cache::FileIdAllocationPolicy::Append) != id) {
        throw std::runtime_error("Native model allocation changed during publication");
    }
    staging.open(IndexId::Config).update(UpdateArchiveId,
        {std::move(candidate), archiveCompression(configs.get(UpdateArchiveId))});

    const eld::cache::Cache cold(stage.path());
    const auto coldFile = cold.open(IndexId::Models).get(id);
    if (coldFile.decodedBytes() != payload || ModelStore(cold).get(id) != model) {
        throw std::runtime_error("Cold native model read differs from staged model");
    }
    const auto coldArchive = reader.read(cold.open(IndexId::Config), UpdateArchiveId);
    verifyMetadata(readMetadata(coldArchive), id, coldFile.storedBytes());

    stage.publish();
    return id;
}

}
