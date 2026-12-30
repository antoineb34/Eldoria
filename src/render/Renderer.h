#pragma once

#include <memory>

#include "render/scene/Raycast.h"

namespace eld::platform { class Window; }

namespace eld::render
{
    class RenderTarget;

    class Renderer
    {
    public:
        // The application owns the window and keeps it alive through teardown.
        explicit Renderer(platform::Window& window);
        ~Renderer();

        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;

        void draw(const Scene& scene);
        void draw(const Scene& scene, RenderTarget& target);
        [[nodiscard]] std::optional<RaycastHit> raycast(
            const Scene& scene, float viewportX, float viewportY,
            RaycastProjection projection = RaycastProjection::LitWorld) const;
        [[nodiscard]] std::optional<RaycastHit> raycast(
            const Scene& scene, eld::math::Vec2 pixel,
            RaycastProjection projection = RaycastProjection::LitWorld) const;
        void clear(float red, float green, float blue) const;
        void present() const;

    private:
        friend class UI;
        friend class RenderTarget;
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
