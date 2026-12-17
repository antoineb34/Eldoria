#pragma once

#include <imgui.h>
#include <cstdint>
#include <string>
#include <vector>
#include <optional>

namespace eld::studio {

struct SceneObject {
    std::size_t ordinal;
    std::string name;
    int plane;
};

struct SceneHierarchy {
    std::string filter;
    bool terrainVisible = true;
    bool objectsVisible = true;

    std::optional<std::size_t> render(
        std::uint16_t region,
        int plane,
        const std::vector<SceneObject>& objects,
        std::optional<std::size_t> selected)
    {
        std::optional<std::size_t> result;

        ImGui::TextUnformatted("SCENE");
        ImGui::Separator();

        static ImGuiTextFilter search;
        search.Draw("##SceneSearch", -1);

        const auto label =
            "Region " + std::to_string(region);

        ImGui::SetNextItemOpen(true, ImGuiCond_Once);

        if (ImGui::TreeNode(label.c_str())) {
            ImGui::Checkbox("Terrain", &terrainVisible);
            ImGui::Checkbox("Objects", &objectsVisible);

            ImGui::SetNextItemOpen(true, ImGuiCond_Once);

            if (ImGui::TreeNode("Scenery")) {
                for (const auto& object : objects) {
                    if (object.plane != plane ||
                        !search.PassFilter(object.name.c_str()))
                        continue;

                    ImGui::PushID(
                        static_cast<int>(object.ordinal));

                    if (ImGui::Selectable(
                            object.name.c_str(),
                            selected == object.ordinal))
                        result = object.ordinal;

                    ImGui::PopID();
                }

                ImGui::TreePop();
            }

            ImGui::TreePop();
        }

        return result;
    }
};

}
