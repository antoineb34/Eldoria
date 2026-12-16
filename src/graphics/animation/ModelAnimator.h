#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

#include "animation/FrameSet.h"
#include "assets/model/Model.h"
#include "math/Mat4.h"
#include "model/document/Mesh.h"

namespace eld::render { class Pose; struct RenderModel; }

namespace eld::graphics {

class ModelBuilder;
class ModelDocument;
struct Animation;

struct AnimationApplyStats {
    std::size_t implicitPivots = 0;
    std::size_t explicitTransforms = 0;
    std::size_t invalidSkeletonSlots = 0;

    std::size_t translatedVertices = 0;
    std::size_t rotatedVertices = 0;
    std::size_t scaledVertices = 0;
    std::size_t alphaFaces = 0;

    std::size_t ignoredUnknownType4 = 0;
};

struct AnimatedModelFrame {
    eld::assets::model::Model mesh;
    AnimationApplyStats stats;
};

class ModelAnimator {
public:
    ModelAnimator() = default;
    ModelAnimator(std::shared_ptr<const ModelDocument> document, const ModelBuilder& builder);

    const std::shared_ptr<const render::RenderModel>& model() const { return model_; }
    std::shared_ptr<const render::Pose> pose(const Animation& animation, double milliseconds) const;

    AnimatedModelFrame apply(
        const eld::assets::model::Model& source,
        const eld::assets::animation::Frame& frame,
        std::span<const eld::assets::animation::SkeletonSlot> skeleton
    ) const;

    AnimationApplyStats applyInPlace(
        eld::assets::model::Model& mesh,
        const eld::assets::animation::Frame& frame,
        std::span<const eld::assets::animation::SkeletonSlot> skeleton
    ) const;

private:
    struct JointBinding {
        model::Id node;
        math::Mat4 fromRenderBind;
    };

    struct MeshBinding {
        model::Id node;
        math::Mat4 inverseMeshBind;
        std::vector<JointBinding> joints;
    };

    std::shared_ptr<const ModelDocument> document_;
    std::shared_ptr<const render::RenderModel> model_;
    std::vector<MeshBinding> bindings_;
};

}
