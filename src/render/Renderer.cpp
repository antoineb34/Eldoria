#include "Renderer.h"
#include "backend/Backend.h"
#include "backend/opengl/OpenGLBackend.h"
#include <stdexcept>

namespace eld::render
{
    Renderer::Renderer(platform::Window& window, platform::GraphicsApi api)
    {
        switch (api)
        {
            case platform::GraphicsApi::OpenGL:
                backend_ = opengl::createBackend(window);
                return;
        }
        throw std::invalid_argument("Unsupported renderer graphics API");
    }

    Renderer::~Renderer() = default;

    platform::GraphicsApi Renderer::graphicsApi() const noexcept
    {
        return backend_->graphicsApi();
    }

    bool Renderer::isCurrentFor(const platform::Window& window) const noexcept
    {
        return backend_->isCurrentFor(window);
    }

    const RenderTarget& Renderer::backbuffer() const
    {
        return backend_->backbuffer();
    }

    RenderTarget Renderer::createTarget(int width, int height)
    {
        return backend_->createTarget(width, height);
    }

    void Renderer::clear(const RenderTarget& target, math::Vec4 color)
    {
        backend_->clear(target, color);
    }

    void Renderer::draw(const Scene& scene, const Camera& camera,
                        const RenderTarget& target, const RenderSettings& settings)
    {
        backend_->draw(scene, camera, target, settings);
    }

    void Renderer::present()
    {
        backend_->present();
    }
}
