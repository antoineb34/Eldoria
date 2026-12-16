#include "FrameEditing.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

#include "animation/FrameEncoder.h"

namespace eld::forge::animation {
namespace {

using namespace eld::assets::animation;

auto findFrame(FrameSet& draft, std::uint16_t id) {
    const auto frame = std::ranges::find(draft.frames, id, &Frame::id);
    if (frame == draft.frames.end()) {
        throw std::out_of_range("No native frame " + std::to_string(id) + " in the draft");
    }
    return frame;
}

void apply(FrameSet& draft, const auto& operation) {
    auto candidate = draft;
    operation(candidate);
    FrameEncoder{}.encode(candidate);
    draft = std::move(candidate);
}

}

void insertSlot(FrameSet& draft, std::size_t slot, SkeletonSlot value) {
    apply(draft, [&](FrameSet& candidate) {
        auto& slots = candidate.skeleton.slots;
        if (slot > slots.size() || slots.size() == 255) {
            throw std::out_of_range("Native skeleton slot cannot be inserted");
        }
        slots.insert(slots.begin() + static_cast<std::ptrdiff_t>(slot), std::move(value));
        for (auto& frame : candidate.frames) {
            for (auto& transform : frame.transforms) {
                if (transform.slot >= slot) {
                    ++transform.slot;
                }
            }
        }
    });
}

void removeSlot(FrameSet& draft, std::size_t slot) {
    apply(draft, [&](FrameSet& candidate) {
        auto& slots = candidate.skeleton.slots;
        if (slot >= slots.size()) {
            throw std::out_of_range("Native skeleton slot does not exist");
        }
        slots.erase(slots.begin() + static_cast<std::ptrdiff_t>(slot));
        for (auto& frame : candidate.frames) {
            std::erase_if(frame.transforms, [slot](const auto& transform) { return transform.slot == slot; });
            for (auto& transform : frame.transforms) {
                if (transform.slot > slot) {
                    --transform.slot;
                }
            }
        }
    });
}

void setTransformType(FrameSet& draft, std::size_t slot, TransformType type) {
    apply(draft, [&](FrameSet& candidate) { candidate.skeleton.slots.at(slot).type = type; });
}

void assignGroups(FrameSet& draft, std::size_t slot, std::span<const std::uint8_t> groups) {
    apply(draft, [&](FrameSet& candidate) {
        candidate.skeleton.slots.at(slot).groups.assign(groups.begin(), groups.end());
    });
}

std::uint16_t createFrame(FrameSet& draft, std::uint16_t id, std::uint8_t delay) {
    apply(draft, [&](FrameSet& candidate) { candidate.frames.push_back({id, delay, {}}); });
    return id;
}

std::uint16_t duplicateFrame(FrameSet& draft, std::uint16_t source, std::uint16_t id) {
    apply(draft, [&](FrameSet& candidate) {
        auto frame = *findFrame(candidate, source);
        frame.id = id;
        candidate.frames.push_back(std::move(frame));
    });
    return id;
}

void deleteFrame(FrameSet& draft, std::uint16_t id) {
    draft.frames.erase(findFrame(draft, id));
}

void setDelay(FrameSet& draft, std::uint16_t id, std::uint8_t delay) {
    findFrame(draft, id)->delay = delay;
}

void copyTransforms(FrameSet& draft, std::uint16_t source, std::uint16_t target) {
    apply(draft, [&](FrameSet& candidate) {
        findFrame(candidate, target)->transforms = findFrame(candidate, source)->transforms;
    });
}

void setTransform(FrameSet& draft, std::uint16_t id, FrameTransform transform) {
    apply(draft, [&](FrameSet& candidate) {
        auto& transforms = findFrame(candidate, id)->transforms;
        const auto pos = std::ranges::lower_bound(transforms, transform.slot, {}, &FrameTransform::slot);
        if (pos != transforms.end() && pos->slot == transform.slot) {
            *pos = transform;
        } else {
            transforms.insert(pos, transform);
        }
    });
}

void removeTransform(FrameSet& draft, std::uint16_t id, std::uint16_t slot) {
    auto& transforms = findFrame(draft, id)->transforms;
    const auto transform = std::ranges::find(transforms, slot, &FrameTransform::slot);
    if (transform == transforms.end()) {
        throw std::out_of_range("No transform at slot " + std::to_string(slot));
    }
    transforms.erase(transform);
}

}
