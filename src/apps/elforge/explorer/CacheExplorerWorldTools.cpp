#include "explorer/CacheExplorer.h"

#include <algorithm>
#include <stdexcept>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include "command/CommandSequence.h"
#include "live/LiveWorkspace.h"
#include "world/WorldSelection.h"

namespace eld::elforge {
namespace {

using namespace forge;
using Json = nlohmann::json;
using Layer = world::TerrainLayerPosition;
using RegionId = assets::region::RegionId;

struct Actions {
    std::vector<Command> commands;
    Json management;
    void submit(WorldCommand command) { commands.emplace_back(std::move(command)); }
};

void sync(WorldInspector& tools, RegionId region, int plane, const std::optional<Layer>& picked,
          const std::string& draft, std::uint64_t revision) {
    if (tools.draft != draft) {
        tools = {};
        tools.draft = draft;
    }
    if (tools.region != region || tools.scenePlane != plane) {
        tools.region = region;
        tools.scenePlane = plane;
        tools.area = {(region >> 8) * 64 + 32, (region & 255) * 64 + 32, 1, 1, plane};
        tools.followPick = true;
        tools.lastPick.reset();
        tools.scope = 0;
        tools.group.reset();
        tools.selection.clear();
        tools.routeEnd = {tools.area.x, tools.area.y};
        tools.additionalRegion = region < 65280 ? region + 256 : region - 256;
        tools.route.clear();
    }
    if (tools.revision != revision || tools.lastPick != picked) tools.route.clear();
    tools.revision = revision;
    tools.lastPick = picked;
    if (tools.followPick && picked) {
        tools.area.x = picked->x;
        tools.area.y = picked->y;
        tools.area.plane = picked->sourcePlane;
    }
}

std::vector<RegionId> areaFields(WorldInspector& tools, const WorldInspection& inspection) {
    const auto& target = inspection.session().target();
    auto& area = tools.area;
    if (ImGui::CollapsingHeader("Area & layers", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::Checkbox("Follow picked tile", &tools.followPick) && tools.followPick && tools.lastPick) {
            area.x = tools.lastPick->x;
            area.y = tools.lastPick->y;
            area.plane = tools.lastPick->sourcePlane;
        }
        int xy[]{area.x, area.y};
        int size[]{area.width, area.height};
        if (ImGui::InputInt2("East / north", xy)) {
            area.x = xy[0];
            area.y = xy[1];
            tools.followPick = false;
        }
        if (ImGui::InputInt2("Tile count", size)) {
            area.width = size[0];
            area.height = size[1];
        }
        if (ImGui::SliderInt("Source plane", &area.plane, 0, 3, "%d", ImGuiSliderFlags_AlwaysClamp))
            tools.followPick = false;
        if (ImGui::SmallButton("One tile")) area.width = area.height = 1;
        ImGui::SameLine();
        if (ImGui::SmallButton("Whole region")) {
            area = {(*tools.region >> 8) * 64, (*tools.region & 255) * 64, 64, 64, area.plane};
            tools.followPick = false;
        }
    }
    try {
        auto regions = regionsInArea(area);
        ImGui::TextDisabled("%d x %d at %d, %d  /  layer %d", area.width, area.height, area.x, area.y, area.plane);
        for (auto id : regions) {
            if (std::ranges::find(target.regions,id) == target.regions.end()) {
                ImGui::TextWrapped("Add region %u in Shared regions to edit this area.", unsigned(id));
                if (ImGui::SmallButton("Use missing ID")) tools.additionalRegion = id;
                return {};
            }
            if (!inspection.world().loaded(id)) {
                ImGui::TextWrapped("Region %u needs terrain. Create or import this region first.",unsigned(id));
                return {};
            }
        }
        return regions;
    } catch (const std::exception& error) {
        ImGui::TextWrapped("%s", error.what());
        return {};
    }
}

void inspectTile(WorldInspector& tools, const WorldInspection& inspection, Actions& actions, bool enabled) {
    if (!ImGui::CollapsingHeader("Tile & collision")) return;
    const auto x = tools.area.x, y = tools.area.y, layer = tools.area.plane;
    // The first tile in the area is always the query origin. Collision and
    // routing use its effective movement plane even on a bridge.
    try {
        const auto tile = inspection.tile({x,y,layer},{.5f,.5f});
        const auto scene = tile.at("effective_plane").get<int>();
        const auto flags = tile.at("native_flags").get<int>();
        const auto& corners = tile.at("corner_elevations");
        ImGui::Text("Source %d  /  movement %d  /  %s", layer, scene,
                    tile.at("blocked").get<bool>() ? "blocked" : "open");
        ImGui::Text("SW %.2f    SE %.2f", corners[0].get<double>(),corners[1].get<double>());
        ImGui::Text("NW %.2f    NE %.2f", corners[3].get<double>(),corners[2].get<double>());
        ImGui::Text("Underlay %s    Overlay %s", tile.at("underlay").dump().c_str(),tile.at("overlay").dump().c_str());
        ImGui::Text("Flags %d   Shape %d   Turn %d", flags, tile.at("shape").get<int>(),tile.at("rotation").get<int>());
        const int solid = assets::region::tileFlagMask(assets::region::TileFlag::Solid);
        bool blocked = (flags & solid) != 0;
        ImGui::BeginDisabled(!enabled || (flags ^ solid) > 32);
        if (ImGui::Checkbox("Solid terrain on this tile", &blocked))
            actions.submit(EditSurface{SurfaceOperation::SetFlags, WorldArea{x,y,1,1,layer}, flags ^ solid});
        ImGui::EndDisabled();
        if (flags == 32) ImGui::TextWrapped("Flag 32 cannot be combined with other native flags.");
        if (ImGui::SmallButton("Copy flags to area tool")) {
            tools.flags = flags;
            tools.surface = 5;
        }
        if (ImGui::InputInt2("Route end", tools.routeEnd.data())) tools.route.clear();
        if (ImGui::Button("Test path")) {
            const auto path = inspection.path({x,y,scene},{tools.routeEnd[0],tools.routeEnd[1],scene});
            tools.route = path.at("status").get<std::string>() + "  /  " + path.at("steps").dump() +
                          " steps, " + path.at("turns").dump() + " turns";
        }
        if (!tools.route.empty()) ImGui::TextWrapped("%s",tools.route.c_str());
    } catch (const std::exception& error) {
        tools.route.clear();
        ImGui::TextWrapped("%s",error.what());
    }
}

void surfaceFields(WorldInspector& tools, int& floor, Actions& actions, bool enabled) {
    if (!ImGui::CollapsingHeader("Surfaces & flags")) return;
    ImGui::BeginDisabled(!enabled);
    constexpr const char* choices[]{"Underlay", "Overlay", "Clear", "Shape", "Rotate", "Flags"};
    ImGui::Combo("Layer edit", &tools.surface, choices, IM_ARRAYSIZE(choices));
    const auto operation = static_cast<SurfaceOperation>(tools.surface);
    int value = 0;
    switch (operation) {
    case SurfaceOperation::PaintUnderlay:
    case SurfaceOperation::PaintOverlay:
        ImGui::InputInt("Floor ID", &floor, 0, 0);
        value = floor;
        break;
    case SurfaceOperation::ClearSurface:
        ImGui::Combo("Remove", &tools.clear, "Both layers\0Underlay\0Overlay\0");
        value = tools.clear;
        break;
    case SurfaceOperation::SetShape:
        ImGui::SliderInt("Shape", &tools.shape, 0, 11);
        value = tools.shape;
        break;
    case SurfaceOperation::RotateSurface:
        ImGui::SliderInt("Quarter turns", &tools.turns, 1, 3);
        value = tools.turns;
        break;
    case SurfaceOperation::SetFlags:
        ImGui::SliderInt("Native flags", &tools.flags, 0, 32);
        ImGui::TextWrapped("Replaces every flag in the area. Solid 1, bridge 2, roof 4, force ground 8, low memory 16.");
        value = tools.flags;
        break;
    }
    ImGui::PushID(std::to_string(tools.revision).c_str());
    if (ImGui::Button("Apply to area")) actions.submit(EditSurface{operation, tools.area, value});
    ImGui::PopID();
    ImGui::EndDisabled();
}

void copyLayer(WorldInspector& tools, Actions& actions, bool enabled) {
    if (!ImGui::CollapsingHeader("Copy terrain layer")) return;
    const auto layer = tools.area.plane;
    ImGui::TextWrapped("Copies heights, floors and flags from all of layer %d in region %u. Objects stay in place.",
                       layer, unsigned(*tools.region));
    ImGui::SliderInt("Destination", &tools.copyDestination, 0, 3, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::BeginDisabled(!enabled || layer == tools.copyDestination);
    ImGui::PushID(std::to_string(tools.revision).c_str());
    if (ImGui::Button("Copy whole layer...")) ImGui::OpenPopup("Copy layer");
    if (ImGui::BeginPopup("Copy layer")) {
        ImGui::Text("Replace region %u layer %d with layer %d?", unsigned(*tools.region), tools.copyDestination, layer);
        if (ImGui::Button("Replace layer")) {
            actions.submit(CopyPlane{*tools.region, layer, tools.copyDestination});
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopID();
    ImGui::EndDisabled();
}

void placementFields(WorldInspector& tools, const WorldSession& session, std::span<const RegionId> regions,
                     const std::optional<Placement>& pick, studio::EditorSession& capture,
                     Actions& actions, bool enabled) {
    const bool open = ImGui::CollapsingHeader("Placements & groups");
    if (open) {
        ImGui::Combo("Select by", &tools.scope, "Picked object\0Area anchors\0Group\0Saved selection\0");
        if (tools.scope == 1) {
            ImGui::Checkbox("Filter by definition", &tools.filter);
            if (tools.filter) ImGui::InputInt("Definition", &tools.definition, 0, 0);
        } else if (tools.scope == 2) {
            const auto& groups = session.groups();
            const auto name = [&](PlacementGroupId id) {
                return groups.at(id).name + "  #" + std::to_string(static_cast<std::uint64_t>(id));
            };
            const auto current = tools.group && groups.contains(*tools.group) ? name(*tools.group) : "Choose group";
            if (ImGui::BeginCombo("Group",current.c_str())) {
                for (const auto& [id, group] : groups)
                    if (ImGui::Selectable(name(id).c_str(),tools.group == id)) tools.group = id;
                ImGui::EndCombo();
            }
        } else if (tools.scope == 3) {
            if (ImGui::BeginCombo("Selection",tools.selection.empty() ? "Choose selection" : tools.selection.c_str())) {
                for (const auto& [name, count] : session.selectionCounts())
                    if (count.placements && ImGui::Selectable(name.c_str(),tools.selection == name)) tools.selection = name;
                ImGui::EndCombo();
            }
        }
    }
    capture.selection.clear();
    const auto& area = tools.area;
    Layer pivot{area.x,area.y,area.plane};
    std::vector<PlacementId> ids;
    std::size_t count = 0;
    if (tools.scope == 0 && pick) {
        ids.push_back(pick->id);
        pivot = WorldSession::anchor(*pick);
        if (open) {
            ImGui::Text("ID %llu   Definition %u", static_cast<unsigned long long>(pick->id),
                        unsigned(pick->spawn.definitionId));
            if (const auto* group = session.groupFor(pick->id)) {
                ImGui::TextWrapped("Member of %s",group->name.c_str());
                if (ImGui::SmallButton("Select entire group")) {
                    tools.group = group->id;
                    tools.scope = 2;
                    return;
                }
            }
        }
    } else if (tools.scope == 1 && (!tools.filter || (tools.definition >= 0 && tools.definition <= UINT16_MAX))) {
        std::optional<std::uint16_t> filter;
        if (tools.filter) filter = static_cast<std::uint16_t>(tools.definition);
        for (auto id : regions) appendLocationAnchors(ids,session,id,area,filter);
    } else if (tools.scope == 2 && tools.group && session.groups().contains(*tools.group)) {
        const auto& group = session.groups().at(*tools.group);
        ids = group.members;
        pivot = group.pivot;
    } else if (tools.scope == 3) {
        const auto selections = session.selectionCounts();
        if (selections.contains(tools.selection)) count = selections.at(tools.selection).placements;
    }
    if (tools.scope != 3) count = ids.size();
    if (count <= 64) {
        for (auto id : ids) {
            const auto value = session.find(id);
            if (!value) {
                capture.selection.clear();
                count = 0;
                break;
            }
            capture.selection.push_back({value->region,static_cast<std::uint64_t>(id)});
        }
    }
    if (!open) return;
    ImGui::Text("%zu selected  /  pivot %d, %d, %d", count,pivot.x,pivot.y,pivot.sourcePlane);
    if (!count) {
        ImGui::TextWrapped("Pick an object, choose an area with anchors, or select a group.");
        return;
    }
    constexpr const char* operations[]{"Move", "Rotate", "Duplicate", "Group", "Ungroup", "Replace", "Remove"};
    ImGui::Combo("Action", &tools.operation, operations, IM_ARRAYSIZE(operations));
    constexpr PlacementOperation edits[]{PlacementOperation::Move,PlacementOperation::Rotate,
        PlacementOperation::Duplicate,PlacementOperation::Group,PlacementOperation::Ungroup,
        PlacementOperation::Remove};
    const bool replace = tools.operation == 5;
    const bool shift = tools.operation == 0 || tools.operation == 2;
    const bool rotate = tools.operation == 1 || tools.operation == 2;
    bool valid = enabled;
    auto destination = pivot;
    if (shift) {
        ImGui::InputInt2("Move by", tools.offset.data());
        if (tools.offset[0] < -pivot.x || tools.offset[1] < -pivot.y ||
            tools.offset[0] >= 16384 - pivot.x || tools.offset[1] >= 16384 - pivot.y) {
            ImGui::TextWrapped("Destination outside the native grid.");
            valid = false;
        } else {
            destination.x += tools.offset[0];
            destination.y += tools.offset[1];
        }
    }
    if (rotate) ImGui::SliderInt("Turns", &tools.rotation, 0, 3, "%d", ImGuiSliderFlags_AlwaysClamp);
    if (tools.operation == 3) {
        ImGui::InputText("Group name", tools.label.data(), tools.label.size());
        valid &= count >= 2 && tools.label[0];
        if (count < 2) ImGui::TextWrapped("A group needs at least two placements.");
    }
    if (tools.operation == 4) ImGui::TextWrapped("Dissolves each group containing a selected member.");
    if (replace) {
        ImGui::InputInt("New definition", &tools.replacement, 0, 0);
        valid &= tools.replacement >= 0 && tools.replacement <= UINT16_MAX;
    }
    ImGui::BeginDisabled(!valid);
    ImGui::PushID(std::to_string(tools.revision).c_str());
    bool apply = false;
    if (tools.operation == 6) {
        if (ImGui::Button("Remove objects...")) ImGui::OpenPopup("Remove objects");
        if (ImGui::BeginPopup("Remove objects")) {
            ImGui::Text("Remove %zu placements?",count);
            if (ImGui::Button("Confirm removal")) {
                apply = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    } else apply = ImGui::Button("Apply to selection");
    ImGui::PopID();
    ImGui::EndDisabled();
    if (!apply) return;
    const std::string name = tools.scope == 3 ? tools.selection : "studio-selection";
    if (tools.scope != 3) {
        SelectWorld selection{WorldSelectionKind::Locations,name,area};
        if (tools.scope == 1) {
            if (tools.filter) selection.definition = static_cast<std::uint16_t>(tools.definition);
        } else {
            for (auto id : ids) selection.placementIds.push_back(static_cast<std::uint64_t>(id));
        }
        actions.submit(std::move(selection));
    }
    if (replace) actions.submit(ReplaceLocations{name,static_cast<std::uint16_t>(tools.replacement)});
    else actions.submit(EditPlacements{edits[tools.operation == 6 ? 5 : tools.operation],name,pivot,
                                      destination,rotate ? tools.rotation : 0,tools.label.data()});
}

void sharedFields(WorldInspector& tools, live::Workspace& workspace, const WorldTarget& target,
                  Actions& actions, bool enabled) {
    if (!ImGui::CollapsingHeader("Shared regions")) return;
    const auto status = workspace.status();
    const auto& draft = status.at("drafts").at(tools.draft);
    const auto owner = draft.at("owner").get<std::string>();
    const auto& reservations = draft.at("reservations");
    ImGui::TextWrapped("Owner %s  /  %zu editable regions",owner.c_str(),target.regions.size());
    for (auto id : target.regions) {
        const auto key = std::to_string(id);
        const auto assignee = reservations.value(key,"unassigned");
        ImGui::Text("%s %u   %s",id == tools.region ? ">" : " ",unsigned(id),assignee.c_str());
    }
    if (owner != status.at("local_editor").get<std::string>()) {
        ImGui::TextWrapped("Take control of this world to change its regions or permissions.");
        return;
    }
    ImGui::BeginDisabled(!enabled);
    ImGui::InputInt("Region ID", &tools.additionalRegion, 1, 256);
    ImGui::BeginDisabled(tools.additionalRegion < 0 || tools.additionalRegion > UINT16_MAX ||
                         std::ranges::find(target.regions,tools.additionalRegion) != target.regions.end());
    if (ImGui::Button("Add existing region"))
        actions.management = {{"op","expand_world"},{"regions",Json::array({unsigned(tools.additionalRegion)})}};
    ImGui::EndDisabled();
    bool enforce = draft.at("reservations_enabled");
    if (ImGui::Checkbox("Enforce reservations", &enforce))
        actions.management = {{"op","reservations"},{"enabled",enforce}};
    if (tools.assignee.empty()) tools.assignee = owner;
    if (ImGui::BeginCombo("Assign to",tools.assignee.c_str())) {
        for (const auto& agent : status.at("agents")) {
            const auto name = agent.at("agent").get<std::string>();
            if (ImGui::Selectable(name.c_str(),name == tools.assignee)) tools.assignee = name;
        }
        ImGui::EndCombo();
    }
    const auto id = *tools.region;
    if (ImGui::Button("Reserve region"))
        actions.management = {{"op","reserve_region"},{"region",id},{"assignee",tools.assignee}};
    ImGui::SameLine();
    ImGui::BeginDisabled(!reservations.contains(std::to_string(id)));
    if (ImGui::Button("Release")) actions.management = {{"op","reserve_region"},{"region",id},{"assignee",nullptr}};
    ImGui::EndDisabled();
    const auto policy = draft.at("history_policy");
    int current = policy == "personal" ? 0 : policy == "collaborative" ? 1 : 2;
    constexpr const char* policies[]{"personal","collaborative","owner_only"};
    if (ImGui::Combo("History", &current, "Personal\0Shared\0Owner only\0"))
        actions.management = {{"op","history_policy"},{"policy",policies[current]}};
    ImGui::EndDisabled();
}

} // namespace

void CacheExplorer::renderWorldInspectorTools() {
    auto& editor = state_.worldEditor;
    if (!editor.draftOpen || !state_.activeMap) return;
    const auto region = state_.activeMap->indexEntry.regionId;
    auto& tools = worldInspector_;
    const auto draw = [&](const WorldInspection& inspection, live::Workspace* workspace) {
        const auto& session = inspection.session();
        const auto& target = session.target();
        const auto pick = state_.selectedMapLocationOrdinal
            ? session.placementAt(region,*state_.selectedMapLocationOrdinal) : std::nullopt;
        auto tile = selectedWorldTile();
        if (pick) tile = WorldSession::anchor(*pick);
        const auto generation = workspace ? sharedRevision_ : session.generation();
        const bool changed = tools.region && (tools.region != region || tools.revision != generation ||
            tools.scenePlane != int(state_.mapPlane) || (workspace && tools.draft != sharedDraft_));
        sync(tools, region, int(state_.mapPlane), tile, workspace ? sharedDraft_ : "", generation);
        // A press can outlive its revision when another participant edits
        // while the mouse is down. Disable mutation controls for the change
        // frame to cancel the active item before accepting another press.
        const bool enabled = !changed && !followingAgent() && !state_.worldClick && !state_.paintStroke &&
            !state_.objectDrag && !editor.pendingStroke && !editor.gesture.stroke() && !editor.livePreviewVisible;
        Actions actions;
        ImGui::PushID("WorldInspector");
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * .55f);
        const auto previous = tools.area;
        const auto regions = areaFields(tools, inspection);
        if (previous.x != tools.area.x || previous.y != tools.area.y || previous.plane != tools.area.plane)
            tools.route.clear();
        const bool ready = enabled && !regions.empty();
        if (!regions.empty()) inspectTile(tools, inspection, actions, ready);
        surfaceFields(tools, worldEditValue_, actions, ready);
        copyLayer(tools, actions, ready);
        auto capture = studio_;
        placementFields(tools, session, regions, pick, capture, actions, ready);
        ImGui::PopItemWidth();
        auto generated = tools.procedural.render(tools.area,session,capture,ready);
        if (!generated.empty()) actions.commands = std::move(generated);
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * .55f);
        if (workspace) sharedFields(tools,*workspace,target,actions,enabled);
        ImGui::PopItemWidth();
        ImGui::PopID();

        if (!enabled || (actions.commands.empty() && actions.management.is_null())) return;
        // Assemble the entire selection/edit before changing the workspace.
        // A successful edit may replace the referenced WorldInspection.
        const auto key = "editor-world-" + std::to_string(generation) + "-" + std::to_string(++studioDraftSerial_);
        const bool management = !actions.management.is_null();
        if (workspace) {
            Json result;
            if (management) {
                actions.management.update({{"session",sharedSession_},{"draft",sharedDraft_},
                                            {"revision",generation},{"id",key}});
                result = workspace->run(actions.management);
            } else {
                result = workspace->applyWorld(sharedSession_, sharedDraft_, generation, key,
                                               CommandSequence{target,std::move(actions.commands)});
            }
            if (!result.value("ok",false)) throw std::runtime_error(result.value("message","World edit rejected"));
            sharedRenderedRegion_.reset();
        } else {
            worldSession_->execute(CommandSequence{target,std::move(actions.commands)});
            refreshWorldDraft();
        }
        studio_.selection.clear();
        state_.selectedMapLocationOrdinal.reset();
        tools.route.clear();
        editor.status = management ? "Shared world updated" : "Applied as one world edit";
    };
    try {
        if (authoringHost_) {
            if (!authoringHost_->tryAccess([&](live::Workspace& workspace) {
                const auto current = workspace.worldRevision(region);
                if (!current || current->name != sharedDraft_ || current->revision != sharedRevision_ ||
                    current->previewRevision != sharedPreviewRevision_ || sharedRenderedRegion_ != region) {
                    ImGui::TextDisabled("Updating world preview...");
                    return;
                }
                draw(workspace.worldInspection(current->name),&workspace);
            })) ImGui::TextDisabled("Forge is busy...");
        } else if (worldSession_) draw(*worldSession_,nullptr);
    } catch (const std::exception& error) {
        editor.status = error.what();
    }
}

} // namespace eld::elforge
