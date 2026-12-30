#pragma once

#include "platform/GraphicsApi.h"
#include "render/RenderSettings.h"
#include "render/target/RenderTarget.h"
#include <memory>

namespace eld::platform { class Window; }

namespace eld::render
{
    class Backend;
    struct Camera;
    struct Scene;

    class Renderer
    {
    public:
        Renderer(platform::Window& window, platform::GraphicsApi api);
        ~Renderer();

        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;

        [[nodiscard]] platform::GraphicsApi graphicsApi() const noexcept;
        [[nodiscard]] bool isCurrentFor(const platform::Window& window) const noexcept;

        [[nodiscard]] const RenderTarget& backbuffer() const;
        [[nodiscard]] RenderTarget createTarget(int width, int height);

        void clear(const RenderTarget& target, math::Vec4 color);
        void draw(const Scene& scene, const Camera& camera,
                  const RenderTarget& target, const RenderSettings& settings = {});
        void present();

    private:
        std::unique_ptr<Backend> backend_;
    };
}
