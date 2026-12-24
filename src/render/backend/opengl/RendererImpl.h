#pragma once

#include "render/Renderer.h"
#include "render/backend/Backend.h"
#include "Context.h"

namespace eld::render
{
    // Shared only by the desktop renderer and its optional UI integration.
    struct Renderer::Impl
    {
        Impl(const std::string& title, int width, int height);

        // Reverse destruction order keeps the context alive for GPU cleanup.
        opengl::Context context;
        std::unique_ptr<Backend> backend;
    };
}
