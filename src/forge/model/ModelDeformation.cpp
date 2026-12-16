#include "ModelDeformation.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "model/TriangulateFace.h"
#include "session/Validation.h"

namespace eld::forge {
namespace {
using Id = graphics::ModelElementId;
using graphics::model_document::Mesh;

[[noreturn]] void invalid(const char* message) { throw ForgeError(ErrorKind::Operation, message); }

template<class Convert>
void deformAxis(Mesh& mesh, const std::set<Id>& vertices, std::uint8_t axis, math::Vec3 pivot,
                float amount, Convert convert) {
    if (axis > 2 || !std::isfinite(amount)) invalid("Deformation requires a valid axis and finite rate");
    for (auto id : vertices) {
        auto& point = mesh.vertices.at(id).position;
        const auto offset = point - pivot;
        std::array p{offset.x, offset.y, offset.z};
        convert(p[axis], p[(axis + 1) % 3], p[(axis + 2) % 3], amount);
        point = pivot + math::Vec3{p[0], p[1], p[2]};
    }
}
}

DeformSelection::DeformSelection(Mesh& mesh, const std::set<Id>& vertices) : mesh_(mesh), vertices_(vertices) {
    for (const auto& [id, face] : mesh.faces) {
        if (std::ranges::any_of(face.corners, [&](const auto& corner) { return vertices.contains(corner.vertex); })) {
            if (std::ranges::any_of(face.corners, [](const auto& corner) { return corner.normal.has_value(); })) {
                invalid("Deformation requires derived normals on every affected face");
            }
            faces_.insert(id);
        }
    }
}

void DeformSelection::check() const {
    for (const auto id : faces_) graphics::triangulateFace(mesh_, mesh_.faces.at(id));
}

void DeformSelection::bend(std::uint8_t axis, math::Vec3 pivot, float curvature) {
    deformAxis(mesh_, vertices_, axis, pivot, curvature, [](float& length, float& transverse, float&, float rate) {
        if (rate == 0) return;
        const double radius = 1.0 / rate;
        const double distance = radius + transverse;
        const double angle = double(length) * rate;
        if (distance * radius <= 0 || std::abs(angle) > 3.141592653589793) {
            invalid("Bend crosses the curvature axis or turns through more than half a revolution");
        }
        length = static_cast<float>(std::sin(angle) * distance);
        transverse = static_cast<float>(transverse - 2 * distance * std::pow(std::sin(angle * 0.5), 2));
    });
    check();
}

void DeformSelection::twist(std::uint8_t axis, math::Vec3 pivot, float radiansPerUnit) {
    deformAxis(mesh_, vertices_, axis, pivot, radiansPerUnit,
               [](float& length, float& u, float& v, float rate) {
        const float s = std::sin(length * rate), c = std::cos(length * rate);
        const float old = u;
        u = c * old - s * v;
        v = s * old + c * v;
    });
    check();
}

void DeformSelection::taper(std::uint8_t axis, math::Vec3 pivot, float rate) {
    deformAxis(mesh_, vertices_, axis, pivot, rate, [](float& length, float& u, float& v, float rate) {
        const float scale = 1 + length * rate;
        if (!(scale > 0 && std::isfinite(scale))) invalid("Taper crosses or collapses its axis");
        u *= scale;
        v *= scale;
    });
    check();
}

void DeformSelection::inflate(float distance) {
    if (!std::isfinite(distance)) invalid("Inflate distance must be finite");
    std::map<Id, math::Vec3> normals;
    for (const auto id : faces_) {
        const auto& face = mesh_.faces.at(id);
        const auto triangles = graphics::triangulateFace(mesh_, face);
        const auto position = [&](std::size_t corner) { return mesh_.vertices.at(face.corners[corner].vertex).position; };
        math::Vec3 normal{};
        for (const auto& t : triangles) {
            normal = normal + (position(t[1]) - position(t[0])).cross(position(t[2]) - position(t[0]));
        }
        for (const auto& corner : face.corners) normals[corner.vertex] = normals[corner.vertex] + normal;
    }
    for (const auto vertex : vertices_) {
        const auto normal = normals[vertex].normalized();
        if (normal.length() == 0) invalid("Inflate requires a stable surface normal at each target vertex");
        auto& p = mesh_.vertices.at(vertex).position;
        p = p + normal * distance;
    }
    check();
}

void DeformSelection::smooth(float amount, std::uint8_t iterations) {
    if (!(amount > 0 && amount <= 1) || iterations < 1 || iterations > 32) {
        invalid("Smooth requires an amount in (0, 1] and 1 to 32 iterations");
    }
    std::map<Id, std::set<Id>> adjacent;
    std::set<Id> pinned;
    for (const auto id : mesh_.boundaryEdges()) {
        const auto& edge = mesh_.edges.at(id);
        pinned.insert(edge.a);
        pinned.insert(edge.b);
    }
    for (const auto& [id, edge] : mesh_.edges) {
        if (edge.sharp || edge.seam) {
            pinned.insert(edge.a);
            pinned.insert(edge.b);
        }
        adjacent[edge.a].insert(edge.b);
        adjacent[edge.b].insert(edge.a);
    }
    for (std::uint8_t i = 0; i < iterations; ++i) {
        std::map<Id, math::Vec3> update;
        for (const auto id : vertices_) {
            if (pinned.contains(id) || adjacent[id].empty()) continue;
            math::Vec3 sum{};
            for (const auto neighbour : adjacent[id]) sum = sum + mesh_.vertices.at(neighbour).position;
            const auto old = mesh_.vertices.at(id).position;
            update.emplace(id, old * (1 - amount) + sum * (amount / static_cast<float>(adjacent[id].size())));
        }
        for (const auto& [id, position] : update) mesh_.vertices.at(id).position = position;
    }
    check();
}

}
