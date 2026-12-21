#pragma once

#include "binary/BinaryLayout.h"
#include <algorithm>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace eld::elforge {

// Compare corresponding native records, not raw offsets. An inserted opcode
// must not make every following unchanged opcode appear modified.
struct BinaryLayoutDiff {
    std::vector<bool> original;
    std::vector<bool> draft;
    bool comparable = false;
};

inline BinaryLayoutDiff compareBinaryLayouts(
    std::span<const std::uint8_t> original, const eld::binary::BinaryLayout& before,
    std::span<const std::uint8_t> draft, const eld::binary::BinaryLayout& after) {
    BinaryLayoutDiff result{{}, {}, before.covers(original.size()) && after.covers(draft.size())};
    if (!result.comparable) return result;
    result.original.resize(original.size());
    result.draft.resize(draft.size());
    using Section = eld::binary::BinarySection;
    std::map<std::string, std::vector<const Section*>> left, right;
    for (const auto& section : before.sections()) left[section.name].push_back(&section);
    for (const auto& section : after.sections()) right[section.name].push_back(&section);
    for (const auto& [name, sections] : left) {
        const auto found = right.find(name);
        for (std::size_t i=0; i<sections.size(); ++i) {
            const auto& a = *sections[i];
            if (found == right.end() || i >= found->second.size()) {
                std::fill_n(result.original.begin()+a.offset,a.size,true);
                continue;
            }
            const auto& b = *found->second[i];
            if (a.size != b.size) {
                std::fill_n(result.original.begin()+a.offset,a.size,true);
                std::fill_n(result.draft.begin()+b.offset,b.size,true);
            } else for (std::size_t n=0; n<a.size; ++n) {
                const bool changed = original[a.offset+n] != draft[b.offset+n];
                result.original[a.offset+n] = changed;
                result.draft[b.offset+n] = changed;
            }
        }
    }
    for (const auto& [name, sections] : right) {
        const auto found = left.find(name);
        const auto previous = found == left.end() ? 0u : found->second.size();
        for (std::size_t i=previous; i<sections.size(); ++i)
            std::fill_n(result.draft.begin()+sections[i]->offset,sections[i]->size,true);
    }
    return result;
}

}
