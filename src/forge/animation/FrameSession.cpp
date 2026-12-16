#include "FrameSession.h"

#include <stdexcept>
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

std::uint16_t FrameSession::publish(assets::animation::FrameStore& staging) {
    const auto id = writeDraft(staging);
    acceptPublished(id, staging.read(id));
    return id;
}

std::uint16_t FrameSession::commit(const cache::Cache& cache) {
    using assets::animation::FrameStore;
    std::uint16_t id = 0;
    std::shared_ptr<const assets::animation::FrameSet> verified;
    try {
        cache.editStaged([&](const cache::Cache& staged) {
            FrameStore frames(staged, FrameStore::Access::IsolatedStaging);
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
