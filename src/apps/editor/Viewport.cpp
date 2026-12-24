#include "Viewport.h"

#include "platform/Input.h"
#include "render/ui/UI.h"

#include <imgui.h>

#include <cmath>
#include <cstddef>

namespace eld::app::editor
{
    bool Viewport::prepare()
    {
        const auto size = ImGui::GetContentRegionAvail();
        const auto scale = ImGui::GetIO().DisplayFramebufferScale;
        const int width = static_cast<int>(std::lround(size.x * scale.x));
        const int height = static_cast<int>(std::lround(size.y * scale.y));
        if (width <= 0 || height <= 0)
            return false;

        target_.resize(width, height);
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
        const float scaleX = width() / size.x;
        const float scaleY = height() / size.y;
        // A scroll belongs to the point where it happened, even if the mouse moved.
        for (const auto& scroll : source.scrolls)
        {
            if (inside(scroll.x, scroll.y))
                target.addScroll({(scroll.x - origin.x) * scaleX, (scroll.y - origin.y) * scaleY,
                                  scroll.deltaX, scroll.deltaY});
        }

        if (!hovered && !dragging)
            return;

        // Raycasts use framebuffer pixels. Orbit speed stays in window units.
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
        render::UI::display(target_);
    }
}
