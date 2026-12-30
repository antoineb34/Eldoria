#pragma once

#include "render/camera/Viewport.h"
#include <memory>

namespace eld::render
{
    class Backend;
    class TargetStorage;

    // Owned targets are movable. Borrow the window backbuffer from Renderer.
    // Release offscreen targets before destroying their renderer.
    class RenderTarget
    {
    public:
        ~RenderTarget();
        RenderTarget(RenderTarget&&) noexcept;
        RenderTarget& operator=(RenderTarget&&) noexcept;

        [[nodiscard]] Viewport viewport() const;
        [[nodiscard]] int width() const;
        [[nodiscard]] int height() const;
        void resize(int width, int height);

    private:
        friend class Backend;
        explicit RenderTarget(std::unique_ptr<TargetStorage> storage);
        TargetStorage& storage() const;
        std::unique_ptr<TargetStorage> storage_;
    };
}
