#pragma once

#include "render/model/Material.h"

namespace eld::render {

// Masked surfaces write depth just like opaque surfaces.
enum class RenderPass { Solid, Transparent, Overlay, Preview };

inline bool acceptsMaterial(RenderPass pass, AlphaMode mode) {
    if (pass == RenderPass::Solid) return mode != AlphaMode::Blended;
    if (pass == RenderPass::Transparent) return mode == AlphaMode::Blended;
    return true;
}

}
