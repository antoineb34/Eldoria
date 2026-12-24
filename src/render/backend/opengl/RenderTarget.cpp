#include "RenderTargetImpl.h"
#include "RendererImpl.h"

#include <stdexcept>

namespace eld::render
{
    RenderTarget::RenderTarget(Renderer& renderer)
    {
        if (SDL_GL_GetCurrentContext() != renderer.impl_->context.native())
            throw std::logic_error("Target creation requires the renderer's current context");
        impl_ = std::make_unique<Impl>();
    }

    RenderTarget::~RenderTarget() = default;

    int RenderTarget::width() const
    {
        return impl_->framebuffer.width();
    }

    int RenderTarget::height() const
    {
        return impl_->framebuffer.height();
    }

    void RenderTarget::resize(int width, int height)
    {
        impl_->framebuffer.resize(width, height);
    }

    void RenderTarget::render(const std::function<void()>& draw) const
    {
        impl_->framebuffer.render(draw);
    }
}
