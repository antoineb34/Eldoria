#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "animation/FrameSet.h"

namespace eld::elforge {

// Local form data only. Playback positions refer to indices, while edits and
// selection survive draft rebuilds by referring to native frame IDs.
struct FrameEditor {
    int frameId = -1;
    int newFrameId = -1;
    bool suggestFrameId = true;
    int copyFrom = -1;
    int delay = 1;
    int slot = 0;
    int transformType = 0;
    std::array<int,3> components{};
    std::array<char,1024> groups{};
    std::optional<std::uint64_t> revision;

    static std::optional<std::vector<std::uint8_t>> parseGroups(std::string_view input) {
        std::vector<std::uint8_t> result;
        constexpr auto whitespace = " \t\r\n";
        while (!input.empty()) {
            const auto begin = input.find_first_not_of(whitespace);
            if (begin == std::string_view::npos) break;
            input.remove_prefix(begin);
            const auto token = input.substr(0, input.find_first_of(whitespace));
            unsigned value{};
            const auto end = token.data() + token.size();
            const auto [ptr, ec] = std::from_chars(token.data(), end, value);
            if (ec != std::errc{} || ptr != end || value > 255 || result.size() == 255)
                return std::nullopt;
            result.push_back(static_cast<std::uint8_t>(value));
            input.remove_prefix(token.size());
        }
        return result;
    }

    static int freeId(const assets::animation::FrameSet& set, const auto& occupied) {
        std::bitset<65536> taken;
        for (const auto& frame : set.frames) taken.set(frame.id);
        for (int id = 0; id <= UINT16_MAX; ++id)
            if (!taken.test(id) && !occupied(static_cast<std::uint16_t>(id))) return id;
        return -1;
    }

    const assets::animation::FrameTransform* transform(const assets::animation::Frame& frame) const {
        const auto it = std::ranges::find(frame.transforms, slot, &assets::animation::FrameTransform::slot);
        return it == frame.transforms.end() ? nullptr : &*it;
    }

    void loadComponents(const assets::animation::FrameSet& set, const assets::animation::Frame* frame) {
        if (frame) {
            if (const auto* value = transform(*frame)) {
                components = {value->x, value->y, value->z};
                return;
            }
        }
        const auto& slots = set.skeleton.slots;
        const bool scale = std::size_t(slot) < slots.size() &&
            slots[slot].type == assets::animation::TransformType::Scale;
        components.fill(scale ? 128 : 0);
    }

    void selectSlot(const assets::animation::FrameSet& set, const assets::animation::Frame* frame, int index) {
        const auto& slots = set.skeleton.slots;
        slot = std::clamp(index, 0, std::max(0, int(slots.size()) - 1));
        std::string serialized;
        transformType = 0;
        if (!slots.empty()) {
            transformType = int(slots[slot].type);
            for (auto group : slots[slot].groups) {
                if (!serialized.empty()) serialized += ' ';
                serialized += std::to_string(group);
            }
        }
        // Maximum native group list is 255 three-digit IDs and 254 separators.
        groups.fill(0);
        std::copy_n(serialized.data(), std::min(serialized.size(),groups.size()-1), groups.begin());
        loadComponents(set, frame);
    }

    void sync(const assets::animation::FrameSet& set, const assets::animation::Frame* frame,
              std::uint64_t displayedRevision) {
        const int id = frame ? frame->id : -1;
        if (revision == displayedRevision && id == frameId) return;
        frameId = id;
        delay = frame ? frame->delay : 1;
        if (revision != displayedRevision) {
            selectSlot(set, frame, slot);
            if (std::ranges::find(set.frames, copyFrom, &assets::animation::Frame::id) == set.frames.end())
                copyFrom = -1;
            revision = displayedRevision;
        } else {
            loadComponents(set, frame);
        }
    }
};

}
