#pragma once

#include <cstdint>
#include <memory>
#include <optional>

#include "FrameCommand.h"
#include "session/History.h"

namespace eld::assets::animation { class FrameStore; }
namespace eld::cache { class Cache; }
namespace eld::forge { struct CommandSequence; class PublicationPlan; }

namespace eld::forge::animation {

class FrameSession {
public:
    FrameSession() = default;
    FrameSession(const assets::animation::FrameStore& store, FrameTarget target);

    const assets::animation::FrameSet& draft() const { return draft_; }
    bool isPublished(std::uint16_t frameId) const;
    // Preflight new live transactions without changing recovery of older journals.
    void checkPublishedIds(const CommandSequence& sequence) const;
    void edit(assets::animation::FrameSet candidate);
    void execute(const CommandSequence& sequence);
    bool undo() { return history_.undo(draft_); }
    bool redo() { return history_.redo(draft_); }
    std::uint16_t commit(const cache::Cache& cache);

private:
    friend class eld::forge::PublicationPlan;
    std::uint16_t writeDraft(assets::animation::FrameStore& staging) const;
    void acceptPublished(std::uint16_t id, std::shared_ptr<const assets::animation::FrameSet> source);

    std::optional<std::uint16_t> fileId_;
    std::shared_ptr<const assets::animation::FrameSet> source_;
    assets::animation::FrameSet draft_;
    History<assets::animation::FrameSet> history_;
};

}
