#include "ModelPrimitives.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace eld::forge {
namespace {
namespace doc = graphics::model_document;
using Id = graphics::ModelElementId;

class Geometry {
public:
    Geometry(graphics::ModelDocument& document, doc::Mesh& mesh) : document_(document), mesh_(mesh) {}

    Id vertex(math::Vec3 position) {
        const auto id = document_.allocateId();
        mesh_.vertices.emplace(id, doc::Vertex{position, {}});
        return id;
    }

    void face(std::span<const Id> loop, doc::Shading shade = doc::Shading::Flat) {
        const auto id = document_.addFace(mesh_, loop);
        mesh_.faces.at(id).shading = shade;
    }

    std::vector<Id> ring(float y, float xRadius, float zRadius, unsigned count) {
        std::vector<Id> loop;
        loop.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            const auto angle = 2 * std::numbers::pi_v<float> * i / count;
            loop.push_back(vertex({xRadius * std::cos(angle), y, zRadius * std::sin(angle)}));
        }
        return loop;
    }

    void join(const std::vector<Id>& lower, const std::vector<Id>& upper) {
        for (std::size_t i = 0; i < lower.size(); ++i) {
            const auto n = (i + 1) % lower.size();
            face(std::array{lower[i], upper[i], upper[n], lower[n]}, doc::Shading::Smooth);
        }
    }

    void joinPole(const std::vector<Id>& ring, Id pole, bool top) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const auto n = (i + 1) % ring.size();
            face(top ? std::array{ring[i], pole, ring[n]} : std::array{pole, ring[i], ring[n]}, doc::Shading::Smooth);
        }
    }

private:
    graphics::ModelDocument& document_;
    doc::Mesh& mesh_;
};

void cube(Geometry& g, math::Vec3 h) {
    const std::array corners{
        g.vertex({-h.x,-h.y,-h.z}), g.vertex({h.x,-h.y,-h.z}),
        g.vertex({h.x,-h.y,h.z}), g.vertex({-h.x,-h.y,h.z}),
        g.vertex({-h.x,h.y,-h.z}), g.vertex({h.x,h.y,-h.z}),
        g.vertex({h.x,h.y,h.z}), g.vertex({-h.x,h.y,h.z})
    };
    constexpr std::array<std::array<unsigned, 4>, 6> faces{{
        {0,1,2,3}, {7,6,5,4}, {0,4,5,1}, {1,5,6,2}, {2,6,7,3}, {3,7,4,0}
    }};
    for (const auto& loop : faces) {
        g.face(std::array{corners[loop[0]], corners[loop[1]], corners[loop[2]], corners[loop[3]]});
    }
}

void sphere(Geometry& g, math::Vec3 h, unsigned segments, unsigned rings) {
    const auto bottom = g.vertex({0,-h.y,0});
    std::vector<Id> lower;
    for (unsigned i = 1; i < rings; ++i) {
        const auto angle = std::numbers::pi_v<float> * i / rings;
        auto upper = g.ring(-h.y * std::cos(angle), h.x * std::sin(angle), h.z * std::sin(angle), segments);
        if (lower.empty()) {
            g.joinPole(upper, bottom, false);
        } else {
            g.join(lower, upper);
        }
        lower = std::move(upper);
    }
    g.joinPole(lower, g.vertex({0,h.y,0}), true);
}

void torus(Geometry& g, math::Vec3 h, unsigned segments, unsigned rings, float radius) {
    // h.x/z is the outer radius. radius is the tube fraction of the outer radius.
    std::vector<std::vector<Id>> loops;
    for (unsigned i = 0; i < rings; ++i) {
        const auto angle = 2 * std::numbers::pi_v<float> * i / rings;
        const float radial = 1 - radius + radius * std::cos(angle);
        loops.push_back(g.ring(h.y * std::sin(angle), h.x * radial, h.z * radial, segments));
    }
    for (unsigned i = 0; i < rings; ++i) {
        g.join(loops[i], loops[(i + 1) % rings]);
    }
}
}

ModelCommandResult createPrimitive(graphics::ModelDocument& document, const CreatePrimitive& request) {
    const auto& s = request.size;
    if (!std::isfinite(s.x) || !std::isfinite(s.y) || !std::isfinite(s.z) ||
        s.x <= 0 || s.y <= 0 || s.z <= 0 || request.segments < 3 || request.segments > 128 ||
        request.rings < 3 || request.rings > 64 || !(request.tubeRadius > 0 && request.tubeRadius < 0.5f)) {
        throw std::invalid_argument("Invalid primitive dimensions, segments, rings or tube radius");
    }
    const auto meshId = document.allocateId(), nodeId = document.allocateId();
    auto& mesh = document.meshes[meshId];
    document.nodes.emplace(nodeId, doc::Node{.local = math::Mat4::translation(request.position), .mesh = meshId});
    Geometry g(document, mesh);
    const auto h = s * 0.5f;
    switch (request.shape) {
        case PrimitiveShape::Cube:
            cube(g, h);
            break;
        case PrimitiveShape::Plane:
            g.face(std::array{g.vertex({-h.x,0,-h.z}), g.vertex({-h.x,0,h.z}),
                              g.vertex({h.x,0,h.z}), g.vertex({h.x,0,-h.z})});
            break;
        case PrimitiveShape::Sphere:
            sphere(g, h, request.segments, request.rings);
            break;
        case PrimitiveShape::Cylinder:
        case PrimitiveShape::Cone: {
            const auto lower = g.ring(-h.y, h.x, h.z, request.segments);
            g.face(lower);
            if (request.shape == PrimitiveShape::Cone) {
                g.joinPole(lower, g.vertex({0,h.y,0}), true);
            } else {
                auto upper = g.ring(h.y, h.x, h.z, request.segments);
                g.join(lower, upper);
                std::ranges::reverse(upper);
                g.face(upper);
            }
            break;
        }
        case PrimitiveShape::Torus:
            torus(g, h, request.segments, request.rings, request.tubeRadius);
            break;
        default:
            throw std::invalid_argument("Unknown primitive shape");
    }
    document.rebuildEdges(mesh);
    return {.mesh = meshId, .node = nodeId};
}

}
