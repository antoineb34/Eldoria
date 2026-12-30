#include "UI.h"
#include "Theme.h"

#include <imgui.h>
#include <stdexcept>

namespace eld::ui
{
    namespace
    {
        ImGuiContext* createContext()
        {
            // All editor tabs share one ImGui context.
            if (ImGui::GetCurrentContext())
                throw std::logic_error("An ImGui context is already active");

            IMGUI_CHECKVERSION();
            return ImGui::CreateContext();
        }
    }

    UI::UI(const platform::Window& window)
        : context_(createContext(), &ImGui::DestroyContext),
          platform_(window)
    {
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigWindowsMoveFromTitleBarOnly = true;
        applyTheme();
    }

    void UI::handleEvent(const SDL_Event& event)
    {
        platform_.handleEvent(event);
    }

    bool UI::beginFrame()
    {
        if (platform_.minimized())
            return false;

        graphics_.beginFrame();
        platform_.beginFrame();
        ImGui::NewFrame();
        return true;
    }

    float UI::deltaTime() const
    {
        return ImGui::GetIO().DeltaTime;
    }

    void UI::render()
    {
        ImGui::Render();
        graphics_.draw(ImGui::GetDrawData());
    }
}
