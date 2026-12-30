#pragma once

#include "platform/GraphicsApi.h"
#include "render/RenderSettings.h"
#include "render/target/RenderTarget.h"

namespace eld::platform { class Window; }

namespace eld::render
{
    struct Camera;
    struct Scene;

    class TargetStorage
    {
    public:
        virtual ~TargetStorage() = default;
        virtual Viewport viewport() const = 0;
        virtual void resize(int width, int height) = 0;
    };

    class Backend
    {
    public:
        virtual ~Backend() = default;
        virtual platform::GraphicsApi graphicsApi() const noexcept = 0;
        virtual bool isCurrentFor(const platform::Window& window) const noexcept = 0;
        virtual const RenderTarget& backbuffer() const = 0;
        virtual RenderTarget createTarget(int width, int height) = 0;
        virtual void clear(const RenderTarget& target, math::Vec4 color) = 0;
        virtual void draw(const Scene& scene, const Camera& camera,
                          const RenderTarget& target, const RenderSettings& settings) = 0;
        virtual void present() = 0;

    protected:
        static RenderTarget makeTarget(std::unique_ptr<TargetStorage> storage);
        static TargetStorage& storage(const RenderTarget& target);
    };
}
