#include "animation/AnimationCompiler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <set>
#include <span>

#include "animation/FrameEncoder.h"

namespace eld::graphics {
namespace {

using Kind = AnimationCompileErrorKind;
using namespace model;

constexpr double TickSeconds = 0.02;
// Tolerances cover arithmetic on float-encoded keys and transforms.
constexpr double TickTolerance = 0.00001;
constexpr double CoordinateTolerance = 0.00001;
constexpr auto MaximumFrames = std::numeric_limits<std::uint8_t>::max();

[[noreturn]] void fail(Kind kind, const std::string& message) {
    throw AnimationCompileError(kind, message);
}

std::uint64_t ticks(double seconds) {
    const auto count = seconds / TickSeconds;
    const auto rounded = std::round(count);
    if (!std::isfinite(count) || rounded > double{MaximumFrames} * 65535 ||
        std::abs(count - rounded) > TickTolerance) {
        fail(Kind::Timing, "Native animation times must resolve to whole 20 ms cycles in the sequence range");
    }
    return static_cast<std::uint64_t>(rounded);
}

std::array<int, 3> translation(const math::Mat4& bind, const math::Mat4& evaluated, Id joint) {
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            if (bind.m[row][col] != evaluated.m[row][col]) {
                fail(Kind::Track, "Joint " + std::to_string(joint) + " changes its linear transform");
            }
        }
    }
    std::array<int, 3> result{};
    for (int axis = 0; axis < 3; ++axis) {
        // The established native/render conversion flips Y and preserves X and Z.
        const double delta = (double{evaluated.m[3][axis]} - bind.m[3][axis]) * (axis == 1 ? -1 : 1);
        const auto rounded = std::round(delta);
        if (!std::isfinite(delta) || rounded < -16384 || rounded > 16383 ||
            std::abs(delta - rounded) > CoordinateTolerance) {
            fail(Kind::NativeLimit, "Joint " + std::to_string(joint) + " has a fractional or out-of-range native translation");
        }
        result[axis] = static_cast<int>(rounded);
    }
    return result;
}

struct TrackKeys {
    const Node* node;
    std::vector<std::pair<std::uint64_t, math::Vec3>> values;
};

std::vector<TrackKeys> validateTracks(const ModelDocument& document, const AnimationClip& clip,
                                     const Skeleton& skeleton, std::set<std::uint64_t>& boundaries) {
    std::set<Id> targets;
    std::vector<TrackKeys> result;
    for (const auto& track : clip.tracks) {
        if (track.property != TrackProperty::Translation || track.interpolation != Interpolation::Step ||
            track.keys.empty() || !targets.insert(track.node).second ||
            std::ranges::find(skeleton.joints, track.node, &Joint::node) == skeleton.joints.end()) {
            fail(Kind::Track, "Native animation requires one nonempty stepped translation track per targeted joint");
        }
        const auto node = std::ranges::find(document.nodes, track.node, &Node::id);
        if (node->transform.affine) {
            fail(Kind::Track, "Native animation cannot replace TRS on an affine-only joint");
        }
        auto& keys = result.emplace_back(TrackKeys{&*node, {}});
        for (const auto& key : track.keys) {
            const auto time = ticks(key.time);
            if (!keys.values.empty() && time <= keys.values.back().first) {
                fail(Kind::Timing, "Two animation keys occupy the same native cycle");
            }
            keys.values.push_back({time, {key.value.x, key.value.y, key.value.z}});
            boundaries.insert(time);
        }
    }
    return result;
}

math::Vec3 sample(const TrackKeys& track, std::uint64_t time) {
    const auto next = std::ranges::upper_bound(track.values, time, {}, &std::pair<std::uint64_t, math::Vec3>::first);
    return (next == track.values.begin() ? *next : *(next - 1)).second;
}

void validateFaces(const assets::model::Model& binding, std::span<const std::array<int, 3>> offsets) {
    std::vector<std::array<int, 3>> vertexOffsets;
    vertexOffsets.reserve(binding.vertices.size());
    for (const auto& vertex : binding.vertices) {
        if (vertex.skin && *vertex.skin >= offsets.size()) {
            fail(Kind::Binding, "Native model vertex references a group outside the joint binding");
        }
        const auto delta = vertex.skin ? offsets[*vertex.skin] : std::array<int, 3>{};
        const std::array coordinates{vertex.x, vertex.y, vertex.z};
        for (std::size_t axis = 0; axis < coordinates.size(); ++axis) {
            const auto translated = double{coordinates[axis]} + delta[axis];
            if (std::abs(translated) >= 536870912.0 || static_cast<float>(translated) != translated) {
                fail(Kind::NativeLimit, "Animated vertex position cannot be represented exactly");
            }
        }
        vertexOffsets.push_back(delta);
    }
    const auto offset = [&](std::uint32_t vertex) { return vertexOffsets[vertex]; };
    for (const auto& face : binding.faces) {
        const auto first = offset(face.a);
        if (first != offset(face.b) || first != offset(face.c)) {
            fail(Kind::Track, "A native face spans separately translating groups");
        }
        if (face.textureMappingIndex) {
            const auto& mapping = binding.textureMappings[*face.textureMappingIndex];
            if (first != offset(mapping.originVertex) || first != offset(mapping.uVertex) ||
                first != offset(mapping.vVertex)) {
                fail(Kind::Track, "A native texture basis spans separately translating groups");
            }
        }
    }
}

}

CompiledAnimation AnimationCompiler::compile(const ModelDocument& document, model::Id clipId,
                                             const assets::model::Model& binding, const ModelCompileOptions& options) const {
    try {
        document.validate();
        auto base = document;
        base.animations.clear();
        auto exact = options;
        exact.quantizePositions = false;
        if (ModelCompiler{}.compile(base, exact) != binding) {
            fail(Kind::Binding, "Native model differs from the compiled bind geometry");
        }
    } catch (const ModelCompileError& error) {
        fail(Kind::Binding, error.what());
    }
    const auto clip = std::ranges::find(document.animations, clipId, &AnimationClip::id);
    if (clip == document.animations.end() || clip->tracks.empty()) {
        fail(Kind::Track, "Native animation requires a nonempty clip");
    }
    const Node* mesh = nullptr;
    for (const auto& node : document.nodes) {
        if (node.mesh) {
            if (mesh || !node.skin) {
                fail(Kind::Binding, "Native animation requires one skinned mesh node");
            }
            mesh = &node;
        }
    }
    if (!mesh) {
        fail(Kind::Binding, "Native animation requires a skinned mesh");
    }
    const auto skin = std::ranges::find(document.skins, *mesh->skin, &Skin::id);
    const auto skeleton = std::ranges::find(document.skeletons, skin->skeleton, &Skeleton::id);
    if (skeleton->joints.empty() || skeleton->joints.size() > 255) {
        fail(Kind::NativeLimit, "Native animation supports at most 255 translation slots");
    }
    std::set<Id> uniqueJoints;
    for (const auto& joint : skeleton->joints) {
        if (!uniqueJoints.insert(joint.node).second) {
            fail(Kind::Binding, "Native animation requires distinct joint nodes");
        }
    }

    std::set<std::uint64_t> boundaries{0};
    const auto tracks = validateTracks(document, *clip, *skeleton, boundaries);
    if (clip->duration) {
        boundaries.insert(ticks(*clip->duration));
    }
    const auto end = *boundaries.rbegin();
    if (end == 0 || boundaries.size() - 1 > MaximumFrames) {
        fail(Kind::Timing, "Native animation requires a positive, representable timeline");
    }
    // Native sequences hold frames for integral durations. A change only at the
    // endpoint would need an extra cycle, which would extend the authored clip.
    for (const auto& track : tracks) {
        const auto before = sample(track, end - 1);
        const auto atEnd = sample(track, end);
        if (before.x != atEnd.x || before.y != atEnd.y || before.z != atEnd.z) {
            fail(Kind::Timing, "Native animation requires a complete cycle after the last changed key");
        }
    }

    CompiledAnimation result;
    for (std::size_t group = 0; group < skeleton->joints.size(); ++group) {
        result.frameSet.skeleton.slots.push_back({assets::animation::TransformType::Translate,
                                                   {static_cast<std::uint8_t>(group)}});
    }
    const auto bind = worldTransforms(document);
    std::unordered_map<Id, Transform> local;
    for (auto time = boundaries.begin(); std::next(time) != boundaries.end(); ++time) {
        const auto cycles = *std::next(time) - *time;
        if (cycles > std::numeric_limits<std::uint16_t>::max()) {
            fail(Kind::Timing, "Native sequence frame duration exceeds its 16-bit range");
        }
        for (const auto& track : tracks) {
            auto transform = track.node->transform;
            transform.position = sample(track, *time);
            local.insert_or_assign(track.node->id, transform);
        }
        const auto evaluated = worldTransforms(document, local);
        assets::animation::Frame frame{
            .id = static_cast<std::uint16_t>(result.frameSet.frames.size()),
            .delay = static_cast<std::uint8_t>(cycles <= 255 ? cycles : 0)
        };
        std::vector<std::array<int, 3>> offsets;
        offsets.reserve(skeleton->joints.size());
        for (std::size_t group = 0; group < skeleton->joints.size(); ++group) {
            const auto& joint = skeleton->joints[group];
            const auto delta = translation(joint.inverseBind * bind.at(joint.node),
                                           joint.inverseBind * evaluated.at(joint.node), joint.id);
            offsets.push_back(delta);
            const auto [x, y, z] = delta;
            if (x != 0 || y != 0 || z != 0) {
                frame.transforms.push_back({static_cast<std::uint16_t>(group), x, y, z});
            }
        }
        validateFaces(binding, offsets);
        result.frameSet.frames.push_back(std::move(frame));
        result.frameDurations.push_back(static_cast<std::uint16_t>(cycles));
    }
    try {
        assets::animation::FrameEncoder{}.encode(result.frameSet);
    } catch (const std::invalid_argument& error) {
        fail(Kind::NativeLimit, error.what());
    }
    return result;
}

}
