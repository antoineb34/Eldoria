#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "math/Vec2.h"
#include "math/Vec3.h"
#include "math/Vec4.h"

namespace eld::render {

struct RenderVertex {
    eld::math::Vec3 position;
    eld::math::Vec3 normal;

    eld::math::Vec2 uv;

    eld::math::Vec4 color{
        1.0f,
        1.0f,
        1.0f,
        1.0f
    };
};

struct RenderMeshSection {
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t materialIndex = 0;

    // Generic depth offset in view-space depth units.
    // Negative values move the section slightly toward the camera.
    float depthBias = 0.0f;
};

struct ModelBounds {
    eld::math::Vec3 minimum;
    eld::math::Vec3 maximum;
};

struct SkinInfluences {
    std::array<std::uint16_t, 4> joints{};
    std::array<float, 4> weights{};
};

struct RenderMesh {
    std::vector<RenderVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<RenderMeshSection> sections;
    // Empty for a rigid mesh. A vertex with zero total weight follows the mesh transform.
    std::vector<SkinInfluences> influences;
    std::uint32_t jointCount = 0;
    // Editable document identity; absent for native cache previews.
    std::optional<std::uint32_t> sourceMeshId;
    // Triangle-to-source-face mapping, also populated for native inspection.
    std::vector<std::uint32_t> sourceFaceIds;
    std::vector<std::uint32_t> sourceVertexIds;
    struct SourceEdge { std::uint32_t id, a, b; };
    std::vector<SourceEdge> sourceEdges;
    std::optional<ModelBounds> bounds;
};

}
