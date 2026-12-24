#pragma once

#include <functional>
#include <memory>

namespace eld::render
{
    class Renderer;

    // Owns one offscreen color image and depth buffer. Use on the rendering
    // thread, within the lifetime of the renderer. Resize before the first draw.
    class RenderTarget
    {
    public:
        explicit RenderTarget(Renderer& renderer);
        ~RenderTarget();

        RenderTarget(const RenderTarget&) = delete;
        RenderTarget& operator=(const RenderTarget&) = delete;

        int width() const;
        int height() const;
        void resize(int width, int height);

        // Scope multiple draws to this image. On return or exception the
        // previous framebuffer bindings and viewport have been restored.
        void render(const std::function<void()>& draw) const;

    private:
        friend class UI;
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
