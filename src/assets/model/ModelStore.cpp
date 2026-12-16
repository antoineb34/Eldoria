#include "model/ModelStore.h"

#include <algorithm>
#include <exception>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>

#include <zlib.h>

#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "binary/Compression.h"
#include "model/ModelDecoder.h"
#include "model/ModelEncoder.h"

namespace eld::assets::model {
namespace {

using eld::archive::Archive;
using eld::archive::ArchiveReader;
using eld::binary::ByteReader;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using eld::cache::IndexId;

constexpr std::uint16_t UpdateArchiveId = 5;
constexpr std::size_t IdCount = std::size_t{std::numeric_limits<ModelId>::max()} + 1;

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

}

ModelStore::ModelStore(const eld::cache::Cache& cache)
    : cache_(cache), store_(cache_.open(IndexId::Models)) {}

Model ModelStore::decode(const cache::File& file) const {
    try {
        return ModelDecoder{}.decode(file.decodedBytes());
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode model " + std::to_string(file.id()) + ": " + error.what());
    }
}

std::shared_ptr<const Model> ModelStore::read(ModelId id) const {
    const std::lock_guard lock(mutex_);
    return load(id);
}

std::shared_ptr<const Model> ModelStore::find(ModelId id) const {
    const std::lock_guard lock(mutex_);
    return store_.contains(id) ? load(id) : nullptr;
}

std::shared_ptr<const Model> ModelStore::load(ModelId id) const {
    if (const auto found = models_.find(id); found != models_.end()) {
        return found->second.model;
    }
    const auto file = store_.get(id);
    auto model = std::make_shared<const Model>(decode(file));
    models_.emplace(id, Snapshot{model, file.entry()});
    return model;
}

void ModelStore::refresh(std::optional<ModelId> id) const {
    const std::lock_guard lock(mutex_);
    if (id) {
        models_.erase(*id);
    } else {
        models_.clear();
    }
}

std::vector<ModelId> ModelStore::listIds() const {
    const std::lock_guard lock(mutex_);
    const auto entries = store_.list();
    std::vector<ModelId> ids;
    ids.reserve(entries.size());
    for (const auto& entry : entries) {
        ids.push_back(entry.fileId);
    }
    return ids;
}

bool ModelStore::contains(ModelId id) const {
    const std::lock_guard lock(mutex_);
    return store_.contains(id);
}

std::size_t ModelStore::count() const {
    const std::lock_guard lock(mutex_);
    return store_.count();
}

ModelId ModelStore::create(const Model& model) {
    return publish(std::nullopt, model, nullptr);
}

void ModelStore::update(ModelId id, const Model& model, const Model* expected) {
    publish(id, model, expected);
}

ModelId ModelStore::publish(std::optional<ModelId> requested, const Model& model, const Model* expected) {
    const std::lock_guard lock(mutex_);
    const auto payload = ModelEncoder{}.encode(model);
    if (ModelDecoder{}.decode(payload) != model) {
        throw std::runtime_error("Encoded native model differs from the supplied model");
    }

    std::optional<cache::IndexEntry> expectedEntry;
    if (requested) {
        if (const auto cached = models_.find(*requested);
            cached != models_.end() && (!expected || expected == cached->second.model.get())) {
            expected = cached->second.model.get();
            expectedEntry = cached->second.entry;
        }
    }

    auto resource = std::make_shared<const Model>(model);
    ModelId id = 0;
    std::uint8_t flags = 0;
    cache::IndexEntry verifiedEntry{};
    const ArchiveReader reader;
    const auto prepare = [&](const cache::Cache& staging) {
        auto models = staging.open(IndexId::Models);
        auto configs = staging.open(IndexId::Config);
        std::optional<cache::File> previous;
        if (requested) {
            id = *requested;
            if (!models.contains(id)) {
                throw std::out_of_range("Cannot update an unknown native model: " + std::to_string(id));
            }
            previous = models.get(id);
            if (expectedEntry && (previous->entry().firstSector != expectedEntry->firstSector ||
                                  previous->entry().size != expectedEntry->size)) {
                throw cache::WriteConflict();
            }
            if (expected && decode(*previous) != *expected) {
                throw cache::WriteConflict();
            }
        } else {
            const auto slots = models.slotCount();
            if (slots >= IdCount) {
                throw std::out_of_range("Native model index has no append IDs left");
            }
            id = static_cast<ModelId>(slots);
        }

        const auto archiveFile = configs.get(UpdateArchiveId);
        const auto original = reader.read(archiveFile);
        auto metadata = readMetadata(original);
        const auto previousVersion = versionAt(metadata, id);
        const auto previousCrc = checksumAt(metadata, id);
        flags = id < metadata.flags.size() ? metadata.flags.data()[id] : 0;
        if (previous) {
            if (previousVersion != 0 || previousCrc != 0) {
                verifyMetadata(metadata, id, previous->storedBytes());
            }
        } else if (previousVersion != 0 || previousCrc != 0 || flags != 0) {
            throw std::runtime_error("Native model append ID is reserved in metadata: " + std::to_string(id));
        }

        auto stored = eld::binary::compress(payload, CompressionType::Gzip);
        const auto version = static_cast<std::uint16_t>(previousVersion % (IdCount - 1) + 1);
        const auto checksum = crc(stored);
        ByteWriter trailer(std::move(stored));
        trailer.writeU16(version);

        const auto slots = std::max(metadata.flags.size(), std::size_t{id} + 1);
        metadata.flags.resize(slots);
        metadata.versions.resize(slots * 2);
        metadata.checksums.resize(slots * 4);
        metadata.versions.setU16(std::size_t{id} * 2, version);
        metadata.checksums.setU32(std::size_t{id} * 4, checksum);

        eld::archive::ArchiveWriter writer(original);
        writer.replace(original.get("model_version").id, metadata.versions.takeData());
        writer.replace(original.get("model_crc").id, metadata.checksums.takeData());
        if (metadata.flags.data() != original.get("model_index").payload) {
            writer.replace(original.get("model_index").id, metadata.flags.takeData());
        }
        auto candidate = writer.serializePreservingMembers(original, eld::archive::ArchiveReplacementCompression::Preserve);
        const auto checked = readMetadata(reader.read(candidate));
        verifyMetadata(checked, id, trailer.data());

        if (previous) {
            models.replace(*previous, {trailer.takeData(), CompressionType::None});
        } else if (models.create({trailer.takeData(), CompressionType::None}, eld::cache::FileIdAllocationPolicy::Append) != id) {
            throw cache::WriteConflict();
        }
        configs.replace(archiveFile, {std::move(candidate), reader.wrapperCompression(archiveFile)});
    };
    const auto verify = [&](const cache::Cache& cold) {
        const auto stored = cold.open(IndexId::Models).get(id);
        if (stored.decodedBytes() != payload || decode(stored) != model) {
            throw std::runtime_error("Cold native model read differs from authored model");
        }
        const auto metadata = readMetadata(reader.read(cold.open(IndexId::Config), UpdateArchiveId));
        verifyMetadata(metadata, id, stored.storedBytes());
        if (metadata.flags.data()[id] != flags) {
            throw std::runtime_error("Cold native model flags differ from original flags");
        }
        verifiedEntry = stored.entry();
    };
    try {
        cache_.editStaged(prepare, verify);
    } catch (const std::system_error&) {
        // A failed directory exchange or recovery can make cached disk identities unreliable.
        models_.clear();
        throw;
    }
    models_.insert_or_assign(id, Snapshot{std::move(resource), verifiedEntry});
    return id;
}

}
