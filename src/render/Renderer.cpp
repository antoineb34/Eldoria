#include "Renderer.h"
#include "render/scene/Scene.h"
#include "render/target/RenderTarget.h"

#include "backend/opengl/RendererImpl.h"
#include "backend/opengl/OpenGLRenderer.h"

namespace eld::render
{
    Renderer::Impl::Impl(const std::string& title, int width, int height)
        : context(title, width, height),
          backend(std::make_unique<opengl::OpenGLRenderer>(
              opengl::OpenGLRenderer::Style::LitWorld))
    {
    }

    Renderer::Renderer(const std::string& title, int width, int height)
        : impl_(std::make_unique<Impl>(title, width, height))
    {
    }

    Renderer::~Renderer() = default;

    platform::Window& Renderer::window() const
    {
        return impl_->context.window();
    }

    void Renderer::draw(const Scene& scene)
    {
        impl_->backend->draw(scene);
    }

    void Renderer::draw(const Scene& scene, RenderTarget& target)
    {
        target.render([&] {
            const auto width = static_cast<decltype(scene.camera.viewportWidth)>(target.width());
            const auto height = static_cast<decltype(scene.camera.viewportHeight)>(target.height());
            if (scene.camera.viewportWidth == width && scene.camera.viewportHeight == height)
            {
                draw(scene);
                return;
            }

            // A preview can use a different aspect ratio without changing
            // the camera used by the main window.
            auto preview = scene;
            preview.camera.viewportWidth = width;
            preview.camera.viewportHeight = height;
            draw(preview);
        });
    }

    std::optional<RaycastHit> Renderer::raycast(
        const Scene& scene, float viewportX, float viewportY, RaycastProjection projection) const
    {
        return eld::render::raycast(scene, viewportX, viewportY, projection);
    }

    std::optional<RaycastHit> Renderer::raycast(
        const Scene& scene, eld::math::Vec2 pixel, RaycastProjection projection) const
    {
        return eld::render::raycast(scene, pixel, projection);
    }

    void Renderer::clear(float red, float green, float blue) const
    {
        impl_->context.clear(red, green, blue);
    }

    void Renderer::present() const
    {
        impl_->context.present();
    }
}
