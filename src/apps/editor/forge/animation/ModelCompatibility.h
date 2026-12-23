#pragma once

#include <bitset>
#include <cstddef>
#include <string>
#include <unordered_set>
#include <utility>

#include "animation/Animation.h"
#include "assets/model/Model.h"

namespace eld::forge::animation {

struct ModelCompatibility {
    bool compatible = false;
    std::string message;
    std::size_t matchedGroups = 0;
    std::size_t requestedGroups = 0;
};

// Match the primary transforms actually played by AnimationPlayer. A pivot
// can use an absolute centre and never moves vertices on its own. Vertex and
// face skin indices are independent namespaces, even when their IDs match.
inline ModelCompatibility modelCompatibility(const assets::model::Model& model,
                                              const graphics::Animation& animation) {
    using Type = assets::animation::TransformType;
    if (animation.clip)
        return {false, "Choose a native frame set. Use the model clip player for skeletal clips."};

    std::bitset<256> vertices, faces, needVertices, needFaces;
    for (const auto& vertex : model.vertices)
        if (vertex.skin) vertices.set(*vertex.skin);
    for (const auto& face : model.faces)
        if (face.skin) faces.set(*face.skin);

    bool unknown = false;
    bool hasChannel = false;
    std::unordered_set<const assets::animation::SkeletonSlot*> seen;
    for (const auto& entry : animation.frames) {
        const auto& slots = entry.primary.skeleton().slots;
        for (const auto& transform : entry.primary.frame().transforms) {
            if (transform.slot >= slots.size())
                return {false, "A frame references a missing skeleton slot."};
            const auto& slot = slots[transform.slot];
            if (!seen.insert(&slot).second || slot.type == Type::Pivot) continue;
            if (slot.type == Type::Unknown4) {
                unknown = true;
                continue;
            }
            hasChannel = true;
            auto& requested = slot.type == Type::Alpha ? needFaces : needVertices;
            for (const auto group : slot.groups) requested.set(group);
        }
    }

    const auto requested = needVertices.count() + needFaces.count();
    const auto matched = (vertices & needVertices).count() + (faces & needFaces).count();
    if (!requested && hasChannel)
        return {false, "Assign skin groups to the active skeleton slots."};
    if (!requested && unknown)
        return {false, "Transform type 4 has no native preview. Add a supported transform."};
    if (!requested)
        return {true, "Rest pose. Add a transform to animate this model."};
    if (!matched)
        return {false, "No matching skin groups. Choose another model or adjust the skeleton groups.", 0, requested};
    auto message = std::to_string(matched) + " of " + std::to_string(requested) + " skin groups match.";
    if (matched < requested) message += " Unmatched groups have no effect.";
    if (unknown) message += " Transform type 4 is skipped.";
    return {true, std::move(message), matched, requested};
}

} // namespace eld::forge::animation
