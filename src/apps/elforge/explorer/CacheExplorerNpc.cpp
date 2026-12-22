#include "explorer/CacheExplorer.h"

#include <algorithm>
#include <utility>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include "editor/NpcComponentEditor.h"
#include "explorer/AssetNavigation.h"
#include "live/LiveWorkspace.h"
#include "live/NpcInspection.h"

namespace eld::elforge {

const graphics::NpcModelOverrides& CacheExplorer::npcOverrides(int id) const {
    static const graphics::NpcModelOverrides empty;
    if (id < 0 || id > UINT16_MAX) return empty;
    const auto entry = npcOverrides_.find(static_cast<std::uint16_t>(id));
    return entry == npcOverrides_.end() ? empty : entry->second;
}

std::string CacheExplorer::npcModelAlias(std::uint16_t id) {
    auto entry = npcModelKeys_.find(id);
    if (entry == npcModelKeys_.end()) {
        const auto* node = assetnav::find(state_.rootNode,{asset::AssetKind::Model,id});
        if (!node) return {};
        entry = npcModelKeys_.emplace(id,node->key).first;
    }
    // Resolve the alias on every read so an inline rename is immediately visible.
    return assetBrowser_.alias(entry->second);
}

void CacheExplorer::chooseNpcComponent(bool materials, std::optional<std::uint16_t> model) {
    if (!state_.activeNpc) return;
    for (const bool head : {false,true}) {
        const auto& ids = head ? state_.activeNpc->headModelIds : state_.activeNpc->modelIds;
        for (std::size_t slot = 0; slot < ids.size(); ++slot) {
            if (model && ids[slot] != *model) continue;
            state_.requestNpcComponent(static_cast<std::uint16_t>(slot),ids[slot],head,materials);
            return;
        }
    }
}

void CacheExplorer::openNpcModel(const NpcComponentDialog& dialog) {
    const auto& pick = dialog.pick;
    const auto id = static_cast<std::uint16_t>(state_.selection.definitionId);
    const NpcComponentEditor intent{id,pick.slot,pick.modelId,pick.dialogueHead,*pick.projectRevision,dialog.shared};
    PendingNpcModel opened;
    opened.context = pick.materials ? studio::Workspace::Materials : studio::Workspace::Modeling;
    opened.nativeFace = pick.face;
    if (!authoringHost_->tryAccess([&](auto& workspace) {
        const auto session = workspace.localEditorSession();
        const auto status = workspace.status();
        const auto change = status.at("change").template get<std::uint64_t>();
        const auto prefix = "npc-" + std::to_string(id) + (pick.dialogueHead ? "-head-" : "-body-") +
            std::to_string(pick.slot) + "-" + std::to_string(change);
        auto name = prefix;
        for (unsigned suffix = 1; status.at("drafts").contains(name); ++suffix)
            name = prefix + "-" + std::to_string(suffix);
        const auto result = workspace.run(intent.request(session,name));
        if (!result.value("ok",false))
            throw std::runtime_error(result.value("message","Cannot open this NPC component"));
        opened.draft = result.at("draft").template get<std::string>();
        opened.revision = result.at("revision").template get<std::uint64_t>();
    })) throw std::runtime_error("Forge is busy. Try again.");
    pinCurrentDocument();
    beginModelRequest(opened.context);
    studioRequestedModelDraft_ = opened.draft;
    pendingNpcModel_ = std::move(opened);
}

void CacheExplorer::renderNpcComponentDialog() {
    constexpr auto title = "Edit NPC model";
    if (auto pick = std::exchange(state_.npcComponentRequest,std::nullopt)) {
        if (state_.selection.type != CacheTreeNodeType::Npc || !authoringHost_) return;
        detachFollow();
        npcComponentDialog_ = NpcComponentDialog{std::move(*pick)};
        ImGui::OpenPopup(title);
    }
    if (!npcComponentDialog_) return;
    ImGui::SetNextWindowSize({std::min(460.f,ImGui::GetMainViewport()->WorkSize.x),0},ImGuiCond_Always);
    if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        npcComponentDialog_.reset();
        return;
    }

    auto& dialog = *npcComponentDialog_;
    auto& pick = dialog.pick;
    const int npc = state_.selection.definitionId;
    const auto& definition = state_.activeNpc;
    const auto binding = sharedDefinitions_.find(pick.key);
    const bool waiting = pendingDefinitionTransaction_ || state_.npcScalePreview ||
        (binding != sharedDefinitions_.end() && !binding->second.fresh);
    const bool valid = definition && pick.key == state_.selection.key && pick.model == state_.activeRenderModel &&
        pick.pose == state_.activePose && pick.projectRevision && pick.projectRevision == projectRevision_;
    bool close = false;
    if (!valid || !authoringHost_) {
        ImGui::TextWrapped("The displayed model, pose or project changed. Select the component again.");
    } else {
        const auto label = [&](bool head, std::uint16_t slot, std::uint16_t model) {
            const auto alias = npcModelAlias(model);
            return std::string(head ? "Dialogue head " : "Body model ") + std::to_string(slot + 1) +
                "  ·  #" + std::to_string(model) + (alias.empty() ? "" : "  ·  " + alias);
        };
        ImGui::SetNextItemWidth(-1.f);
        if (ImGui::BeginCombo("##NpcModelSlot",label(pick.dialogueHead,pick.slot,pick.modelId).c_str())) {
            for (const bool head : {false,true}) {
                const auto& ids = head ? definition->headModelIds : definition->modelIds;
                for (std::uint16_t index = 0; index < ids.size(); ++index) {
                    const bool active = head == pick.dialogueHead && index == pick.slot;
                    if (ImGui::Selectable(label(head,index,ids[index]).c_str(),active) && !active) {
                        pick.slot = index;
                        pick.modelId = ids[index];
                        pick.dialogueHead = head;
                        pick.face.reset();
                        dialog.shared = false;
                        dialog.error.clear();
                        dialog.coverage.clear();
                        dialog.references.clear();
                    }
                }
            }
            ImGui::EndCombo();
        }
        if (pick.face) ImGui::TextDisabled("Native face %u",unsigned(*pick.face));
        const auto& ids = pick.dialogueHead ? definition->headModelIds : definition->modelIds;
        const auto& overrides = npcOverrides(npc);
        const auto link = overrides.find({pick.dialogueHead,pick.slot});
        const bool linked = link != overrides.end();
        const bool slotMatches = pick.slot < ids.size() && ids[pick.slot] == pick.modelId;
        const bool native = npc >= 0 && npc <= UINT16_MAX;
        if (!slotMatches) ImGui::TextWrapped("The reference changed. Select the component again.");
        else if (!native) ImGui::TextWrapped("Commit this new NPC before editing its model. You can still replace the reference.");
        else if (linked) ImGui::TextWrapped("This NPC only · %s",link->second.draft.c_str());
        else {
            if (ImGui::RadioButton("This NPC only",!dialog.shared)) {
                dialog.shared = false;
                dialog.error.clear();
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("Shared model",dialog.shared)) {
                dialog.shared = true;
                dialog.error.clear();
            }
            if (!dialog.shared) {
                ImGui::TextWrapped("Your first edit creates a private copy for this slot. Undo it to restore the original link.");
            } else {
                // Scan once per choice on the pinned working view, outside the workspace lock.
                if (dialog.coverage.empty()) {
                    try {
                        const auto uses = forge::live::npcModelUses(projectAssets().cache(),pick.modelId,
                            static_cast<std::uint16_t>(npc),0,100,&npcOverrides_);
                        for (const auto& entry : uses.at("usages")) {
                            auto line = entry.at("family").get<std::string>() + " #" + entry.at("id").dump();
                            const auto name = entry.value("name","");
                            if (!name.empty() && name != "null") line += " · " + name;
                            line += " · " + entry.value("part",entry.value("field",""));
                            if (entry.contains("slot")) line += " " + std::to_string(entry.at("slot").get<unsigned>() + 1);
                            dialog.references.push_back(std::move(line));
                        }
                        dialog.coverage = "Partial coverage · selected NPC and IDs 0–1023 per family";
                        if (uses.at("truncated")) dialog.coverage += " · first 100 uses";
                        if (!uses.at("errors").empty()) dialog.coverage += " · some records unavailable";
                    } catch (const std::exception& e) {
                        dialog.coverage = "Reference scan unavailable";
                        dialog.error = e.what();
                    }
                }
                ImGui::TextWrapped("Changing the shared model affects every linked asset, including these references.");
                ImGui::BeginChild("##SharedModelUses",ImVec2(0,116),true);
                for (const auto& line : dialog.references) ImGui::TextWrapped("%s",line.c_str());
                if (dialog.references.empty()) ImGui::TextDisabled("No confirmed references on this page");
                ImGui::EndChild();
                ImGui::TextWrapped("%s",dialog.coverage.c_str());
            }
        }
        if (!dialog.error.empty()) ImGui::TextWrapped("%s",dialog.error.c_str());
        if (waiting) ImGui::TextDisabled("Waiting for the current definition revision");
        ImGui::Separator();
        ImGui::BeginDisabled(waiting || !slotMatches || !native || (dialog.shared && dialog.references.empty()));
        if (ImGui::Button(dialog.shared ? "Edit shared model" : "Open model")) {
            try {
                openNpcModel(dialog);
                close = true;
            } catch (const std::exception& e) { dialog.error = e.what(); }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(waiting || !slotMatches || linked ||
            (binding != sharedDefinitions_.end() && binding->second.delivered));
        if (ImGui::Button("Replace reference…")) {
            const auto revision = binding == sharedDefinitions_.end() ? UINT64_MAX : binding->second.revision;
            npcReplacement_ = DefinitionModelPickerState{pick.key+"@"+std::to_string(revision),
                pick.dialogueHead ? "headModelIds" : "modelIds",pick.slot};
            explorerInspectorOpen_ = true;
            close = true;
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Choose a different model ID for this slot. Existing geometry stays unchanged.");
        ImGui::SameLine();
    }
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) close = true;
    if (close) {
        ImGui::CloseCurrentPopup();
        npcComponentDialog_.reset();
    }
    ImGui::EndPopup();
}

}
