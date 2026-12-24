#pragma once

namespace eld::render
{
    struct Scene;

    class Backend
    {
    public:
        virtual ~Backend() = default;

        // Draw one scene to the active target. The application presents the frame.
        virtual void draw(const Scene& scene) = 0;
    };
}
