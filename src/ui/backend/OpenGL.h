#pragma once

struct ImDrawData;

namespace eld::ui::backend
{
    class OpenGL
    {
    public:
        OpenGL();
        ~OpenGL();

        OpenGL(const OpenGL&) = delete;
        OpenGL& operator=(const OpenGL&) = delete;

        void beginFrame();
        void draw(ImDrawData* data);
    };
}
