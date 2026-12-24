#pragma once

#include <glad/gl.h>

namespace eld::platform { struct Input; }

namespace eld::app::editor
{
    class Viewport
    {
    public:
        Viewport();
        ~Viewport();

        Viewport(const Viewport&) = delete;
        Viewport& operator=(const Viewport&) = delete;

        // Reserve the ImGui item before collecting pointer input.
        bool prepare();
        void routeInput(const platform::Input& source, platform::Input& target) const;
        int width() const { return width_; }
        int height() const { return height_; }

        template<class Draw>
        void render(Draw&& draw) const
        {
            const Binding target(framebuffer_);
            draw();
        }

        void display() const;

    private:
        class Binding
        {
        public:
            explicit Binding(GLuint framebuffer);
            ~Binding();

            Binding(const Binding&) = delete;
            Binding& operator=(const Binding&) = delete;

        private:
            GLint draw_{};
            GLint read_{};
            GLint viewport_[4]{};
        };

        void resize(int width, int height);

        GLuint framebuffer_{};
        GLuint color_{};
        GLuint depth_{};
        int width_{};
        int height_{};
    };
}
