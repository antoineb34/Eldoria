#include "Framebuffer.h"

#include <stdexcept>

namespace eld::render::opengl
{
    Framebuffer::Binding::Binding(GLuint framebuffer)
    {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_);
        glGetIntegerv(GL_VIEWPORT, viewport_);
        glGetIntegerv(GL_RENDERBUFFER_BINDING, &renderbuffer_);

        // The world pass binds its material and shadow textures on units 0 and 1.
        glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture_);
        glActiveTexture(GL_TEXTURE1);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &shadowBinding_);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &colorBinding_);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    }

    Framebuffer::Binding::~Binding()
    {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(shadowBinding_));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(colorBinding_));
        glActiveTexture(static_cast<GLenum>(activeTexture_));
        glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(renderbuffer_));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(draw_));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(read_));
        glViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
    }

    void Framebuffer::requireCurrent() const
    {
        if (!context_ || SDL_GL_GetCurrentContext() != context_)
            throw std::logic_error("Render target belongs to a different graphics context");
    }

    void Framebuffer::requireReady() const
    {
        requireCurrent();
        if (!width_ || !height_)
            throw std::logic_error("Resize the render target before use");
    }

    GLuint Framebuffer::colorTexture() const
    {
        requireReady();
        return color_;
    }

    Framebuffer::Framebuffer()
    {
        requireCurrent();
        glGenFramebuffers(1, &framebuffer_);
        glGenTextures(1, &color_);
        glGenRenderbuffers(1, &depth_);
    }

    Framebuffer::~Framebuffer()
    {
        // Never delete another context's objects. The original context
        // releases any outstanding names on teardown.
        if (SDL_GL_GetCurrentContext() != context_)
            return;
        glDeleteFramebuffers(1, &framebuffer_);
        glDeleteRenderbuffers(1, &depth_);
        glDeleteTextures(1, &color_);
    }

    void Framebuffer::resize(int width, int height)
    {
        requireCurrent();
        if (width <= 0 || height <= 0)
            throw std::invalid_argument("Render target dimensions must be positive");
        if (width == width_ && height == height_)
            return;

        GLint maxTexture = 0, maxDepth = 0, maxViewport[2]{};
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexture);
        glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &maxDepth);
        glGetIntegerv(GL_MAX_VIEWPORT_DIMS, maxViewport);
        if (width > maxTexture || height > maxTexture || width > maxDepth ||
            height > maxDepth || width > maxViewport[0] || height > maxViewport[1])
            throw std::out_of_range("Render target exceeds the device dimensions");

        const Binding target(framebuffer_);
        glBindTexture(GL_TEXTURE_2D, color_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, color_, 0);

        glBindRenderbuffer(GL_RENDERBUFFER, depth_);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                  GL_RENDERBUFFER, depth_);
        const auto status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE)
        {
            width_ = height_ = 0;
            throw std::runtime_error("Failed to create OpenGL framebuffer");
        }
        width_ = width;
        height_ = height;
    }
}
