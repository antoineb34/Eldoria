#pragma once

#include <glad/gl.h>
#include <SDL3/SDL_video.h>

namespace eld::render::opengl
{
    // A color texture with a depth attachment. The owning context must be
    // current while creating, using, and destroying this target.
    class Framebuffer
    {
    public:
        Framebuffer();
        ~Framebuffer();

        Framebuffer(const Framebuffer&) = delete;
        Framebuffer& operator=(const Framebuffer&) = delete;

        void resize(int width, int height);
        int width() const { return width_; }
        int height() const { return height_; }
        GLuint colorTexture() const;

        template<class Draw>
        void render(Draw&& draw) const
        {
            requireReady();
            const Binding target(framebuffer_);
            glViewport(0, 0, width_, height_);
            draw();
        }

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
            GLint activeTexture_{};
            GLint colorBinding_{};
            GLint shadowBinding_{};
            GLint renderbuffer_{};
        };

        void requireCurrent() const;
        void requireReady() const;

        SDL_GLContext context_ = SDL_GL_GetCurrentContext();
        GLuint framebuffer_{};
        GLuint color_{};
        GLuint depth_{};
        int width_{};
        int height_{};
    };
}
