#pragma once

#include <cstdint>
#include <memory>

#include "math/Vec4.h"
#include "render/texture/Sampler.h"
#include "render/texture/Texture.h"

namespace eld::render {

enum class AlphaMode : std::uint8_t {
    Opaque,
    Masked,
    Blended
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

}
