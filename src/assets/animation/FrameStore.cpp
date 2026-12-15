#include "animation/FrameStore.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace eld::animation {

FrameStore::FrameStore(const eld::cache::Cache& cache)
    : store_(cache.open(eld::cache::IndexId::Animations)) {
}

const FrameSetData& FrameStore::data(std::uint16_t fileId) const {
    return *loadSet(fileId);
}

std::shared_ptr<const FrameSetData> FrameStore::loadSet(std::uint16_t fileId) const {
    if (const auto found = sets_.find(fileId); found != sets_.end()) {
        return found->second;
    }

    const auto file = store_.get(fileId);
    try {
        auto set = std::make_shared<const FrameSetData>(decoder_.decode(file.getBytes()));
        sets_.emplace(fileId, set);
        return set;
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode animation " + std::to_string(fileId) + ": " + error.what());
    }
}

void FrameStore::indexFrames() const {
    if (frames_) {
        return;
    }

    std::map<std::uint16_t, Frame> frames;
    for (const auto fileId : listIds()) {
        const auto set = loadSet(fileId);
        for (const auto& frame : set->frames) {
            // Aliasing ownership keeps the frame and its shared skeleton alive together.
            const auto [entry, inserted] = frames.emplace(
                frame.id, Frame{std::shared_ptr<const FrameData>(set, &frame), set->skeleton});
            if (!inserted) {
                throw std::runtime_error("Duplicate animation frame " + std::to_string(frame.id));
            }
        }
    }
    frames_.emplace(std::move(frames));
}

std::optional<Frame> FrameStore::findFrame(std::uint16_t frameId) const {
    indexFrames();
    const auto found = frames_->find(frameId);
    return found == frames_->end() ? std::nullopt : std::optional{found->second};
}

std::vector<std::uint16_t> FrameStore::listIds() const {
    const auto entries = store_.list();
    std::vector<std::uint16_t> ids;
    ids.reserve(entries.size());
    for (const auto& entry : entries) {
        ids.push_back(entry.fileId);
    }
    return ids;
}

bool FrameStore::contains(std::uint16_t fileId) const {
    return store_.contains(fileId);
}

std::size_t FrameStore::count() const {
    return store_.count();
}

}
