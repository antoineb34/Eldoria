#pragma once

#include "assets/model/Model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace eld::graphics {

// Native model coordinates, before NPC-wide scaling. Native Y decreases
// upwards. This is deliberately geometry-only: the cache does not encode
// anatomical attachments in NpcDefinition::modelIds.
struct ComponentBounds {
    std::array<double,3> min{},max{};

    void include(const ComponentBounds& other) {
        for (unsigned axis=0;axis<3;++axis) {
            min[axis]=std::min(min[axis],other.min[axis]);
            max[axis]=std::max(max[axis],other.max[axis]);
        }
    }
};

inline std::optional<ComponentBounds> componentBounds(const assets::model::Model& model) {
    std::optional<ComponentBounds> result;
    for (const auto& v:model.vertices) {
        const std::array<double,3> position{v.x,v.y,v.z};
        if (!std::all_of(position.begin(),position.end(),[](double x){return std::isfinite(x);}))
            return std::nullopt;
        if (!result) result=ComponentBounds{position,position};
        else result->include({position,position});
    }
    return result;
}

enum class ApproximateNpcPart { Unknown, Head, UpperBody, LowerBody, WholeBody };
inline ApproximateNpcPart approximateNpcPart(const ComponentBounds& part,const ComponentBounds& whole) {
    const double height=whole.max[1]-whole.min[1];
    if (height<=0) return ApproximateNpcPart::Unknown;
    const double top=(part.min[1]-whole.min[1])/height;
    const double bottom=(part.max[1]-whole.min[1])/height;
    if (bottom-top>=.82) return ApproximateNpcPart::WholeBody;
    // Conservative geometric hints, not anatomical claims (hair, horns, armour,
    // held items etc. can occupy the same region).
    if (top<=.20 && bottom<=.38) return ApproximateNpcPart::Head;
    if (top>=.43 && bottom>=.78) return ApproximateNpcPart::LowerBody;
    if (top<=.42 && bottom>=.35 && bottom<=.72) return ApproximateNpcPart::UpperBody;
    return ApproximateNpcPart::Unknown;
}
inline std::string_view npcPartLabel(ApproximateNpcPart part) {
    switch (part) {
        case ApproximateNpcPart::Head: return "Head";
        case ApproximateNpcPart::UpperBody: return "Torso";
        case ApproximateNpcPart::LowerBody: return "Legs";
        case ApproximateNpcPart::WholeBody: return "Full body";
        default: return "Body component";
    }
}

// Make a NEW model with source geometry mapped to the reference's native
// bounding box. Existing source vertices, model IDs and cache records never
// change. Round once to the native integer grid; preserve faces, skin groups
// and texture basis indices. Refuse mappings which would flatten an axis or
// fabricate missing thickness.
inline assets::model::Model fitNativeComponent(const assets::model::Model& source,
                                                const assets::model::Model& reference) {
    const auto from=componentBounds(source),to=componentBounds(reference);
    if (!from || !to) throw std::invalid_argument("Component fitting needs non-empty, finite models");
    std::array<double,3> scale{};
    for (unsigned axis=0;axis<3;++axis) {
        const double a=from->max[axis]-from->min[axis],b=to->max[axis]-to->min[axis];
        if ((a==0)!=(b==0))
            throw std::invalid_argument("Cannot fit a flat component to a non-flat axis (or vice versa)");
        scale[axis]=a==0?1.:b/a;
    }
    auto fitted=source;
    for (auto& v:fitted.vertices) {
        std::array<float*,3> axes{&v.x,&v.y,&v.z};
        for (unsigned axis=0;axis<3;++axis) {
            const double position=to->min[axis]+(double(*axes[axis])-from->min[axis])*scale[axis];
            const double rounded=std::round(position);
            if (!std::isfinite(rounded) || double(static_cast<float>(rounded))!=rounded)
                throw std::invalid_argument("Fitted coordinate cannot be stored in the native integer grid");
            *axes[axis]=static_cast<float>(rounded);
        }
    }
    for (auto& face:fitted.faces) face.provenance.reset();
    return fitted;
}

}
