#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "render/model/Material.h"
#include "render/model/Mesh.h"

namespace eld::render {

struct Model {
    std::vector<Mesh> meshes;
    std::vector<Material> materials;

    // Computed from the mesh vertices when the model is published.
    std::optional<ModelBounds> bounds;

    static std::shared_ptr<const Model> create(Model model);
};

}
