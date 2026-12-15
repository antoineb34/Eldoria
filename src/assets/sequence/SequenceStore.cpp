#include "sequence/SequenceStore.h"

#include <algorithm>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "binary/ByteReader.h"

namespace eld::sequence {

SequenceStore::SequenceStore(
    const eld::cache::Cache& cache
)
    : archive_(
          eld::archive::load(
              cache.open(Index),
              ArchiveId
          )
      ) {
}


SequenceStore::SequenceStore(
    const eld::cache::Cache& cache,
    const eld::animation::FrameStore& frames
)
    : SequenceStore(cache) {
    frames_ = &frames;
}


const SequenceData& SequenceStore::data(
    std::uint16_t id
) const {
    const auto existing =
        dataCache_.find(id);

    if (existing != dataCache_.end()) {
        return existing->second;
    }

    const auto inserted =
        dataCache_.emplace(
            id,
            loadData(id)
        );

    return inserted.first->second;
}


SequenceData SequenceStore::loadData(
    std::uint16_t id
) const {
    const eld::archive::ArchiveFile& dataFile =
        archive_.get(DataFile);

    const eld::archive::ArchiveFile& indexFile =
        archive_.get(IndexFile);

    eld::binary::ByteReader dataReader(
        dataFile.payload
    );

    eld::binary::ByteReader indexReader(
        indexFile.payload
    );

    const auto dataCount = dataReader.readU16();
    const auto indexCount = indexReader.readU16();

    if (dataCount != indexCount) {
        throw std::runtime_error(
            "sequence data/index count mismatch"
        );
    }

    if (id >= dataCount) {
        throw std::out_of_range(
            "sequence does not exist"
        );
    }

    for (
        std::uint16_t currentId = 0;
        currentId < id;
        ++currentId
    ) {
        const auto size = indexReader.readU16();

        if (!dataReader.canRead(size)) {
            throw std::runtime_error(
                "sequence asset exceeds data file"
            );
        }

        dataReader.readBytes(size);
    }

    const auto size = indexReader.readU16();

    if (!dataReader.canRead(size)) {
        throw std::runtime_error(
            "sequence asset exceeds data file"
        );
    }

    const std::vector<std::uint8_t> payload =
        dataReader.readBytes(size);

    try {
        return decoder_.decode(payload);
    }
    catch (const std::exception& error) {
        throw std::runtime_error(
            "Failed to decode sequence " +
            std::to_string(id) +
            ": " +
            error.what()
        );
    }
}


std::shared_ptr<const eld::animation::AnimationData>
SequenceStore::animation(std::uint16_t id) const {
    if (const auto found = animationCache_.find(id); found != animationCache_.end()) {
        return found->second;
    }
    if (!frames_) {
        throw std::logic_error("Sequence playback requires a frame store");
    }

    eld::animation::AnimationData animation{.data = data(id), .frames = {}};
    animation.frames.reserve(animation.data.frames.size());
    std::uint64_t end = 0;
    for (const auto& entry : animation.data.frames) {
        auto primary = frames_->findFrame(entry.primaryFrameId);
        if (!primary) {
            throw std::runtime_error("Sequence " + std::to_string(id) +
                                     " references missing primary frame " + std::to_string(entry.primaryFrameId));
        }

        std::optional<eld::animation::Frame> secondary;
        if (entry.secondaryFrameId) {
            secondary = frames_->findFrame(*entry.secondaryFrameId);
            if (!secondary) {
                throw std::runtime_error("Sequence " + std::to_string(id) +
                                         " references missing secondary frame " + std::to_string(*entry.secondaryFrameId));
            }
        }

        auto cycles = entry.duration;
        if (cycles == 0) {
            cycles = primary->frame->delay;
        }
        end += std::max<std::uint16_t>(cycles, 1) * eld::animation::ClientCycleMilliseconds;
        animation.frames.push_back({std::move(*primary), std::move(secondary), end});
    }

    auto shared = std::make_shared<const eld::animation::AnimationData>(std::move(animation));
    animationCache_.emplace(id, shared);
    return shared;
}

std::shared_ptr<const eld::animation::AnimationData>
SequenceStore::find(std::uint16_t id) const {
    return contains(id) ? animation(id) : nullptr;
}

std::vector<std::uint16_t>
SequenceStore::listIds() const {
    const std::size_t assetCount = count();

    std::vector<std::uint16_t> ids;
    ids.reserve(assetCount);

    for (
        std::size_t id = 0;
        id < assetCount;
        ++id
    ) {
        ids.push_back(
            static_cast<std::uint16_t>(id)
        );
    }

    return ids;
}


bool SequenceStore::contains(
    std::uint16_t id
) const {
    return id < count();
}


std::size_t SequenceStore::count() const {
    const eld::archive::ArchiveFile& dataFile =
        archive_.get(DataFile);

    const eld::archive::ArchiveFile& indexFile =
        archive_.get(IndexFile);

    eld::binary::ByteReader dataReader(
        dataFile.payload
    );

    eld::binary::ByteReader indexReader(
        indexFile.payload
    );

    const auto dataCount = dataReader.readU16();
    const auto indexCount = indexReader.readU16();

    if (dataCount != indexCount) {
        throw std::runtime_error(
            "sequence data/index count mismatch"
        );
    }

    return dataCount;
}

}
