#include "Viewport.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <cmath>
#include <stdexcept>

namespace eld::app::editor
{
    Viewport::Binding::Binding(GLuint framebuffer)
    {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_);
        glGetIntegerv(GL_VIEWPORT, viewport_);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    }

    Viewport::Binding::~Binding()
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(draw_));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(read_));
        glViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
    }

    Viewport::Viewport()
    {
        glGenFramebuffers(1, &framebuffer_);
        glGenTextures(1, &color_);
        glGenRenderbuffers(1, &depth_);
    }

    Viewport::~Viewport()
    {
        glDeleteFramebuffers(1, &framebuffer_);
        glDeleteRenderbuffers(1, &depth_);
        glDeleteTextures(1, &color_);
    }

    bool Viewport::prepare()
    {
        const auto size = ImGui::GetContentRegionAvail();
        const auto scale = ImGui::GetIO().DisplayFramebufferScale;
        const int width = static_cast<int>(std::lround(size.x * scale.x));
        const int height = static_cast<int>(std::lround(size.y * scale.y));
        if (width <= 0 || height <= 0)
            return false;

        resize(width, height);
        ImGui::InvisibleButton("##viewport", size);
        return true;
    }

    bool Viewport::focused() const
    {
        return ImGui::IsWindowFocused() &&
               SDL_GetKeyboardFocus() == SDL_GL_GetCurrentWindow();
    }

    void Viewport::display() const
    {
        ImGui::GetWindowDrawList()->AddImage(
            static_cast<ImTextureID>(color_),
            ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), {0, 1}, {1, 0});
    }

    void Viewport::resize(int width, int height)
    {
        if (width == width_ && height == height_)
            return;

        const Binding target(framebuffer_);
        GLint previousTexture = 0;
        GLint previousRenderbuffer = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
        glGetIntegerv(GL_RENDERBUFFER_BINDING, &previousRenderbuffer);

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
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
        glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(previousRenderbuffer));

        if (status != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Failed to create playtest framebuffer");
        width_ = width;
        height_ = height;
    }
}
