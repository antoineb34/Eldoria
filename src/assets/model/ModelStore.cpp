#include "model/ModelStore.h"

#include <algorithm>
#include <array>
#include <limits>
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

std::shared_ptr<const Model> ModelStore::read(ModelId id) const {
    if (auto model = find(id)) {
        return model;
    }
    throw std::out_of_range("Model ID does not exist: " + std::to_string(id));
}

std::shared_ptr<const Model> ModelStore::find(ModelId id) const {
    const std::lock_guard lock(mutex_);
    if (const auto cached = models_.find(id); cached != models_.end()) {
        return cached->second;
    }
    if (!store_.contains(id)) {
        return {};
    }
    const auto file = store_.get(id);
    try {
        auto model = std::make_shared<const Model>(ModelDecoder{}.decode(file.decodedBytes()));
        models_.emplace(id, model);
        return model;
    } catch (const ModelDecodeError& error) {
        throw ModelDecodeError(error.kind(), "Model " + std::to_string(id) + ": " + error.what());
    }
}

void ModelStore::refresh() const {
    const std::lock_guard lock(mutex_);
    models_.clear();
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
    const auto payload = ModelEncoder{}.encode(model);
    const ModelDecoder decoder;
    if (decoder.decode(payload) != model) {
        throw std::runtime_error("Encoded native model differs from the supplied model");
    }

    const std::lock_guard lock(mutex_);
    ModelId id = 0;
    const ArchiveReader reader;
    constexpr std::array changed{IndexId::Models, IndexId::Config};
    cache_.editStagingCopy(changed, [&](const eld::cache::Cache& stage) {
        auto models = stage.open(IndexId::Models);
        auto configs = stage.open(IndexId::Config);
        if (requested) {
            id = *requested;
            if (!models.contains(id)) {
                throw std::out_of_range("Cannot update an unknown model: " + std::to_string(id));
            }
        } else {
            const auto slots = models.slotCount();
            if (slots >= IdCount) {
                throw std::out_of_range("Model index has no append IDs left");
            }
            id = static_cast<ModelId>(slots);
        }

        const auto originalFile = configs.get(UpdateArchiveId);
        const auto original = reader.read(originalFile);
        auto metadata = readMetadata(original);
        const auto previousVersion = versionAt(metadata, id);
        const auto previousCrc = checksumAt(metadata, id);
        const auto previousFlags = id < metadata.flags.size() ? metadata.flags.data()[id] : 0;
        if (requested) {
            const auto stored = models.get(id);
            if (previousVersion != 0 || previousCrc != 0) {
                verifyMetadata(metadata, id, stored.storedBytes());
            }
            if (expected && decoder.decode(stored.decodedBytes()) != *expected) {
                throw eld::cache::WriteConflict();
            }
        } else if (previousVersion != 0 || previousCrc != 0 || previousFlags != 0) {
            throw std::runtime_error("Model append ID is reserved in metadata: " + std::to_string(id));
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
        if (requested) {
            models.update(id, {std::move(stored), CompressionType::None});
        } else if (models.create({std::move(stored), CompressionType::None},
                                 eld::cache::FileIdAllocationPolicy::Append) != id) {
            throw std::runtime_error("Model allocation changed during publication");
        }
        configs.update(UpdateArchiveId, {std::move(candidate), reader.wrapperCompression(originalFile)});
    }, [&](const eld::cache::Cache& cold) {
        const auto file = cold.open(IndexId::Models).get(id);
        if (file.decodedBytes() != payload || *ModelStore(cold).read(id) != model) {
            throw std::runtime_error("Cold model read differs from staged model");
        }
        const auto metadata = reader.read(cold.open(IndexId::Config), UpdateArchiveId);
        verifyMetadata(readMetadata(metadata), id, file.storedBytes());
    });
    models_.erase(id);
    return id;
}

}
