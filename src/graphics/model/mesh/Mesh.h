#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "math/Vec2.h"
#include "math/Vec3.h"
#include "math/Vec4.h"

namespace eld::graphics::model {

// IDs are stable for the lifetime of the document and have no cache meaning.
using Id = std::uint32_t;

enum class Shading { Smooth, Flat, Unlit };

struct Vertex {
    Id id;
    math::Vec3 position;
    std::optional<std::uint8_t> nativeGroup;
};

struct Edge {
    Id id;
    Id a;
    Id b;
    bool sharp = false;
    bool seam = false;
};

struct Corner {
    Id id;
    Id vertex;
    Id edge; // Leads to the next corner, including the closing edge.
    std::optional<math::Vec2> uv;
    std::optional<math::Vec3> normal;
    std::optional<math::Vec4> color;
};

struct Face {
    Id id;
    std::vector<Corner> corners;
    std::optional<Id> material;
    Shading shading = Shading::Smooth;
    std::optional<std::uint8_t> nativePriority;
    std::optional<std::uint8_t> nativeGroup;
    std::optional<Id> textureProjection;
};

// Planar texture projections can be shared by faces and reference geometry
// outside any of those faces. Native groups can also retain unused projections.
struct TextureProjection {
    Id id;
    std::array<Id, 3> vertices;
};

struct Mesh {
    Id id;
    std::string name;
    std::vector<Vertex> vertices;
    std::vector<Edge> edges;
    std::vector<Face> faces;
    std::vector<TextureProjection> projections;
};

}
