#include "animation/ModelAnimator.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>
#include <utility>

#include "animation/Animation.h"
#include "model/ModelBuilder.h"
#include "model/document/ModelDocument.h"
#include "render/scene/Pose.h"

namespace eld::graphics {
namespace {

using namespace model;

template<class T>
std::unordered_map<Id, const T*> byId(const std::vector<T>& values) {
    std::unordered_map<Id, const T*> result;
    result.reserve(values.size());
    for (const auto& value : values) {
        result.emplace(value.id, &value);
    }
    return result;
}

math::Vec4 interpolate(math::Vec4 a, math::Vec4 b, double s, double t) {
    return {static_cast<float>(a.x*s + b.x*t), static_cast<float>(a.y*s + b.y*t),
            static_cast<float>(a.z*s + b.z*t), static_cast<float>(a.w*s + b.w*t)};
}

double dot(math::Vec4 a, math::Vec4 b) {
    return double{a.x}*b.x + double{a.y}*b.y + double{a.z}*b.z + double{a.w}*b.w;
}

math::Vec4 normalized(math::Vec4 value) {
    const auto magnitude = std::sqrt(dot(value, value));
    if (!(magnitude > 0) || !std::isfinite(magnitude)) {
        throw std::invalid_argument("Animation interpolation produced an invalid quaternion");
    }
    return interpolate(value, {}, 1/magnitude, 0);
}

math::Vec4 slerp(math::Vec4 a, math::Vec4 b, double t) {
    auto alignment = dot(a, b);
    if (alignment < 0) {
        b = {-b.x, -b.y, -b.z, -b.w};
        alignment = -alignment;
    }
    if (alignment > 0.9995) {
        return normalized(interpolate(a, b, 1-t, t));
    }
    const auto angle = std::acos(std::clamp(alignment, 0.0, 1.0));
    const auto length = std::sin(angle);
    return normalized(interpolate(a, b, std::sin((1-t)*angle)/length, std::sin(t*angle)/length));
}

math::Vec4 sampleTrack(const Track& track, double seconds) {
    const auto next = std::ranges::upper_bound(track.keys, seconds, {}, &Keyframe::time);
    if (next == track.keys.begin()) {
        return next->value;
    }
    const auto& before = *(next - 1);
    if (next == track.keys.end() || track.interpolation == Interpolation::Step || seconds == before.time) {
        return before.value;
    }

    const auto interval = next->time - before.time;
    const auto t = (seconds - before.time) / interval;
    const bool rotation = track.property == TrackProperty::Rotation;
    if (track.interpolation == Interpolation::Linear) {
        return rotation ? slerp(before.value, next->value, t) : interpolate(before.value, next->value, 1-t, t);
    }

    const auto square = t*t, cube = square*t;
    const auto points = interpolate(before.value, next->value, 2*cube - 3*square + 1, -2*cube + 3*square);
    const auto tangents = interpolate(before.outTangent, next->inTangent,
                                      (cube - 2*square + t)*interval, (cube - square)*interval);
    const auto value = interpolate(points, tangents, 1, 1);
    return rotation ? normalized(value) : value;
}

void applyTrack(Transform& transform, TrackProperty property, math::Vec4 value) {
    switch (property) {
    case TrackProperty::Translation:
        transform.position = {value.x, value.y, value.z};
        break;
    case TrackProperty::Rotation:
        transform.rotation = value;
        break;
    case TrackProperty::Scale:
        transform.scale = {value.x, value.y, value.z};
        break;
    }
}

}

ModelAnimator::ModelAnimator(std::shared_ptr<const ModelDocument> document, const ModelBuilder& builder)
    : document_(std::move(document)) {
    if (!document_) {
        throw std::invalid_argument("Model animator requires an immutable model document");
    }
    model_ = builder.build(*document_);
    const auto meshes = byId(document_->meshes);
    const auto skins = byId(document_->skins);
    const auto skeletons = byId(document_->skeletons);
    const auto bind = worldTransforms(*document_);
    bindings_.reserve(model_->meshes.size());
    // ModelBuilder emits one mesh per node with faces, in document node order.
    for (const auto& node : document_->nodes) {
        if (!node.mesh || meshes.at(*node.mesh)->faces.empty()) {
            continue;
        }
        const auto inverse = math::inverseAffine(bind.at(node.id));
        if (!inverse) {
            throw std::invalid_argument("Animated mesh bind transform must be invertible");
        }
        auto& binding = bindings_.emplace_back(MeshBinding{node.id, *inverse, {}});
        if (node.skin) {
            const auto& skin = *skins.at(*node.skin);
            const auto& skeleton = *skeletons.at(skin.skeleton);
            binding.joints.reserve(skeleton.joints.size());
            for (const auto& joint : skeleton.joints) {
                binding.joints.push_back({joint.node, *inverse * joint.inverseBind});
            }
        }
    }
    if (bindings_.size() != model_->meshes.size()) {
        throw std::logic_error("Animated mesh order disagrees with ModelBuilder output");
    }
}

std::shared_ptr<const render::Pose> ModelAnimator::pose(const Animation& animation, double milliseconds) const {
    if (!animation.clip || !model_ || document_ != animation.clip->document) {
        throw std::invalid_argument("Animation clip must use the model animator's source document");
    }
    if (!std::isfinite(milliseconds)) {
        throw std::invalid_argument("Animation sample time must be finite");
    }
    const auto time = std::max(0.0, milliseconds) / 1000;
    const auto nodes = byId(document_->nodes);
    std::unordered_map<model::Id, model::Transform> local;
    for (const auto& track : animation.clip->source->tracks) {
        if (!track.keys.empty()) {
            auto& transform = local.try_emplace(track.node, nodes.at(track.node)->transform).first->second;
            applyTrack(transform, track.property, sampleTrack(track, time));
        }
    }
    const auto world = worldTransforms(*document_, local);
    std::vector<render::MeshPose> posed;
    posed.reserve(bindings_.size());
    for (const auto& binding : bindings_) {
        auto& mesh = posed.emplace_back();
        mesh.rigid = binding.inverseMeshBind * world.at(binding.node);
        mesh.palette.reserve(binding.joints.size());
        for (const auto& joint : binding.joints) {
            mesh.palette.push_back(joint.fromRenderBind * world.at(joint.node));
        }
    }
    return render::Pose::create(model_, std::move(posed));
}

}
