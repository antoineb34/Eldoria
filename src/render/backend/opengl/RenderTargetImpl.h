#pragma once

#include "render/target/RenderTarget.h"
#include "Framebuffer.h"

namespace eld::render
{
    struct RenderTarget::Impl
    {
        opengl::Framebuffer framebuffer;
    };
}
