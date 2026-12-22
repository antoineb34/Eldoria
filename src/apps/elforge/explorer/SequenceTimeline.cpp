#include "explorer/SequenceTimeline.h"

#include <imgui.h>

#include "animation/FrameStore.h"
#include "ui/NativeIdPicker.h"

namespace eld::elforge {

std::optional<SequenceTimeline::Definition> SequenceTimeline::render(
    const Definition& value, std::string_view revision, const assets::animation::FrameStore& store,
    const assets::animation::FrameSet* overlay, bool enabled, std::optional<std::size_t>& seek) {
    if (identity != revision || (!value.frames.empty() && row >= value.frames.size())) {
        // Each tab owns its form. Refresh from the acknowledged data on
        // revision changes, and clamp a pending insertion if it was refused.
        identity = revision;
        load(value,row);
    }

    ImGui::SeparatorText("Sequence timeline");
    const auto& rows = value.frames;
    if (rows.empty()) ImGui::TextDisabled("Choose a frame to start the timeline.");
    else {
        ImGui::SetNextItemWidth(-1);
        const auto caption = [&](std::size_t i) {
            const auto& entry = rows[i];
            auto text = std::to_string(i+1) + "   Frame #" + std::to_string(entry.primaryFrameId);
            if (entry.secondaryFrameId) text += " + #" + std::to_string(*entry.secondaryFrameId);
            return text + (entry.duration ? "   " + std::to_string(entry.duration) + " cycles" : "   Auto");
        };
        if (ImGui::BeginCombo("##TimelineRow",caption(row).c_str())) {
            for (std::size_t index = 0; index < rows.size(); ++index) {
                if (ImGui::Selectable(caption(index).c_str(),index == row)) {
                    load(value,index);
                    seek = index;
                }
                if (index == row) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    }
    ImGui::PushID(identity.c_str());
    ImGui::BeginDisabled(!enabled);
    std::optional<Edit> action;
    const auto button = [&](const char* label, Edit op, bool available) {
        ImGui::BeginDisabled(!available);
        if (ImGui::Button(label)) action = op;
        ImGui::EndDisabled();
    };
    if (!rows.empty()) {
        button("Earlier",Edit::Earlier,row > 0);
        ImGui::SameLine();
        button("Later",Edit::Later,row+1 < rows.size());
        ImGui::SameLine();
        button("Remove row",Edit::Remove,true);
    }

    // Populate the chooser on demand. Direct ID input also works for an
    // uncommitted set whose frame IDs are absent from the project index.
    if (!overlay) {
        ui::nativeIdPicker("##TimelineSet","Frame set",[&] { return store.listIds(); },sourceFile,true,
            [](auto) {});
    }
    try {
        const auto source = !overlay && sourceFile ? store.read(*sourceFile) : nullptr;
        const auto* set = overlay ? overlay : source.get();
        if (set) {
            const auto choose = [&](const char* label,int& id,bool optional) {
                ImGui::SetNextItemWidth(-1);
                if (!ImGui::BeginCombo(label,label)) return;
                if (optional && ImGui::Selectable("None",id < 0)) id = -1;
                for (const auto& frame : set->frames) {
                    if (optional && frame.id == UINT16_MAX) continue;
                    const auto text = "Frame #" + std::to_string(frame.id) + "   delay " + std::to_string(frame.delay);
                    if (ImGui::Selectable(text.c_str(),id == frame.id)) id = frame.id;
                }
                ImGui::EndCombo();
            };
            choose("Choose primary",primary,false);
            choose("Choose secondary",secondary,true);
        }
    } catch (const std::exception& error) { ImGui::TextWrapped("%s",error.what()); }
    ImGui::InputInt("Primary ID",&primary,0,0);
    ImGui::InputInt("Secondary ID",&secondary,0,0);
    ImGui::InputInt("Cycles",&cycles,0,0);
    ImGui::TextWrapped("Use -1 for no secondary. Zero cycles uses the primary delay, minimum 20 ms.");
    if (!validRow()) ImGui::TextWrapped("Primary and cycles use 0–65535. Secondary uses -1–65534.");
    if (!rows.empty()) {
        button("Update row",Edit::Replace,validRow());
        ImGui::SameLine();
    }
    button(rows.empty() ? "Add first frame" : "Insert after",Edit::Insert,validRow() && rows.size()<255);
    if (!rows.empty()) {
        ImGui::InputInt("Loop length",&loopLength,0,0);
        const bool validLoop = loopLength >= 0 && std::size_t(loopLength) <= rows.size();
        if (!validLoop) ImGui::TextWrapped("Enter 0 to %zu frames.",rows.size());
        else if (loopLength) ImGui::TextDisabled("Loop from row %zu",rows.size()-loopLength+1);
        else ImGui::TextDisabled("Loop the entire sequence");
        button("Set loop",Edit::Loop,validLoop);
    }
    ImGui::EndDisabled();
    ImGui::PopID();
    if (!action) return {};
    auto next = edit(value,*action);
    if (next) identity.clear();
    return next;
}

}
