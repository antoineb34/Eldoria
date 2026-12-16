#include "model/ModelOperations.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "session/Validation.h"

namespace eld::forge {
namespace {
using namespace graphics::model;

float& coordinate(math::Vec3& point, std::uint8_t axis) {
    switch (axis) {
    case 0: return point.x;
    case 1: return point.y;
    case 2: return point.z;
    default: throw ForgeError(ErrorKind::Operation, "Geometry axis must be 0, 1 or 2");
    }
}

constexpr auto Degrees = std::numbers::pi_v<float> / 180;

math::Mat4 rotation(math::Vec3 degrees) {
    return math::Mat4::rotationX(degrees.x * Degrees) * math::Mat4::rotationY(degrees.y * Degrees) *
           math::Mat4::rotationZ(degrees.z * Degrees);
}

bool reflected(math::Vec3 scale) {
    return (double(scale.x) * scale.y * scale.z) < 0;
}

struct AppliedTransform {
    math::Mat4 matrix = math::Mat4::identity();
    math::Mat4 normals = math::Mat4::identity();
    std::optional<AlignGeometry> alignment;
    bool reflection = false;
};

AppliedTransform scaleAround(math::Vec3 factors, math::Vec3 pivot) {
    if (factors.x == 0 || factors.y == 0 || factors.z == 0) {
        throw ForgeError(ErrorKind::Operation, "Zero scale is singular");
    }
    return {math::Mat4::translation(pivot * -1) * math::Mat4::scale(factors) * math::Mat4::translation(pivot),
            math::Mat4::scale({1 / factors.x, 1 / factors.y, 1 / factors.z}), {}, reflected(factors)};
}

AppliedTransform transformation(const TranslateGeometry& command) { return {math::Mat4::translation(command.offset)}; }
AppliedTransform transformation(const RotateGeometry& command) {
    const auto basis = rotation(command.degrees);
    return {math::Mat4::translation(command.pivot * -1) * basis * math::Mat4::translation(command.pivot), basis};
}
AppliedTransform transformation(const ScaleGeometry& command) { return scaleAround(command.factors, command.pivot); }
AppliedTransform transformation(const MirrorGeometry& command) {
    math::Vec3 scale{1, 1, 1}, pivot{};
    coordinate(scale, command.axis) = -1;
    coordinate(pivot, command.axis) = command.pivot;
    return scaleAround(scale, pivot);
}
AppliedTransform transformation(const AlignGeometry& command) {
    return {.alignment = command};
}

}

void reverseFace(Face& face) {
    // Keep the first corner as the loop's anchor and retain every corner ID.
    std::ranges::reverse(std::ranges::subrange(face.corners.begin() + 1, face.corners.end()));
}

void apply(ModelDraft& draft, const TransformGeometry& command) {
    const auto& selection = selectionFor(draft, command.selection);
    auto& mesh = meshFor(draft, selection.mesh);
    const auto vertices = selectedVertices(mesh, selection);
    const auto edit = std::visit([](const auto& value) { return transformation(value); }, command.transform);
    for (auto& vertex : mesh.vertices) {
        if (vertices.contains(vertex.id)) {
            if (edit.alignment) {
                coordinate(vertex.position, edit.alignment->axis) = edit.alignment->position;
            } else {
                vertex.position = edit.matrix.transformPoint(vertex.position);
            }
        }
    }
    for (auto& face : mesh.faces) {
        const auto affected = std::ranges::count_if(face.corners, [&](const auto& corner) {
            return vertices.contains(corner.vertex);
        });
        if (edit.reflection && affected != 0) {
            if (std::size_t(affected) != face.corners.size()) {
                throw ForgeError(ErrorKind::Operation, "Reflection must include every vertex of affected faces");
            }
            reverseFace(face);
        }
        for (auto& corner : face.corners) {
            if (corner.normal && vertices.contains(corner.vertex)) {
                const auto transformed = edit.normals.transformPoint(*corner.normal);
                const auto length = transformed.length();
                corner.normal = length > 0 ? transformed * (1 / length) : transformed;
            }
        }
    }
    if (edit.reflection) {
        connectFaces(draft.document, mesh);
    }
}

void apply(ModelDraft& draft, const SetNodeTransform& command) {
    auto found = std::ranges::find(draft.document.nodes, command.node, &Node::id);
    if (found == draft.document.nodes.end()) {
        throw ForgeError(ErrorKind::Selection, "Node transform references a missing node");
    }
    const auto half = command.degrees * (Degrees * 0.5f);
    const auto sx = std::sin(half.x), cx = std::cos(half.x);
    const auto sy = std::sin(half.y), cy = std::cos(half.y);
    const auto sz = std::sin(half.z), cz = std::cos(half.z);
    found->transform = {
        .position = command.position, .rotation = {sx*cy*cz - cx*sy*sz, cx*sy*cz + sx*cy*sz,
            cx*cy*sz - sx*sy*cz, cx*cy*cz + sx*sy*sz}, .scale = command.scale
    };
}

}
