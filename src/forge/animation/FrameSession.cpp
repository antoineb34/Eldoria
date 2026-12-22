#include "FrameSession.h"

#include <algorithm>
#include <bitset>
#include <stdexcept>
#include <string>
#include <utility>

#include "animation/FrameEncoder.h"
#include "animation/FrameStore.h"
#include "command/CommandSequence.h"
#include "FrameEditing.h"
#include "session/Validation.h"

namespace eld::forge::animation {
namespace {

struct ApplyFrameCommand {
    assets::animation::FrameSet& draft;

    void operator()(const InsertSlot& command) const { insertSlot(draft, command.slot, command.value); }
    void operator()(const RemoveSlot& command) const { removeSlot(draft, command.slot); }
    void operator()(const SetTransformType& command) const { setTransformType(draft, command.slot, command.type); }
    void operator()(const AssignGroups& command) const { assignGroups(draft, command.slot, command.groups); }
    void operator()(const CreateFrame& command) const { createFrame(draft, command.id, command.delay); }
    void operator()(const DuplicateFrame& command) const { duplicateFrame(draft, command.source, command.id); }
    void operator()(const DeleteFrame& command) const { deleteFrame(draft, command.id); }
    void operator()(const SetDelay& command) const { setDelay(draft, command.id, command.delay); }
    void operator()(const CopyTransforms& command) const { copyTransforms(draft, command.source, command.target); }
    void operator()(const SetTransform& command) const { setTransform(draft, command.id, command.transform); }
    void operator()(const RemoveTransform& command) const { removeTransform(draft, command.id, command.slot); }
};

}

FrameSession::FrameSession(const assets::animation::FrameStore& store, FrameTarget target)
    : fileId_(target.fileId) {
    if (fileId_) {
        source_ = store.find(*fileId_);
        if (!source_) {
            throw ForgeError(ErrorKind::Target, "Unknown native frame set");
        }
        draft_ = *source_;
    }
}

bool FrameSession::isPublished(std::uint16_t frameId) const {
    return source_ && std::ranges::find(source_->frames, frameId, &assets::animation::Frame::id) != source_->frames.end();
}

void FrameSession::checkPublishedIds(const CommandSequence& sequence) const {
    if (!source_) return;

    // A batch may replace a frame in place. Only IDs still missing at the
    // transaction boundary would leave native sequence references dangling.
    std::bitset<65536> removed;
    for (const auto& command : sequence.commands) {
        const auto* operation = std::get_if<FrameCommand>(&command);
        if (!operation) continue;
        if (const auto* erase = std::get_if<DeleteFrame>(operation)) removed.set(erase->id);
        if (const auto* create = std::get_if<CreateFrame>(operation)) removed.reset(create->id);
        if (const auto* copy = std::get_if<DuplicateFrame>(operation)) removed.reset(copy->id);
    }
    if (removed.none()) return;
    for (const auto& frame : source_->frames) {
        if (removed.test(frame.id)) {
            throw ForgeError(ErrorKind::Operation, "Published frame " + std::to_string(frame.id) +
                " must retain its ID. Edit the frame or remove its reference from the sequence instead.");
        }
    }
}

void FrameSession::edit(assets::animation::FrameSet candidate) {
    assets::animation::FrameEncoder{}.encode(candidate);
    if (candidate != draft_) {
        history_.record(draft_);
        draft_ = std::move(candidate);
    }
}

void FrameSession::execute(const CommandSequence& sequence) {
    const auto* target = std::get_if<FrameTarget>(&sequence.target);
    if (!target || target->fileId != fileId_) {
        throw ForgeError(ErrorKind::Target, "Recipe targets a different frame set");
    }

    auto candidate = draft_;
    for (const auto& command : sequence.commands) {
        const auto* operation = std::get_if<FrameCommand>(&command);
        if (!operation) {
            throw ForgeError(ErrorKind::Recipe, "Frame recipe contains a command for another asset family");
        }
        try {
            std::visit(ApplyFrameCommand{candidate}, *operation);
        } catch (const std::invalid_argument& error) {
            throw ForgeError(ErrorKind::Operation, error.what());
        } catch (const std::out_of_range& error) {
            throw ForgeError(ErrorKind::Operation, error.what());
        }
    }
    edit(std::move(candidate));
}

std::uint16_t FrameSession::writeDraft(assets::animation::FrameStore& staging) const {
    if (fileId_) {
        staging.refresh();
        const auto current = staging.find(*fileId_);
        if (!current || *current != *source_) {
            throw ForgeError(ErrorKind::Conflict, "Staged frame set differs from the source of the draft");
        }
        staging.update(*fileId_, draft_);
        return *fileId_;
    }
    return staging.create(draft_);
}

void FrameSession::acceptPublished(std::uint16_t id, std::shared_ptr<const assets::animation::FrameSet> source) {
    fileId_ = id;
    source_ = std::move(source);
    history_.clear();
}

std::uint16_t FrameSession::commit(const cache::Cache& cache) {
    using assets::animation::FrameStore;
    std::uint16_t id = 0;
    std::shared_ptr<const assets::animation::FrameSet> verified;
    try {
        cache.editStaged([&](const cache::Cache& staged) {
            FrameStore frames(staged);
            id = writeDraft(frames);
        }, [&](const cache::Cache& cold) {
            verified = FrameStore(cold).read(id);
            if (*verified != draft_) {
                throw std::runtime_error("Published frame set differs from the draft");
            }
        });
    } catch (const ForgeError&) {
        throw;
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Publication, error.what());
    }
    acceptPublished(id, std::move(verified));
    return id;
}

}
