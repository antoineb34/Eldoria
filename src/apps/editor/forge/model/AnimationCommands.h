#pragma once

#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "graphics/model/document/AnimationClip.h"
#include "graphics/model/document/Node.h"

namespace eld::forge {

using GeometryId = graphics::model::Id;
using NamedGeometry = std::variant<GeometryId, std::string>;

struct CreateSkeleton { std::string name; };
struct AddJoint {
    NamedGeometry skeleton;
    std::string name;
    std::optional<NamedGeometry> parent;
    graphics::model::Transform bind;
};
struct RemoveJoint { NamedGeometry skeleton; NamedGeometry joint; };
struct ReparentJoint { NamedGeometry skeleton; NamedGeometry joint; std::optional<NamedGeometry> parent; };
struct SetBindTransform { NamedGeometry skeleton; NamedGeometry joint; graphics::model::Transform bind; };
struct BindSkin { NamedGeometry node; NamedGeometry skeleton; };
struct JointWeight { NamedGeometry joint; double weight; };
struct AssignWeights {
    NamedGeometry node;
    NamedGeometry vertexOrSelection;
    std::vector<JointWeight> weights;
};

struct CreateClip { std::string name; };
struct DuplicateClip { NamedGeometry clip; std::string name; };
struct SetClipDuration { NamedGeometry clip; std::optional<double> seconds; };
struct TrackTarget {
    NamedGeometry clip;
    NamedGeometry node;
    graphics::model::TrackProperty property;
};
struct AddTrack { TrackTarget target; graphics::model::Interpolation interpolation; };
struct RemoveTrack { TrackTarget target; };
struct SetInterpolation { TrackTarget target; graphics::model::Interpolation interpolation; };
struct AddKeyframe { TrackTarget target; graphics::model::Keyframe key; };
struct RemoveKeyframe { TrackTarget target; double seconds; };
struct MoveKeyframe { TrackTarget target; double fromSeconds; double toSeconds; };
struct SetKeyframeValue { TrackTarget target; graphics::model::Keyframe key; };

using AnimationCommand = std::variant<CreateSkeleton, AddJoint, RemoveJoint, ReparentJoint, SetBindTransform,
    BindSkin, AssignWeights, CreateClip, DuplicateClip, SetClipDuration, AddTrack, RemoveTrack,
    SetInterpolation, AddKeyframe, RemoveKeyframe, MoveKeyframe, SetKeyframeValue>;

}
