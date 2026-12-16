#pragma once

#include <optional>
#include <string>
#include <vector>

#include "math/Vec4.h"
#include "model/document/Types.h"

namespace eld::graphics::model {

enum class TrackProperty { Translation, Rotation, Scale };
enum class Interpolation { Step, Linear, Cubic };

struct Keyframe {
    double time;
    math::Vec4 value;
    math::Vec4 inTangent{};
    math::Vec4 outTangent{};
};

struct Track {
    Id node;
    TrackProperty property;
    Interpolation interpolation = Interpolation::Linear;
    std::vector<Keyframe> keys;
};

struct AnimationClip {
    Id id;
    std::string name;
    std::vector<Track> tracks;
    // Seconds. Without a declared duration the last authored key ends the clip.
    std::optional<double> duration;
};

}
