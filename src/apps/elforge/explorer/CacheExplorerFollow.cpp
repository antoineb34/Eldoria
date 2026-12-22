#include "explorer/CacheExplorer.h"
#include "authoring/definition/DefinitionProperties.h"
#include "explorer/AssetNavigation.h"
#include "live/LiveWorkspace.h"

#include <imgui.h>
#include <nlohmann/json.hpp>

namespace eld::elforge {
namespace {
using Json = nlohmann::json;
using T = CacheTreeNodeType;
constexpr std::string_view ObservedMessagePrefix = "forge/observed-message/";

bool pendingViewportEdit(const CacheExplorerState& state) {
    return state.npcPendingScale || state.npcScalePreview || state.studioPendingMove ||
        state.sharedTransformDrag || state.studioGeometryAction || state.worldClick ||
        state.paintStroke || state.objectDrag || state.worldEditor.pendingStroke ||
        state.worldEditor.gesture.stroke() || state.worldEditor.undoRequested ||
        state.worldEditor.redoRequested;
}

CacheSelection definitionSelection(const CacheTreeNode& root, const std::string& name,
                                   const forge::DefinitionTarget& target) {
    // Both message codecs represent empty records in this cache. Keep the
    // source identity for inspection without binding any editor or save path.
    if (target.family == forge::DefinitionFamily::Message ||
        target.family == forge::DefinitionFamily::MessageAnimation) {
        CacheSelection observed;
        observed.type = target.family == forge::DefinitionFamily::Message ? T::Message : T::MessageAnimation;
        observed.label = name + " · Read only";
        observed.name = name;
        observed.key = std::string(ObservedMessagePrefix) + name;
        if (target.id) observed.definitionId = *target.id;
        return observed;
    }
    for (const auto type : {T::Npc,T::Location,T::Item,T::Floor,T::IdentityKit,T::Parameter,
                            T::Sequence,T::SpotAnimation,T::Varbit,T::Varp}) {
        if (editableDefinitionFamily(type) != target.family) continue;
        CacheSelection selection;
        selection.type = type;
        selection.label = name;
        selection.key = "studio/draft/" + name;
        if (target.id) {
            selection.definitionId = *target.id;
            if (const auto id = assetnav::identity(selection))
                if (const auto* node = assetnav::find(root,*id)) return assetnav::selection(*node);
        }
        return selection;
    }
    throw std::runtime_error("This definition has no editable Explorer presenter");
}

} // namespace

CacheSelection CacheExplorer::bindDefinitionDraft(const std::string& name, const forge::DefinitionSession& document) {
    auto selection = definitionSelection(state_.rootNode,name,document.target());
    if (!editableDefinitionFamily(selection.type)) return selection;
    // Two independently authored drafts can have the same native source.
    if (const auto bound = sharedDefinitions_.find(selection.key);
        bound != sharedDefinitions_.end() && bound->second.name != name) {
        selection.key = "studio/draft/" + name;
        selection.label = name;
    }
    studioDefinitionDrafts_[selection.key] = std::make_unique<forge::DefinitionSession>(document);
    sharedDefinitions_[selection.key] = SharedDefinitionView{name,UINT64_MAX,UINT64_MAX};
    return selection;
}

void CacheExplorer::openPlaytestDraft(const std::string& name) {
    if (!authoringHost_) throw std::runtime_error("The authoring workspace is unavailable");
    if (pendingDefinitionTransaction_ || pendingViewportEdit(state_))
        throw std::runtime_error("Finish your current edit before opening another draft");
    if (!authoringHost_->tryAccess([&](auto& workspace) {
        const auto status = workspace.status();
        const auto& drafts = status.at("drafts");
        const auto it = drafts.find(name);
        if (it == drafts.end() || it->at("delivered"))
            throw std::runtime_error("Draft is no longer active. Retry playtest to refresh the review.");
        rememberExplorerDocument();
        detachFollow();
        if (workspace.modelRevision(name)) {
            beginModelRequest(eld::studio::Workspace::Modeling);
            studioRequestedModelDraft_ = name;
            return;
        }
        cancelModelRequest();
        if (workspace.definitionRevision(name)) {
            state_.selection = bindDefinitionDraft(name, workspace.definitionInspection(name));
        } else if (it->at("target").at("type") == "world") {
            const auto& regions = it->at("target").at("regions");
            if (regions.empty()) throw std::runtime_error("World draft has no region");
            const auto id = regions.front().template get<std::uint16_t>();
            const auto* node = assetnav::find(state_.rootNode, {eld::asset::AssetKind::Region, id});
            if (!node) throw std::runtime_error("Draft region is unavailable");
            state_.selection = assetnav::selection(*node);
            editableRegionDocuments_.insert(state_.selection.key);
        } else {
            selectAuxiliaryDraft(workspace, name, it->at("target"));
        }
        pinCurrentDocument();
    })) throw std::runtime_error("Forge is busy. Retry opening the draft.");
}

void CacheExplorer::attachLiveObservation(LiveObservation* observation) {
    liveObservation_ = observation;
    follow_ = {};
    followSnapshot_ = {};
    followAuthority_.reset();
    followMessage_.clear();
    followTile_.reset();
    pendingFollowTile_.reset();
}

void CacheExplorer::detachFollow() {
    explorerTabs_.detachFollow();
    follow_.detach();
    followTile_.reset();
    pendingFollowTile_.reset();
    followMessage_.clear();
}

void CacheExplorer::resumeFollow() {
    if (!liveObservation_) return;
    follow_.resume(liveObservation_->refresh());
    followMessage_.clear();
    followTile_.reset();
}

// Called with the same locked status used for document badges. Never offer
// authority over a newer revision than the one our presenter actually showed.
void CacheExplorer::observeFollowAuthority(const Json& status) {
    followAuthority_.reset();
    const auto& selection = state_.selection;
    const bool world = editableRegionDocuments_.contains(selection.key) && selection.regionId >= 0;
    auto name = documentDraftName(selection);
    if (world) {
        name.reset();
        for (const auto& [candidate, summary] : status.at("drafts").items()) {
            if (summary.at("delivered") || summary.at("target").at("type") != "world") continue;
            const auto& regions = summary.at("target").at("regions");
            if (std::ranges::find(regions,Json(selection.regionId)) != regions.end()) {
                name = candidate;
                break;
            }
        }
    }
    if (!name) return;
    const auto& drafts = status.at("drafts");
    const auto item = drafts.find(*name);
    if (item == drafts.end() || item->at("delivered")) return;

    auto claim = FollowAuthority::displayed(selection.key,*name,*item,
        world ? std::optional<std::uint16_t>(selection.regionId) : std::nullopt);
    if (status.at("local_editor") == claim.owner) {
        // The first accepted manual edit takes authority in the workspace.
        // Pin it before a newer observation can switch to another agent.
        if (follow_.active && follow_.key == selection.key && follow_.active->draft == *name) {
            detachFollow();
            pinCurrentDocument();
        }
        for (const auto& agent : status.at("agents")) {
            const auto& recipient = agent.at("agent").get_ref<const std::string&>();
            if (recipient != claim.owner) claim.recipients.push_back(recipient);
        }
        if (claim.recipients.empty()) return;
    }
    if (pendingDefinitionTransaction_ || pendingViewportEdit(state_)) return;
    if (world) {
        if (sharedDraft_ != *name || sharedRenderedRegion_ != selection.regionId ||
            sharedRevision_ != claim.revision) return;
    } else if (isModelDraft(selection)) {
        if (sharedModelName_ != *name || state_.studioModelRevision != claim.revision) return;
    } else if (const auto it = sharedDefinitions_.find(selection.key); it != sharedDefinitions_.end()) {
        if (!it->second.fresh || it->second.revision != claim.revision) return;
    } else if (const auto it = auxiliaryDocuments_.find(selection.key); it != auxiliaryDocuments_.end()) {
        if (!it->second.fresh || it->second.revision != claim.revision) return;
    } else return;
    followAuthority_ = std::move(claim);
}

void CacheExplorer::updateFollow(forge::live::Workspace& workspace, const Json& status) {
    if (!follow_.ready(followSnapshot_.refreshId) || !followSnapshot_.error.empty()) return;
    if (follow_.active && follow_.key != state_.selection.key) {
        detachFollow();
        return;
    }
    // Finish or reject a local edit against its original document.
    if (pendingDefinitionTransaction_ || pendingViewportEdit(state_) ||
        studioRequestedNativeModel_ || studioRequestedModelDraft_ ||
        ImGui::IsAnyItemActive()) return;
    const auto* agent = followSnapshot_.mostRecent(follow_.preferredAgent);
    if (!agent) {
        if (follow_.active) {
            leaveFollowDocument();
            follow_.release();
            followTile_.reset();
            pendingFollowTile_.reset();
        }
        return;
    }
    const auto& draft = *agent->draft;
    const auto& drafts = status.at("drafts");
    const auto item = drafts.find(draft.name);
    if (item == drafts.end() || item->at("delivered") || item->at("generation") != draft.generation)
        return;
    const auto& agents = status.at("agents");
    if (std::none_of(agents.begin(),agents.end(),[&](const Json& current) {
            return current.at("agent") == agent->name && current.at("connected") &&
                   current.at("active_draft") == draft.name;
        })) return;

    const auto region = followedRegion(draft.regions,draft.workingTile);
    const FollowDocument next{agent->name,draft.name,draft.generation,region,followSnapshot_.resyncEpoch};
    if (follow_.active != next) {
        CacheSelection selection;
        try {
            if (workspace.modelRevision(draft.name)) {
                selection.type = T::Model;
                selection.label = draft.name;
                selection.key = "forge/shared-model/" + draft.name;
            } else if (workspace.definitionRevision(draft.name)) {
                selection = bindDefinitionDraft(draft.name,workspace.definitionInspection(draft.name));
            } else if (item->at("target").at("type") == "world") {
                if (!region) throw std::runtime_error("The world draft has no active region");
                const auto* node = assetnav::find(state_.rootNode,{eld::asset::AssetKind::Region,*region});
                if (!node) throw std::runtime_error("The active region is absent from the cache index");
                selection = assetnav::selection(*node);
                editableRegionDocuments_.insert(selection.key);
            } else {
                auto previous = state_.selection;
                selectAuxiliaryDraft(workspace,draft.name,item->at("target"));
                selection = std::exchange(state_.selection,std::move(previous));
            }
        } catch (const std::exception& error) {
            followMessage_ = error.what();
            return;
        }
        selectFollowDocument(selection);
        follow_.key = selection.key;
        follow_.active = next;
        followMessage_.clear();
        followTile_.reset();
        pendingFollowTile_.reset();
    }
    if (region && followTile_ != draft.workingTile)
        pendingFollowTile_ = followTile_ = draft.workingTile;
}

bool CacheExplorer::renderObservedMessage() {
    const auto& selected = state_.selection;
    if (!selected.key.starts_with(ObservedMessagePrefix)) return false;
    ImGui::Spacing();
    ImGui::TextUnformatted(selected.type == T::Message ? "Message" : "Message animation");
    ImGui::Separator();
    ImGui::TextWrapped("%s",selected.name.c_str());
    if (selected.definitionId >= 0) ImGui::Text("Definition #%d",selected.definitionId);
    else ImGui::TextUnformatted("New definition");
    const auto doc = documentSaveStates_.find(selected.name);
    if (doc != documentSaveStates_.end())
        ImGui::Text("Revision %llu",static_cast<unsigned long long>(doc->second.revision));
    else ImGui::TextDisabled("Draft no longer active");
    ImGui::TextWrapped("Read only. This cache format has no editable fields for this record.");
    return true;
}

void CacheExplorer::focusFollowRegion() {
    if (!pendingFollowTile_ || !state_.activeMap) return;
    const auto [x,y,plane] = *pendingFollowTile_;
    auto& map = *state_.activeMap;
    const auto dx = x - map.worldBaseX(), dy = y - map.worldBaseY();
    if (dx < 0 || dx >= 64 || dy < 0 || dy >= 64 || plane < 0 || plane >= 4) return;
    state_.mapPlane = plane;
    map.cameraOffset = map.tilePoint(plane,{dx,dy});
    map.cameraOffset.y -= map.averagePlaneHeights[plane];
    state_.mapViewportDirty = true;
    pendingFollowTile_.reset();
}

void CacheExplorer::transferAuthority(const FollowAuthority& claim, const std::string& assignee) {
    if (state_.selection.key != claim.key || !authoringHost_) return;
    try {
        if (!authoringHost_->tryAccess([&](auto& workspace) {
            const auto session = workspace.localEditorSession();
            const auto change = workspace.status().at("change").template get<std::uint64_t>();
            const auto result = workspace.run(claim.request(session,change,assignee));
            if (!result.value("ok",false))
                throw std::runtime_error(result.value("message","Handoff declined"));
        })) throw std::runtime_error("Forge is busy. Check the draft and try again.");
        detachFollow();
        pinCurrentDocument();
        const auto controller = assignee.empty() ? std::string("You control") : assignee + " controls";
        followMessage_ = controller + (claim.region ? " this region" : " this draft");
    } catch (const std::exception& error) {
        followMessage_ = error.what();
    }
}

void CacheExplorer::renderFollowControls() {
    if (!liveObservation_ || !authoringHost_) return;
    if (ImGui::GetWindowWidth() - ImGui::GetItemRectMax().x + ImGui::GetWindowPos().x > 425.f)
        ImGui::SameLine();

    const bool refreshing = follow_.enabled && !follow_.ready(followSnapshot_.refreshId);
    const bool offline = !followSnapshot_.error.empty();
    const auto label = follow_.active ? "Following " + follow_.active->agent
        : follow_.preferredAgent.empty() ? std::string("Most recent agent") : follow_.preferredAgent;
    ImGui::SetNextItemWidth(188.f);
    if (ImGui::BeginCombo("##FollowAgent",label.c_str())) {
        if (ImGui::Selectable("Most recent agent",follow_.preferredAgent.empty())) {
            follow_.preferredAgent.clear();
            resumeFollow();
        }
        for (const auto& agent : followSnapshot_.agents) {
            if (agent.name == followSnapshot_.localEditor) continue;
            ImGui::PushID(agent.name.c_str());
            const auto detail = !agent.connected ? "offline" : agent.draft ? agent.draft->name : "idle";
            if (ImGui::Selectable((agent.name + "  ·  " + detail).c_str(),agent.name == follow_.preferredAgent)) {
                follow_.preferredAgent = agent.name;
                resumeFollow();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                ImGui::Text("%s · %s",agent.name.c_str(),agent.role.c_str());
                if (!agent.operation.empty()) ImGui::TextUnformatted(agent.operation.c_str());
                for (const auto& event : agent.activity) {
                    ImGui::Text("%s · %s",event.asset.c_str(),event.operation.c_str());
                    if (!event.diagnostic.empty()) ImGui::TextWrapped("%s",event.diagnostic.c_str());
                }
                ImGui::EndTooltip();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (follow_.enabled) {
        if (ImGui::Button("Detach")) detachFollow();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Keep this document open while the agent works");
    } else {
        if (ImGui::Button("Follow")) resumeFollow();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Resume from the latest agent snapshot (F8)");
    }
    if (followAuthority_ && followAuthority_->key == state_.selection.key && !refreshing && !offline) {
        const auto& claim = *followAuthority_;
        const auto id = claim.draft + "/" + std::to_string(claim.revision) + "/" +
            std::to_string(claim.generation) + "/" + claim.key;
        // A mouse release over an updated revision must not approve it.
        ImGui::PushID(id.c_str());
        ImGui::SameLine();
        if (claim.recipients.empty()) {
            if (ImGui::Button(claim.region ? "Take over region" : "Take over")) transferAuthority(claim);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Take control from %s · %s · revision %llu · generation %llu",
                claim.owner.c_str(),claim.draft.c_str(),static_cast<unsigned long long>(claim.revision),
                static_cast<unsigned long long>(claim.generation));
        } else {
            if (ImGui::Button("Hand off…")) ImGui::OpenPopup("##HandOff");
            if (ImGui::BeginPopup("##HandOff")) {
                if (claim.region) ImGui::Text("Hand off region #%u",unsigned(*claim.region));
                else ImGui::Text("Hand off draft %s",claim.draft.c_str());
                ImGui::TextDisabled("Revision %llu · generation %llu",
                    static_cast<unsigned long long>(claim.revision),
                    static_cast<unsigned long long>(claim.generation));
                ImGui::Separator();
                for (const auto& recipient : claim.recipients) {
                    if (ImGui::MenuItem(recipient.c_str())) transferAuthority(claim,recipient);
                }
                ImGui::EndPopup();
            }
        }
        ImGui::PopID();
    }
    const char* message = offline ? followSnapshot_.error.c_str()
        : refreshing ? "Refreshing…" : !followMessage_.empty() ? followMessage_.c_str()
        : follow_.enabled && !follow_.active ? "Waiting for agent" : nullptr;
    if (message) {
        ImGui::SameLine();
        ImGui::TextWrapped("%s",message);
    }
}

} // namespace eld::elforge
