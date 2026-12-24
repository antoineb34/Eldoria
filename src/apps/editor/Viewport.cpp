#include "Viewport.h"

#include "platform/Input.h"

#include <imgui.h>

#include <cmath>
#include <cstddef>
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

    void Viewport::routeInput(const platform::Input& source, platform::Input& target) const
    {
        using platform::MouseButton;
        // ImGui can defer a pointer event. Hit-test the same frame we pass to the game.
        const auto origin = ImGui::GetItemRectMin();
        const auto end = ImGui::GetItemRectMax();
        const auto inside = [&](float x, float y) {
            return x >= origin.x && x < end.x && y >= origin.y && y < end.y;
        };
        const bool otherWidget = ImGui::IsAnyItemActive() && !ImGui::IsItemActive();
        const bool available = ImGui::IsWindowFocused() && !otherWidget &&
                               !ImGui::GetIO().WantTextInput;
        const bool hovered = inside(source.mouseX, source.mouseY);
        const auto& middle = source.mouseButton(MouseButton::Middle);
        const bool dragging = middle.down && (middle.pressed
            ? inside(middle.pressX, middle.pressY)
            : target.mouseButton(MouseButton::Middle).down);

        target.beginFrame();
        if (!available || (!hovered && !dragging))
            target.releaseAll();

        if (!available)
            return;

        const auto size = ImGui::GetItemRectSize();
        const float scaleX = width_ / size.x;
        const float scaleY = height_ / size.y;
        // A scroll belongs to the point where it happened, even if the mouse moved.
        for (const auto& scroll : source.scrolls)
        {
            if (inside(scroll.x, scroll.y))
                target.addScroll({(scroll.x - origin.x) * scaleX, (scroll.y - origin.y) * scaleY,
                                  scroll.deltaX, scroll.deltaY});
        }

        if (!hovered && !dragging)
            return;

        // Picking uses framebuffer pixels. Orbit speed stays in window units.
        target.mouseX = (source.mouseX - origin.x) * scaleX;
        target.mouseY = (source.mouseY - origin.y) * scaleY;
        target.mouseDeltaX = source.mouseDeltaX;
        target.mouseDeltaY = source.mouseDeltaY;
        if (hovered)
            target.text = source.text;

        for (std::size_t i = 0; i < target.keys.size(); ++i)
        {
            const auto& key = source.keys[i];
            if (hovered && key.pressed)
                target.keys[i] = key;
            else
                target.keys[i].setDown(target.keys[i].down && key.down);
        }

        // Switching tabs must never turn a held button into a new press.
        for (std::size_t i = 0; i < target.mouseButtons.size(); ++i)
        {
            const auto& button = source.mouseButtons[i];
            auto& local = target.mouseButtons[i];
            if (button.pressed && inside(button.pressX, button.pressY))
            {
                local = button;
                local.pressX = (button.pressX - origin.x) * scaleX;
                local.pressY = (button.pressY - origin.y) * scaleY;
            }
            else
                local.setDown(local.down && button.down && !button.pressed);
        }

        if (target.mouseButton(MouseButton::Middle).down)
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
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
