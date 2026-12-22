#include "model/ModelOperations.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

#include "session/Validation.h"

namespace eld::forge {
namespace {
using namespace graphics::model;

struct PrimitiveGeometry {
    graphics::ModelDocument& document;
    Mesh mesh;

    Id vertex(math::Vec3 position) {
        const auto id = document.allocateId();
        mesh.vertices.push_back({id, position});
        return id;
    }

    void face(std::span<const Id> loop, Shading shading) {
        Face face{.id = document.allocateId(), .shading = shading};
        for (const auto id : loop) {
            face.corners.push_back({document.allocateId(), id, 0});
        }
        mesh.faces.push_back(std::move(face));
    }

    void face(std::initializer_list<Id> loop, Shading shading = Shading::Smooth) {
        face(std::span(loop), shading);
    }

    std::vector<Id> ring(std::uint16_t count, float x, float y, float z) {
        std::vector<Id> ring;
        for (std::size_t i = 0; i < count; ++i) {
            const auto angle = (2.0 * std::numbers::pi * i) / count;
            ring.push_back(vertex({x * static_cast<float>(std::cos(angle)), y, z * static_cast<float>(std::sin(angle))}));
        }
        return ring;
    }

    void link(const std::vector<Id>& lower, const std::vector<Id>& upper, Shading shading = Shading::Smooth) {
        for (std::size_t i = 0; i < lower.size(); ++i) {
            const auto next = (i + 1) % lower.size();
            face({lower[i], upper[i], upper[next], lower[next]}, shading);
        }
    }
};

void box(PrimitiveGeometry& geometry, const AddPrimitive& command) {
    const auto x = command.size.x * 0.5f;
    const auto z = command.size.z * 0.5f;
    const auto corners = [&](float y) {
        return std::vector<Id>{geometry.vertex({-x, y, -z}), geometry.vertex({x, y, -z}),
                               geometry.vertex({x, y, z}), geometry.vertex({-x, y, z})};
    };
    const auto ground = corners(0);
    if (command.kind == PrimitiveKind::Plane) {
        if (command.faceUp) geometry.face(ground, Shading::Flat);
        else geometry.face({ground[0], ground[3], ground[2], ground[1]}, Shading::Flat);
        return;
    }
    auto top = corners(command.size.y);
    geometry.face(ground, Shading::Flat);
    geometry.link(ground, top, Shading::Flat);
    std::ranges::reverse(top);
    geometry.face(top, Shading::Flat);
}

void roundColumn(PrimitiveGeometry& geometry, const AddPrimitive& command) {
    const auto x = command.size.x * 0.5f;
    const auto z = command.size.z * 0.5f;
    const auto ground = geometry.ring(command.segments, x, 0, z);
    geometry.face(ground, Shading::Flat);
    if (command.kind == PrimitiveKind::Cone) {
        const auto top = geometry.vertex({0, command.size.y, 0});
        for (std::size_t i = 0; i < ground.size(); ++i) {
            geometry.face({ground[i], top, ground[(i + 1) % ground.size()]});
        }
    } else {
        auto top = geometry.ring(command.segments, x, command.size.y, z);
        geometry.link(ground, top);
        std::ranges::reverse(top);
        geometry.face(top, Shading::Flat);
    }
}

void sphere(PrimitiveGeometry& geometry, const AddPrimitive& command) {
    const auto half = command.size * 0.5f;
    const auto south = geometry.vertex({0, -half.y, 0});
    std::vector<Id> previous;
    for (std::uint16_t row = 1; row < command.rings; ++row) {
        const auto angle = std::numbers::pi * (double(row) / command.rings - 0.5);
        const auto radius = static_cast<float>(std::cos(angle));
        auto ring = geometry.ring(command.segments, half.x * radius,
                                  half.y * static_cast<float>(std::sin(angle)), half.z * radius);
        if (previous.empty()) {
            for (std::size_t i = 0; i < ring.size(); ++i) {
                geometry.face({south, ring[i], ring[(i + 1) % ring.size()]});
            }
        } else {
            geometry.link(previous, ring);
        }
        previous = std::move(ring);
    }
    const auto north = geometry.vertex({0, half.y, 0});
    for (std::size_t i = 0; i < previous.size(); ++i) {
        geometry.face({previous[i], north, previous[(i + 1) % previous.size()]});
    }
}

void torus(PrimitiveGeometry& geometry, const AddPrimitive& command) {
    std::vector<std::vector<Id>> rings;
    for (std::size_t i = 0; i < command.segments; ++i) {
        auto& ring = rings.emplace_back();
        const auto u = 2 * std::numbers::pi * i / command.segments;
        for (std::size_t j = 0; j < command.rings; ++j) {
            const auto v = 2 * std::numbers::pi * j / command.rings;
            const auto radius = 0.375 + 0.125 * std::cos(v);
            ring.push_back(geometry.vertex({float(command.size.x * radius * std::cos(u)),
                float(command.size.y * 0.5 * std::sin(v)), float(command.size.z * radius * std::sin(u))}));
        }
    }
    for (std::size_t i = 0; i < rings.size(); ++i) {
        geometry.link(rings[(i + 1) % rings.size()], rings[i]);
    }
}

}

void apply(ModelDraft& draft, const AddPrimitive& command) {
    if (command.name.empty() || std::ranges::any_of(draft.document.meshes, [&](const auto& mesh) {
        return mesh.name == command.name;
    })) {
        throw ForgeError(ErrorKind::Operation, "Primitive requires a unique mesh name");
    }
    const auto& [x, y, z] = command.size;
    if (!(x > 0 && y > 0 && z > 0) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
        command.segments < 3 || command.segments > 128 || command.rings < 3 || command.rings > 128) {
        throw ForgeError(ErrorKind::Operation, "Primitive requires finite positive dimensions and 3 to 128 subdivisions");
    }
    PrimitiveGeometry geometry{draft.document, {.id = draft.document.allocateId(), .name = command.name}};
    switch (command.kind) {
    case PrimitiveKind::Cube:
    case PrimitiveKind::Plane: box(geometry, command); break;
    case PrimitiveKind::Cylinder:
    case PrimitiveKind::Cone: roundColumn(geometry, command); break;
    case PrimitiveKind::Sphere: sphere(geometry, command); break;
    case PrimitiveKind::Torus: torus(geometry, command); break;
    }
    connectFaces(draft.document, geometry.mesh);
    draft.document.nodes.push_back({
        .id = draft.document.allocateId(), .name = command.name, .mesh = geometry.mesh.id
    });
    draft.document.meshes.push_back(std::move(geometry.mesh));
}

}
