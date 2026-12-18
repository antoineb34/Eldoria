#include "animation/FrameStore.h"

#include <algorithm>
#include <bitset>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "animation/FrameEncoder.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "metadata/ChecksumTable.h"
#include "metadata/FrameIndex.h"
#include "metadata/VersionTable.h"

namespace eld::assets::animation {
namespace {

using eld::binary::CompressionType;
using metadata::ChecksumTable;
using metadata::VersionTable;

constexpr std::uint16_t VersionListArchive = 5;
constexpr auto IndexMember = "anim_index";
constexpr auto Versions = "anim_version";
constexpr auto Checksums = "anim_crc";

struct FrameMetadata {
    eld::archive::Archive archive;
    metadata::FrameIndex index;
    VersionTable versions;
    ChecksumTable checksums;
    CompressionType wrapper;
};

std::optional<FrameMetadata> readMetadata(const eld::cache::Store& config, std::size_t slots) {
    if (!config.contains(VersionListArchive)) {
        return std::nullopt;
    }
    const eld::archive::ArchiveReader reader;
    auto archive = reader.read(config, VersionListArchive);
    if (!archive.contains(IndexMember) && !archive.contains(Versions) && !archive.contains(Checksums)) {
        return std::nullopt;
    }
    const auto& index = archive.get(IndexMember).payload;
    const auto& versions = archive.get(Versions).payload;
    const auto& checksums = archive.get(Checksums).payload;
    if (index.size() % 2 != 0 || index.size() > 131072 ||
        versions.size() != slots * VersionTable::Width || checksums.size() != slots * ChecksumTable::Width) {
        throw std::runtime_error("Animation index, version or CRC table has an invalid size");
    }
    const auto file = config.get(VersionListArchive);
    auto wrapper = CompressionType::None;
    try {
        reader.read(file.storedBytes());
    } catch (const eld::archive::ArchiveReadError&) {
        wrapper = file.compression();
    }
    auto frameIndex = metadata::FrameIndex(index);
    auto frameVersions = VersionTable(versions);
    auto frameChecksums = ChecksumTable(checksums);
    return FrameMetadata{std::move(archive), std::move(frameIndex), std::move(frameVersions),
                         std::move(frameChecksums), wrapper};
}

void verifyFile(const eld::cache::File& file, const FrameMetadata& metadata) {
    const auto bytes = file.storedBytes();
    const auto stored = std::span(bytes);
    const auto version = metadata.versions.get(file.id());
    const auto crc = metadata.checksums.get(file.id());
    if (file.compression() != CompressionType::Gzip || version == 0 || stored.size() < VersionTable::Width ||
        VersionTable::trailer(stored) != version ||
        ChecksumTable::compute(stored.first(stored.size() - VersionTable::Width)) != crc) {
        throw std::runtime_error("Animation version or CRC disagrees with frame set " + std::to_string(file.id()));
    }
}

}

FrameReference::FrameReference(std::shared_ptr<const FrameSet> owner, std::size_t index)
    : owner_(std::move(owner)), index_(index) {}

FrameReference FrameReference::at(std::shared_ptr<const FrameSet> set, std::size_t index) {
    if (!set || index >= set->frames.size()) {
        throw std::out_of_range("Frame index is outside its frame set");
    }
    return FrameReference(std::move(set), index);
}

std::optional<FrameReference> FrameReference::find(std::shared_ptr<const FrameSet> set, std::uint16_t frameId) {
    if (!set) {
        return std::nullopt;
    }
    const auto frame = std::ranges::find(set->frames, frameId, &Frame::id);
    if (frame == set->frames.end()) {
        return std::nullopt;
    }
    const auto index = static_cast<std::size_t>(frame - set->frames.begin());
    return FrameReference(std::move(set), index);
}

FrameStore::FrameStore(const eld::cache::Cache& cache)
    : cache_(cache), files_(cache.open(eld::cache::IndexId::Animations)),
      config_(cache.open(eld::cache::IndexId::Config)) {}

std::shared_ptr<const FrameSet> FrameStore::readLocked(std::uint16_t fileId) const {
    if (const auto found = sets_.find(fileId); found != sets_.end()) {
        return found->second;
    }
    const auto file = files_.get(fileId);
    try {
        auto set = std::make_shared<const FrameSet>(decoder_.decode(file.decodedBytes()));
        sets_.emplace(fileId, set);
        return set;
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode frame set " + std::to_string(fileId) + ": " + error.what());
    }
}

std::shared_ptr<const FrameSet> FrameStore::read(std::uint16_t fileId) const {
    const std::lock_guard lock(mutex_);
    return readLocked(fileId);
}

std::shared_ptr<const FrameSet> FrameStore::find(std::uint16_t fileId) const {
    const std::lock_guard lock(mutex_);
    return files_.contains(fileId) ? readLocked(fileId) : nullptr;
}

std::vector<std::uint16_t> FrameStore::listIds() const {
    const std::lock_guard lock(mutex_);
    const auto entries = files_.list();
    std::vector<std::uint16_t> ids;
    ids.reserve(entries.size());
    for (const auto& entry : entries) {
        ids.push_back(entry.fileId);
    }
    return ids;
}

bool FrameStore::contains(std::uint16_t fileId) const {
    const std::lock_guard lock(mutex_);
    return files_.contains(fileId);
}

std::size_t FrameStore::count() const {
    const std::lock_guard lock(mutex_);
    return files_.count();
}

const std::unordered_map<std::uint16_t, FrameStore::FrameLocation>& FrameStore::indexLocked() const {
    if (!frames_) {
        std::unordered_map<std::uint16_t, FrameLocation> index;
        for (const auto& entry : files_.list()) {
            const auto set = readLocked(entry.fileId);
            for (std::size_t i = 0; i < set->frames.size(); ++i) {
                const auto id = set->frames[i].id;
                if (!index.emplace(id, FrameLocation{entry.fileId, i}).second) {
                    throw std::runtime_error("Duplicate global animation frame ID " + std::to_string(id));
                }
            }
        }
        frames_.emplace(std::move(index));
    }
    return *frames_;
}

std::optional<FrameReference> FrameStore::findFrame(std::uint16_t frameId) const {
    const std::lock_guard lock(mutex_);
    const auto& index = indexLocked();
    const auto found = index.find(frameId);
    if (found == index.end()) {
        return std::nullopt;
    }
    return FrameReference(readLocked(found->second.fileId), found->second.index);
}

std::optional<std::uint16_t>
FrameStore::owningFrameSet(std::uint16_t frameId) const {
    const std::lock_guard lock(mutex_);
    const auto& index = indexLocked();
    const auto found = index.find(frameId);

    if (found == index.end())
        return std::nullopt;

    return found->second.fileId;
}

void FrameStore::clearLocked() {
    ++revision_;
    frames_.reset();
    sets_.clear();
}

void FrameStore::refresh() {
    const std::lock_guard lock(mutex_);
    clearLocked();
}

std::uint64_t FrameStore::revision() const {
    const std::lock_guard lock(mutex_);
    return revision_;
}

std::uint16_t FrameStore::create(const FrameSet& frameSet) {
    const std::lock_guard lock(mutex_);
    return publishLocked(std::nullopt, frameSet);
}

CreatedFrameSet FrameStore::createAllocatingIds(const FrameSet& provisional) {
    const std::lock_guard lock(mutex_);
    cache_.requireStagedWrite();
    // Validate the draft before replacing any provisional identities.
    FrameEncoder{}.encode(provisional);
    const auto& existing = indexLocked();
    auto candidate = provisional;
    CreatedFrameSet result{};
    result.frameIds.reserve(candidate.frames.size());
    constexpr auto MaximumId = std::numeric_limits<std::uint16_t>::max();
    std::uint32_t next = 0;
    for (auto& frame : candidate.frames) {
        while (next <= MaximumId && existing.contains(static_cast<std::uint16_t>(next))) {
            ++next;
        }
        if (next > MaximumId) {
            throw std::length_error("No global animation frame IDs remain");
        }
        frame.id = static_cast<std::uint16_t>(next++);
        result.frameIds.push_back(frame.id);
    }
    result.fileId = publishLocked(std::nullopt, candidate);
    return result;
}

void FrameStore::update(std::uint16_t fileId, const FrameSet& frameSet) {
    const std::lock_guard lock(mutex_);
    publishLocked(fileId, frameSet);
}

std::uint16_t FrameStore::publishLocked(std::optional<std::uint16_t> fileId, const FrameSet& frameSet) {
    cache_.requireStagedWrite();
    auto bytes = FrameEncoder{}.encode(frameSet);
    if (decoder_.decode(bytes) != frameSet) {
        throw std::runtime_error("Encoded frame set differs from its draft");
    }

    const auto& index = indexLocked();
    std::bitset<65536> ids;
    for (const auto& frame : frameSet.frames) {
        const auto existing = index.find(frame.id);
        if (existing != index.end() && (!fileId || existing->second.fileId != *fileId)) {
            throw std::invalid_argument("Global animation frame ID already exists: " + std::to_string(frame.id));
        }
        ids.set(frame.id);
    }
    auto compression = CompressionType::Gzip;
    if (fileId) {
        for (const auto& frame : readLocked(*fileId)->frames) {
            if (!ids.test(frame.id)) {
                throw std::invalid_argument("Update would remove published animation frame " + std::to_string(frame.id));
            }
        }
        compression = files_.get(*fileId).compression();
    }

    const auto slots = files_.slotCount();
    const auto target = fileId ? std::size_t{*fileId} : slots;
    constexpr auto MaximumId = std::numeric_limits<std::uint16_t>::max();
    if (target > MaximumId) {
        throw std::length_error("No animation cache file IDs remain");
    }
    auto metadata = readMetadata(config_, slots);
    std::vector<std::uint8_t> archiveBytes;
    if (metadata) {
        if (target == MaximumId) {
            throw std::length_error("Animation index cannot encode another one-based file ID");
        }
        // Confirm the staged cache uses the measured format before editing it.
        std::size_t indexed = 0;
        for (std::size_t id = 0; id < metadata->index.count(); ++id) {
            const auto frame = static_cast<std::uint16_t>(id);
            const auto found = index.find(frame);
            const auto file = metadata->index.find(frame);
            if (found != index.end()) {
                if (file != found->second.fileId) {
                    throw std::runtime_error("Animation index disagrees with global frame " + std::to_string(id));
                }
                ++indexed;
            } else if (file) {
                throw std::runtime_error("Animation index references a missing global frame " + std::to_string(id));
            }
        }
        if (indexed != index.size()) {
            throw std::runtime_error("Animation index omits a published frame");
        }
        if (fileId) {
            verifyFile(files_.get(*fileId), *metadata);
        }

        const auto targetId = static_cast<std::uint16_t>(target);
        const auto version = VersionTable::next(fileId ? metadata->versions.get(targetId) : 0);
        auto stored = eld::binary::compress(bytes, CompressionType::Gzip);
        const auto crc = ChecksumTable::compute(stored);
        VersionTable::appendTrailer(stored, version);
        bytes = std::move(stored);
        compression = CompressionType::None;

        metadata->versions.set(targetId, version);
        metadata->checksums.set(targetId, crc);
        for (const auto& frame : frameSet.frames) {
            metadata->index.set(frame.id, targetId);
        }
        eld::archive::ArchiveWriter writer(metadata->archive);
        writer.replace(metadata->archive.get(IndexMember).id, metadata->index.bytes());
        writer.replace(metadata->archive.get(Versions).id, metadata->versions.bytes());
        writer.replace(metadata->archive.get(Checksums).id, metadata->checksums.bytes());
        archiveBytes = writer.serializePreservingMembers(
            metadata->archive, eld::archive::ArchiveReplacementCompression::Preserve);
        const auto candidate = eld::archive::ArchiveReader{}.read(archiveBytes);
        if (candidate.get(IndexMember).payload != metadata->index.bytes() ||
            candidate.get(Versions).payload != metadata->versions.bytes() ||
            candidate.get(Checksums).payload != metadata->checksums.bytes()) {
            throw std::runtime_error("Encoded animation metadata differs from the candidate");
        }
    }

    clearLocked();
    std::uint16_t saved;
    if (fileId) {
        files_.update(*fileId, {std::move(bytes), compression});
        saved = *fileId;
    } else {
        saved = files_.create({std::move(bytes), compression}, eld::cache::FileIdAllocationPolicy::Append);
    }
    if (saved != target) {
        throw std::runtime_error("Isolated cache allocation changed during frame publication");
    }
    if (metadata) {
        config_.update(VersionListArchive, {std::move(archiveBytes), metadata->wrapper});
        const auto cold = readMetadata(config_, files_.slotCount());
        if (!cold || cold->index.bytes() != metadata->index.bytes() ||
            cold->versions.bytes() != metadata->versions.bytes() || cold->checksums.bytes() != metadata->checksums.bytes()) {
            throw std::runtime_error("Published animation metadata differs from the candidate");
        }
        verifyFile(files_.get(saved), *cold);
    }
    if (decoder_.decode(files_.get(saved).decodedBytes()) != frameSet) {
        throw std::runtime_error("Published frame set differs from its validated draft");
    }
    return saved;
}

}
