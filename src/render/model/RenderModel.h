#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "math/Vec2.h"
#include "math/Vec3.h"
#include "math/Vec4.h"
#include "texture/Sampler.h"
#include "texture/Texture.h"

namespace eld::render {

enum class AlphaMode : std::uint8_t {
    Opaque,
    Masked,
    Blended
};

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

enum class MaterialSurface : std::uint8_t {
    Default,
    Water
};

struct RenderMaterial {
    eld::math::Vec4 baseColor{
        1.0f,
        1.0f,
        1.0f,
        1.0f
    };

    std::shared_ptr<const Texture> texture;
    Sampler sampler;

    AlphaMode alphaMode =
        AlphaMode::Opaque;

    bool doubleSided = false;

    // Lighting is already baked into vertex colors.
    bool unlit = false;
    MaterialSurface surface = MaterialSurface::Default;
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
    std::optional<ModelBounds> bounds;
};

struct RenderModel {
    std::vector<RenderMesh> meshes;
    std::vector<RenderMaterial> materials;

    // Computed from the mesh vertices when the model is published.
    std::optional<ModelBounds> bounds;

    static std::shared_ptr<const RenderModel> create(RenderModel model);
};

}
