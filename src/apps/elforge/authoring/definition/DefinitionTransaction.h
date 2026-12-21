#pragma once

#include <cstdint>
#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include "command/CommandSequence.h"

namespace eld::elforge {

// UI-only transport envelope. Forge remains responsible for revision checks,
// execution, validation, journal recovery, undo/redo and publication.
struct DefinitionTransaction {
    std::string key;
    std::string name;
    std::uint64_t expectedRevision;
    eld::forge::DefinitionTarget target;
    enum class Operation { Replace, Undo, Redo } operation;
    std::optional<eld::forge::DefinitionDraft> value;
    // Stable across waiting frames, short enough even for 64-character draft names.
    static std::string newId() {
        static std::atomic<std::uint64_t> sequence{0};
        const auto now = std::chrono::system_clock::now().time_since_epoch().count();
        return "definition-" + std::to_string(now) + "-" + std::to_string(++sequence);
    }
    std::string id = newId();

    const char* operationName() const {
        switch (operation) {
        case Operation::Replace: return "edit";
        case Operation::Undo: return "undo";
        case Operation::Redo: return "redo";
        }
        return "edit";
    }

    std::string requestId() const {
        return id;
    }
};

}
