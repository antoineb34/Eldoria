#include "model/ModelOperations.h"

#include <cmath>
#include <numbers>
#include <unordered_map>

#include "session/Validation.h"

namespace eld::forge {

void apply(ModelDraft& draft, const ProjectFaceUvs& command) {
    if (command.axis > 2 || !(command.unitsPerTile > 0) || !std::isfinite(command.unitsPerTile)) {
        throw ForgeError(ErrorKind::Operation, "UV projection requires a valid axis and positive tile scale");
    }
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    std::unordered_map<GeometryId, math::Vec3> points;
    for (const auto& vertex : mesh.vertices) {
        points.emplace(vertex.id, vertex.position);
    }
    for (auto* face : selectedFaces(mesh, selection)) {
        for (auto& corner : face->corners) {
            const auto point = points.at(corner.vertex);
            const std::array axes{point.x, point.y, point.z};
            corner.uv = math::Vec2{axes[(command.axis + 1) % 3] / command.unitsPerTile,
                                   axes[(command.axis + 2) % 3] / command.unitsPerTile};
        }
    }
}

void apply(ModelDraft& draft, const TransformFaceUvs& command) {
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    const auto radians = command.degrees * (std::numbers::pi_v<float> / 180);
    const auto sin = std::sin(radians), cos = std::cos(radians);
    for (auto* face : selectedFaces(mesh, selection)) {
        for (auto& corner : face->corners) {
            if (!corner.uv) {
                throw ForgeError(ErrorKind::Operation, "UV transform requires UVs on every selected corner");
            }
            const auto x = corner.uv->x * command.scale.x;
            const auto y = corner.uv->y * command.scale.y;
            corner.uv = math::Vec2{x*cos - y*sin + command.offset.x, x*sin + y*cos + command.offset.y};
        }
    }
}

}
