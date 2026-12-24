#pragma once

#include "render/texture/ColorPixel.h"
#include "render/texture/Texture.h"
#include "render/texture/Sampler.h"

namespace eld::render {

class TextureSampler {
public:
    ColorPixel sample(
        const Texture& texture,
        float u,
        float v,
        const Sampler& state
    ) const;

private:
    float address(
        float coordinate,
        TextureAddressMode mode
    ) const;

    ColorPixel sampleNearest(
        const Texture& texture,
        float u,
        float v
    ) const;

    ColorPixel sampleLinear(
        const Texture& texture,
        float u,
        float v
    ) const;
};

}
