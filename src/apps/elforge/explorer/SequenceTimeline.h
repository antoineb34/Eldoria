#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "definition/sequence/SequenceDefinition.h"

namespace eld::assets::animation { class FrameStore; struct FrameSet; }

namespace eld::elforge {

// Row identity is positional. The same native frame can appear several times,
// each with its own secondary reference and cycle override.
struct SequenceTimeline {
    using Definition = sequence::SequenceDefinition;
    std::string identity;
    std::size_t row = 0;
    int primary = 0;
    int secondary = -1;
    int cycles = 0;
    int loopLength = 0;
    std::optional<std::uint16_t> sourceFile;

    void load(const Definition& value, std::size_t index) {
        row = value.frames.empty() ? 0 : std::min(index,value.frames.size()-1);
        const auto frame = value.frames.empty() ? sequence::SequenceFrameReference{} : value.frames[row];
        primary = frame.primaryFrameId;
        secondary = frame.secondaryFrameId ? int(*frame.secondaryFrameId) : -1;
        cycles = frame.duration;
        loopLength = value.frameStep.value_or(0);
    }

    bool validRow() const {
        return primary >= 0 && primary <= UINT16_MAX && secondary >= -1 && secondary < UINT16_MAX &&
               cycles >= 0 && cycles <= UINT16_MAX;
    }

    enum class Edit { Insert, Replace, Earlier, Later, Remove, Loop };

    std::optional<Definition> edit(const Definition& value, Edit action) {
        auto next = value;
        auto& rows = next.frames;
        if (action == Edit::Loop) {
            if (loopLength < 0 || std::size_t(loopLength) > rows.size()) return {};
            next.frameStep = loopLength ? std::optional<std::uint16_t>(loopLength) : std::nullopt;
            return next;
        }
        if (row >= rows.size() && !(action == Edit::Insert && rows.empty())) return {};
        if (action == Edit::Insert || action == Edit::Replace) {
            if (!validRow()) return {};
            sequence::SequenceFrameReference entry{static_cast<std::uint16_t>(primary),std::nullopt,
                                                   static_cast<std::uint16_t>(cycles)};
            if (secondary >= 0) entry.secondaryFrameId = static_cast<std::uint16_t>(secondary);
            if (action == Edit::Insert) {
                if (rows.size() >= UINT8_MAX) return {};
                row = rows.empty() ? 0 : row+1;
                rows.insert(rows.begin()+row,entry);
            } else rows[row] = entry;
        } else if (action == Edit::Remove) {
            rows.erase(rows.begin()+row);
            if (rows.empty()) next.frameStep.reset();
            else if (next.frameStep && *next.frameStep > rows.size())
                next.frameStep = static_cast<std::uint16_t>(rows.size());
        } else {
            if (action == Edit::Earlier && row == 0) return {};
            if (action == Edit::Later && row+1 >= rows.size()) return {};
            const auto destination = action == Edit::Earlier ? row-1 : row+1;
            std::swap(rows[row],rows[destination]);
            row = destination;
        }
        load(next,row);
        return next;
    }

    std::optional<Definition> render(const Definition& value, std::string_view revision,
        const assets::animation::FrameStore& store, const assets::animation::FrameSet* overlay,
        bool enabled, std::optional<std::size_t>& seek);
};

}
