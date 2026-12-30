#pragma once

#include "math/Vec4.h"
#include <optional>

namespace eld::render
{
    enum class Shading { Lit, Unlit, Normals };
    enum class PolygonMode { Fill, Wireframe };

    struct RenderSettings
    {
        Shading shading = Shading::Lit;
        PolygonMode polygonMode = PolygonMode::Fill;
        bool shadows = true;
        bool textures = true;
        bool backfaceCulling = false;
        // If omitted, use environment fog or the default world background.
        std::optional<math::Vec4> clearColor;
    };
}
