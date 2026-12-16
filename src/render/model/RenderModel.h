#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "RenderMaterial.h"
#include "RenderMesh.h"

namespace eld::render {

struct RenderModel {
    std::vector<RenderMesh> meshes;
    std::vector<RenderMaterial> materials;

    // Computed from the mesh vertices when the model is published.
    std::optional<ModelBounds> bounds;

    static std::shared_ptr<const RenderModel> create(RenderModel model);
};

}
