#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

namespace eld::elforge::ui {

// A picker changes a typed reference only. Callers own the Forge transaction,
// validation and optional preview; no cache writes happen here.
template<class IdProvider, class Preview>
bool nativeIdPicker(const char* label, const char* kind,
                    IdProvider provideIds,
                    std::optional<std::uint16_t>& value,
                    bool nullable, Preview preview) {
    const auto caption=[&](std::uint16_t id) {
        return std::string(kind)+" #"+std::to_string(id);
    };
    const auto current=value?caption(*value):"None";
    bool changed=false;
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(-1.f);
    if (ImGui::BeginCombo("##reference",current.c_str())) {
        static std::array<char,64> search{};
        if (ImGui::IsWindowAppearing()) search.fill(0);
        ImGui::SetNextItemWidth(-1.f);
        ImGui::InputTextWithHint("##search","Search ID...",search.data(),search.size());
        if (nullable && ImGui::Selectable("None",!value)) {
            value.reset();
            changed=true;
        }
        std::vector<std::uint16_t> matches;
        try {
            for (auto id:provideIds())
                if (std::to_string(id).find(search.data())!=std::string::npos)
                    matches.push_back(id);
        } catch (const std::exception& error) {
            ImGui::TextWrapped("Asset list unavailable: %s",error.what());
        }
        ImGui::BeginChild("##choices",ImVec2(0,220),true);
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(matches.size()));
        while (clipper.Step()) for (int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
            const auto id=matches[i];
            ImGui::PushID(static_cast<int>(id));
            if (ImGui::Selectable(caption(id).c_str(),value==id)) {
                value=id;
                changed=true;
            }
            if (ImGui::IsItemHovered()) {
                try { preview(id); }
                catch (const std::exception& error) { ImGui::SetTooltip("%s",error.what()); }
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changed;
}

} // namespace eld::elforge::ui
