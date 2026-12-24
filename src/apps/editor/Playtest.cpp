#include "Playtest.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <array>

namespace eld::app::editor
{
    Playtest::Playtest(asset::Assets& assets, world::TilePosition spawn)
        : session_(spawn), runtime_(assets, session_)
    {
    }

    void Playtest::releaseInput()
    {
        input_.beginFrame();
        input_.releaseAll();
        input_.mouseX = input_.mouseY = -1.0f;
    }

    void Playtest::collectInput(int width, int height)
    {
        const auto& io = ImGui::GetIO();
        const bool hovered = ImGui::IsItemHovered();
        // A drag belongs to the viewport where the middle button was pressed.
        const bool middleDown = io.MouseDown[ImGuiMouseButton_Middle] &&
            (input_.mouseButton(host::MouseButton::Middle).down ||
             (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)));
        if (!viewport_.focused() || (!hovered && !middleDown) ||
            (io.WantTextInput && !middleDown))
        {
            releaseInput();
            return;
        }

        input_.beginFrame();
        const auto origin = ImGui::GetItemRectMin();
        const auto size = ImGui::GetItemRectSize();
        const float scaleX = width / size.x;
        const float scaleY = height / size.y;
        input_.mouseX = (io.MousePos.x - origin.x) * scaleX;
        input_.mouseY = (io.MousePos.y - origin.y) * scaleY;
        // Pick in framebuffer pixels, orbit in window units just like SDL.
        input_.mouseDeltaX = io.MouseDelta.x;
        input_.mouseDeltaY = io.MouseDelta.y;
        input_.wheelX = hovered ? io.MouseWheelH : 0.0f;
        input_.wheelY = hovered ? io.MouseWheel : 0.0f;
        if (middleDown)
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

        int count = 0;
        const bool* held = SDL_GetKeyboardState(&count);
        for (std::size_t i = 0; i < input_.keys.size(); ++i)
            input_.keys[i].setDown(held && static_cast<int>(i) < count && held[i]);

        constexpr std::array<int, 5> buttons{
            ImGuiMouseButton_Left, ImGuiMouseButton_Middle, ImGuiMouseButton_Right, 3, 4
        };
        static_assert(buttons.size() == static_cast<std::size_t>(host::MouseButton::Count));
        for (std::size_t i = 0; i < buttons.size(); ++i)
        {
            const bool down = buttons[i] == ImGuiMouseButton_Middle
                ? middleDown : hovered && io.MouseDown[buttons[i]];
            input_.mouseButtons[i].setDown(down);
        }
    }

    void Playtest::draw(float deltaTime)
    {
        if (!viewport_.prepare())
        {
            releaseInput();
            return;
        }

        const int width = viewport_.width();
        const int height = viewport_.height();
        collectInput(width, height);

        viewport_.render([&] {
            runtime_.frame(deltaTime, input_, width, height);
        });
        viewport_.display();
    }
}
