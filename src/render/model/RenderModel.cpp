#include "RenderModel.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace eld::render {
namespace {

void include(std::optional<ModelBounds>& bounds, const eld::math::Vec3& point) {
    if (!bounds) {
        bounds = ModelBounds{point, point};
        return;
    }
    auto& [minimum, maximum] = *bounds;
    minimum = {std::min(minimum.x, point.x), std::min(minimum.y, point.y), std::min(minimum.z, point.z)};
    maximum = {std::max(maximum.x, point.x), std::max(maximum.y, point.y), std::max(maximum.z, point.z)};
}

}

std::shared_ptr<const RenderModel> RenderModel::create(RenderModel model) {
    model.bounds.reset();
    bool finiteGeometry = true;
    for (std::size_t meshIndex = 0; meshIndex < model.meshes.size(); ++meshIndex) {
        auto& mesh = model.meshes[meshIndex];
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
        if (mesh.jointCount > 65536 ||
            (mesh.jointCount ? mesh.influences.size() != mesh.vertices.size() : !mesh.influences.empty())) {
            fail("skin attributes do not match the mesh or joint count");
        }
        for (const auto& influences : mesh.influences) {
            float total = 0;
            for (std::size_t index = 0; index < influences.weights.size(); ++index) {
                const auto weight = influences.weights[index];
                if (!std::isfinite(weight) || weight < 0 || weight > 1 || influences.joints[index] >= mesh.jointCount) {
                    fail("skin influence has an invalid joint or weight");
                }
                total += weight;
            }
            if (total != 0 && std::abs(total - 1.0f) > 0.0001f) {
                fail("skin influence weights must sum to one or zero");
            }
        }
        mesh.bounds.reset();
        bool finiteMesh = true;
        for (const auto& vertex : mesh.vertices) {
            const auto& point = vertex.position;
            if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
                finiteMesh = false;
                break;
            }
            include(mesh.bounds, point);
        }
        if (!finiteMesh) {
            if (mesh.jointCount) {
                fail("skinned vertices must have finite positions");
            }
            mesh.bounds.reset();
            finiteGeometry = false;
        } else if (mesh.bounds) {
            include(model.bounds, mesh.bounds->minimum);
            include(model.bounds, mesh.bounds->maximum);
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
