#include "model/ModelOperations.h"

#include <algorithm>
#include <cmath>
#include <limits>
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
    const auto faces = selectedFaces(mesh, selection);
    const auto coordinate = [&](GeometryId vertex, int component) {
        const auto point = points.at(vertex);
        return std::array{point.x, point.y, point.z}[(command.axis + component) % 3];
    };
    float start = 0, width = command.unitsPerTile;
    if (command.fitU) {
        // Fit once across the selection so shared corners retain the same U.
        float end = std::numeric_limits<float>::lowest();
        start = std::numeric_limits<float>::max();
        for (const auto* face : faces) {
            for (const auto& corner : face->corners) {
                const auto u = coordinate(corner.vertex, 1);
                start = std::min(start, u);
                end = std::max(end, u);
            }
        }
        width = end - start;
        if (!(width > 0) || !std::isfinite(width))
            throw ForgeError(ErrorKind::Operation, "Selection has no width on U. Choose another projection axis.");
    }
    for (auto* face : faces) {
        for (auto& corner : face->corners) {
            corner.uv = math::Vec2{(coordinate(corner.vertex, 1) - start) / width,
                                   coordinate(corner.vertex, 2) / command.unitsPerTile};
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

void apply(ModelDraft& draft, const UnwrapFaceUvs& command) {
    if (!(command.padding >= 0 && command.padding < 0.5)) {
        throw ForgeError(ErrorKind::Operation, "UV island padding must be between zero and half the tile width");
    }
    const auto& selection = selectionFor(draft, command.selection, true);
    auto& mesh = meshFor(draft, selection.mesh);
    const auto faces = selectedFaces(mesh, selection);
    const auto width = static_cast<std::size_t>(std::ceil(std::sqrt(double(faces.size()))));
    const auto tile = 1.0f / width;
    const auto interior = 1 - 2 * command.padding;
    std::unordered_map<GeometryId, math::Vec3> positions;
    for (const auto& vertex : mesh.vertices) {
        positions.emplace(vertex.id, vertex.position);
    }
    for (std::size_t i = 0; i < faces.size(); ++i) {
        auto& face = *faces[i];
        const auto origin = positions.at(face.corners.front().vertex);
        math::Vec3 normal{};
        for (const auto& triangle : graphics::triangulate(mesh, face)) {
            const auto a = positions.at(face.corners[triangle[0]].vertex);
            const auto b = positions.at(face.corners[triangle[1]].vertex);
            const auto c = positions.at(face.corners[triangle[2]].vertex);
            normal = normal + (b - a).cross(c - a);
        }
        const auto longest = std::ranges::max_element(face.corners, {}, [&](const auto& corner) {
            return (positions.at(corner.vertex) - origin).length();
        });
        const auto direction = positions.at(longest->vertex) - origin;
        const auto perpendicular = normal.normalized();
        const auto axis = (direction - perpendicular * perpendicular.dot(direction)).normalized();
        const auto other = perpendicular.cross(axis);
        if (!(other.length() > 0) || !std::isfinite(other.length())) {
            throw ForgeError(ErrorKind::Operation, "UV unwrap requires a nondegenerate face");
        }
        math::Vec2 minimum{}, maximum{};
        for (auto& corner : face.corners) {
            const auto relative = positions.at(corner.vertex) - origin;
            corner.uv = math::Vec2{relative.dot(axis), relative.dot(other)};
            minimum.x = std::min(minimum.x, corner.uv->x);
            minimum.y = std::min(minimum.y, corner.uv->y);
            maximum.x = std::max(maximum.x, corner.uv->x);
            maximum.y = std::max(maximum.y, corner.uv->y);
        }
        const auto range = std::max(maximum.x - minimum.x, maximum.y - minimum.y);
        const auto scale = tile * interior / range;
        const auto u = (float(i % width) + command.padding) * tile;
        const auto v = (float(i / width) + command.padding) * tile;
        for (auto& corner : face.corners) {
            corner.uv = math::Vec2{u + (corner.uv->x - minimum.x) * scale,
                                  v + (corner.uv->y - minimum.y) * scale};
        }
    }
}

}
