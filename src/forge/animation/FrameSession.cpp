#include "FrameSession.h"

#include <stdexcept>
#include <utility>

#include "animation/FrameEncoder.h"
#include "animation/FrameStore.h"

namespace eld::forge::animation {

FrameSession::FrameSession(const assets::animation::FrameStore& store, std::uint16_t fileId)
    : fileId_(fileId), source_(store.read(fileId)), draft_(*source_) {}

void FrameSession::edit(assets::animation::FrameSet candidate) {
    assets::animation::FrameEncoder{}.encode(candidate);
    if (candidate != draft_) {
        history_.record(draft_);
        draft_ = std::move(candidate);
    }
}

std::uint16_t FrameSession::publish(assets::animation::FrameStore& staging) {
    if (fileId_) {
        staging.refresh();
        const auto current = staging.find(*fileId_);
        if (!current || *current != *source_) {
            throw std::runtime_error("Staged frame set differs from the source of the draft");
        }
        staging.update(*fileId_, draft_);
    } else {
        fileId_ = staging.create(draft_);
    }
    source_ = staging.read(*fileId_);
    history_.clear();
    return *fileId_;
}

}
