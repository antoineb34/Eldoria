#include "RenderModel.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace eld::render {

std::shared_ptr<const RenderModel> RenderModel::create(RenderModel model) {
    model.bounds.reset();
    bool finiteGeometry = true;
    for (std::size_t meshIndex = 0; meshIndex < model.meshes.size(); ++meshIndex) {
        const auto& mesh = model.meshes[meshIndex];
        const auto fail = [meshIndex](const std::string& detail) {
            throw std::invalid_argument("Render model mesh " + std::to_string(meshIndex) + ": " + detail);
        };

        if (mesh.indices.size() % 3 != 0) {
            fail("index count must describe complete triangles");
        }
        for (const auto vertex : mesh.indices) {
            if (vertex >= mesh.vertices.size()) {
                fail("vertex index " + std::to_string(vertex) + " is outside the mesh");
            }
        }
        for (const auto& vertex : mesh.vertices) {
            const auto& point = vertex.position;
            if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
                finiteGeometry = false;
                continue;
            }
            if (!model.bounds) {
                model.bounds = ModelBounds{point, point};
            } else {
                auto& [minimum, maximum] = *model.bounds;
                minimum = {std::min(minimum.x, point.x), std::min(minimum.y, point.y), std::min(minimum.z, point.z)};
                maximum = {std::max(maximum.x, point.x), std::max(maximum.y, point.y), std::max(maximum.z, point.z)};
            }
        }
        for (std::size_t sectionIndex = 0; sectionIndex < mesh.sections.size(); ++sectionIndex) {
            const auto& section = mesh.sections[sectionIndex];
            if (section.firstIndex > mesh.indices.size() ||
                section.indexCount > mesh.indices.size() - section.firstIndex ||
                section.firstIndex % 3 != 0 || section.indexCount % 3 != 0) {
                fail("section " + std::to_string(sectionIndex) + " has an invalid triangle range");
            }
            if (section.materialIndex >= model.materials.size()) {
                fail("section " + std::to_string(sectionIndex) + " references missing material " +
                     std::to_string(section.materialIndex));
            }
        }
    }

    if (!finiteGeometry) {
        model.bounds.reset();
    }
    return std::make_shared<const RenderModel>(std::move(model));
}

}
