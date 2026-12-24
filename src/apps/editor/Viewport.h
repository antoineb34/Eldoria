#pragma once

#include "render/target/RenderTarget.h"

#include <utility>

namespace eld::platform { struct Input; }

namespace eld::app::editor
{
    class Viewport
    {
    public:
        explicit Viewport(render::Renderer& renderer) : target_(renderer) {}

        // Reserve the ImGui item before collecting pointer input.
        bool prepare();
        void routeInput(const platform::Input& source, platform::Input& target) const;
        int width() const { return target_.width(); }
        int height() const { return target_.height(); }

        template<class Draw>
        void render(Draw&& draw) const
        {
            target_.render(std::forward<Draw>(draw));
        }

        void display() const;

    private:
        render::RenderTarget target_;
    };
}
