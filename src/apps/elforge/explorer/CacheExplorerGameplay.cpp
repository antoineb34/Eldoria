#include "explorer/CacheExplorer.h"
#include "apps/content/NpcContent.h"
#include "live/LiveWorkspace.h"
#include "ui/NativeIdPicker.h"

#include <imgui.h>
#include <algorithm>
#include <limits>

namespace eld::elforge {
namespace {
using Json=nlohmann::json;

const Json* byId(const Json& object,const char* field,std::uint32_t id) {
    if (!object.contains(field)) return nullptr;
    const auto& rows=object.at(field);
    const auto it=std::find_if(rows.begin(),rows.end(),[&](const auto& row){return row.at("id")==id;});
    return it==rows.end()?nullptr:&*it;
}

bool integerField(Json& object,const char* key,const char* label,std::int64_t fallback) {
    std::int64_t value=object.contains(key)?object.at(key).get<std::int64_t>():fallback;
    ImGui::SetNextItemWidth(std::max(110.f,ImGui::GetContentRegionAvail().x*.45f));
    if (!ImGui::InputScalar(label,ImGuiDataType_S64,&value)) return false;
    object[key]=value;
    return true;
}

void animationField(Json& appearance,const char* key,const char* label,
                    eld::asset::Assets& assets, bool nullable=true) {
    ImGui::TextUnformatted(label);
    std::optional<std::uint16_t> value;
    if (appearance.contains(key)) value=appearance.at(key).get<std::uint16_t>();
    if (ui::nativeIdPicker(key,"Sequence",[&]{return assets.sequences.listIds();},value,nullable,[](auto){})) {
        if (value) appearance[key]=*value;
        else appearance.erase(key);
    }
}

void npcFields(GameplayNpcForm& form, const Json& rules, const Json& appearance,
               eld::asset::Assets& assets) {
    const eld::game::NpcDefinition defaults;
    if (ImGui::TreeNodeEx("Combat",ImGuiTreeNodeFlags_DefaultOpen)) {
        integerField(form.rule,"health","Health",defaults.maxHealth);
        integerField(form.rule,"defence_level","Defence level",defaults.defenceLevel);
        integerField(form.rule,"stab_defence","Stab defence",defaults.stabDefence);
        integerField(form.rule,"attack_roll","Attack roll",defaults.attackRoll);
        integerField(form.rule,"max_hit","Maximum hit",defaults.maxHit);
        integerField(form.rule,"attack_ticks","Attack interval (ticks)",defaults.attackTicks);
        integerField(form.rule,"retaliation_ticks","Retaliation (ticks)",defaults.retaliationDelayTicks);
        ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("Behavior",ImGuiTreeNodeFlags_DefaultOpen)) {
        integerField(form.rule,"leash","Leash radius",defaults.leashRadius);
        integerField(form.rule,"wander_radius","Wander radius",defaults.wanderRadius);
        integerField(form.rule,"wander_ticks","Wander interval (ticks)",defaults.wanderTicks);
        integerField(form.rule,"death_ticks","Death duration (ticks)",defaults.deathTicks);
        integerField(form.rule,"respawn_ticks","Respawn delay (ticks)",defaults.respawnTicks);
        ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("Animation bindings",ImGuiTreeNodeFlags_DefaultOpen)) {
        animationField(form.appearance,"attack","Attack",assets);
        animationField(form.appearance,"block","Block",assets);
        animationField(form.appearance,"death","Death",assets);
        ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("Loot",ImGuiTreeNodeFlags_DefaultOpen)) {
        bool hasLoot=form.rule.contains("loot");
        if (ImGui::Checkbox("Drop item",&hasLoot)) {
            if (hasLoot) form.rule["loot"]={{"item",0},{"quantity",1}};
            else form.rule.erase("loot");
        }
        if (hasLoot) {
            auto& loot=form.rule.at("loot");
            const auto id=loot.at("item").get<std::int64_t>();
            const auto itemLabel=[&](std::uint32_t itemId) {
                std::string name="Gameplay item #"+std::to_string(itemId);
                if (const auto* binding=byId(appearance,"items",itemId)) {
                    const auto nativeItem=binding->at("native").get<std::uint16_t>();
                    if (const auto def=assets.items.find(nativeItem))
                        name=def->name+" · #"+std::to_string(itemId);
                }
                return name;
            };
            const auto label=id>0 && id<=std::numeric_limits<std::uint32_t>::max()
                ? itemLabel(static_cast<std::uint32_t>(id)) : std::string("Choose item");
            ImGui::SetNextItemWidth(-1.f);
            if (ImGui::BeginCombo("##GameplayLoot",label.c_str())) {
                if (rules.contains("items")) for (const auto& item:rules.at("items")) {
                    auto itemId=item.at("id").get<std::uint32_t>();
                    auto name=itemLabel(itemId);
                    name+="###loot"+std::to_string(itemId);
                    if (ImGui::Selectable(name.c_str(),id==itemId)) loot["item"]=itemId;
                }
                ImGui::EndCombo();
            }
            integerField(loot,"quantity","Quantity",1);
        }
        ImGui::TreePop();
    }
}

void itemFields(GameplayItemForm& form, const Json& appearance,
                std::uint16_t original, eld::asset::Assets& assets) {
    auto& rule=form.item.at("rule");
    auto& visual=form.item.at("appearance");
    std::optional<std::uint16_t> target=visual.at("native").get<std::uint16_t>();
    if (ImGui::TreeNode("Change native item")) {
        if (ui::nativeIdPicker("gameplayItem","Item",[&]{return assets.items.listIds();},target,false,
                [&](auto id){ ImGui::SetTooltip("%s",assets.items.read(id)->name.c_str()); }))
            visual["native"]=*target;
        ImGui::TreePop();
    }
    if (*target!=original)
        ImGui::TextWrapped("Applying moves this binding to native item #%u for all drops and inventories in this profile.",
                           static_cast<unsigned>(*target));
    const auto native=assets.items.find(*target);
    if (!native) {
        ImGui::TextWrapped("Choose a committed native item.");
        return;
    }
    bool weapon=form.item.contains("equipment");
    bool ground=visual.value("ground_model",false);
    ImGui::BeginDisabled(!ground && !native->inventoryModelId);
    if (ImGui::Checkbox("Show model on ground",&ground)) visual["ground_model"]=ground;
    ImGui::EndDisabled();
    if (!native->inventoryModelId) ImGui::TextWrapped("Commit an inventory model to show this item on the ground.");
    if (visual.value("woodcutting_tool",false)) ImGui::TextDisabled("Woodcutting tool");
    ImGui::BeginDisabled(weapon);
    integerField(rule,"stack_limit","Stack limit",1);
    ImGui::EndDisabled();
    integerField(form.starter,"quantity","Starting quantity",0);
    ImGui::TextDisabled("Use 0 to leave it out of the starting inventory.");
    if (!appearance.contains("melee")) {
        ImGui::TextWrapped("Choose a melee profile to configure weapons.");
        return;
    }

    const auto& melee=appearance.at("melee");
    const bool primary=melee.at("weapon")==rule.at("id");
    const bool stackable=native->stackable || rule.value("stack_limit",std::int64_t{1})!=1;
    const bool missingModel=!native->inventoryModelId || !native->maleModelIds[0];
    const bool otherSlot=native->wearPosition && *native->wearPosition!=eld::item::ItemWearPosition::RightHand;
    ImGui::BeginDisabled(primary || (!weapon && (stackable || missingModel || otherSlot)));
    if (ImGui::Checkbox("Melee weapon",&weapon))
        form.setWeapon(weapon,melee.at("attack").get<std::uint16_t>());
    ImGui::EndDisabled();
    if (native->stackable) ImGui::TextWrapped("A melee weapon requires a non-stackable native item.");
    else if (otherSlot) ImGui::TextWrapped("This item declares a different equipment slot. Choose a right-hand weapon.");
    else if (stackable) ImGui::TextWrapped("A melee weapon requires a stack limit of 1.");
    else if (missingModel) ImGui::TextWrapped("To wield this item, commit its inventory and male worn models first.");
    if (!weapon) return;

    auto& equipment=form.item.at("equipment");
    integerField(equipment,"required_attack","Attack level",1);
    integerField(equipment,"stab_attack","Stab attack",0);
    integerField(equipment,"melee_strength","Melee strength",0);
    integerField(equipment,"crush_defence","Crush defence",0);
    integerField(equipment,"attack_ticks","Attack interval (ticks)",4);
    animationField(equipment,"attack","Player attack sequence",assets,false);
}
}

void CacheExplorer::renderGameplayInspector() {
    if (!ImGui::CollapsingHeader("Gameplay")) return;
    if (!authoringHost_) {
        ImGui::TextDisabled("Gameplay authoring requires a hosted project.");
        return;
    }
    const auto native=static_cast<std::uint32_t>(state_.selection.definitionId);
    const bool isItem=state_.selection.type==CacheTreeNodeType::Item;
    const char* family=isItem?"items":"npcs";
    const std::string kind=isItem?"item":"NPC";
    try {
      if (!authoringHost_->tryAccess([&](auto& workspace) {
        const auto session=workspace.localEditorSession();
        const auto query=[&](const char* action) {
            auto reply=workspace.run({{"op","gameplay"},{"action",action},{"session",session},
                {"world",gameplayWorld_},{"profile",gameplayProfile_}});
            if (!reply.value("ok",false)) throw std::runtime_error(reply.value("message","Gameplay query failed"));
            return reply;
        };
        const auto request=[&](const char* action,std::optional<std::uint64_t> revision,Json extra=Json::object()) {
            const auto status=workspace.status();
            Json input={{"op","gameplay"},{"action",action},{"world",gameplayWorld_},{"profile",gameplayProfile_},
                {"session",session},{"id","gameplay-ui-"+std::to_string(status.at("change").template get<std::uint64_t>())}};
            if (revision) input["revision"]=*revision;
            input.update(extra);
            const auto result=workspace.run(input);
            if (!result.value("ok",false)) {
                gameplayInspectorStatus_=result.value("message","Gameplay operation rejected");
                return false;
            }
            gameplayInspectorStatus_.clear();
            return true;
        };
        if (gameplayProfiles_.empty()) {
            const auto available=query("profiles");
            for (const auto& profile:available.at("profiles"))
                gameplayProfiles_.push_back(profile.at("profile").template get<std::string>());
        }
        ImGui::TextUnformatted("Gameplay profile");
        ImGui::SetNextItemWidth(-1.f);
        if (ImGui::BeginCombo("##GameplayProfile",gameplayProfile_.c_str())) {
            for (const auto& profile:gameplayProfiles_) {
                if (ImGui::Selectable(profile.c_str(),profile==gameplayProfile_)) {
                    gameplayProfile_=profile;
                    gameplayInspectorStatus_.clear();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("%s / %s",gameplayWorld_.c_str(),gameplayProfile_.c_str());
        auto view=query("inspect");
        if (!view.value("open",false)) {
            ImGui::TextWrapped("Open this profile to edit its gameplay rules without changing the source manifests.");
            if (ImGui::Button("Open gameplay profile")) request("open",{});
            if (!gameplayInspectorStatus_.empty()) ImGui::TextWrapped("%s",gameplayInspectorStatus_.c_str());
            return;
        }
        const auto status=workspace.status();
        const auto revision=view.at("revision").template get<std::uint64_t>();
        const auto owned=view.at("owner")==status.at("local_editor");
        const auto prefix=gameplayWorld_+"/"+gameplayProfile_+"/";
        const auto scope=prefix+family+"/"+std::to_string(native);
        ImGui::TextDisabled("Revision %llu · Commit %llu · %s",
            static_cast<unsigned long long>(revision),
            static_cast<unsigned long long>(view.at("gameplay_commit_revision").template get<std::uint64_t>()),
            view.value("dirty",false)?"Pending profile changes":"Committed profile");
        if (!owned) {
            ImGui::TextWrapped("Owned by %s. Take over to edit the gameplay profile.",view.at("owner").template get<std::string>().c_str());
            if (ImGui::Button("Take over gameplay")) { request("take_over",revision); return; }
        }
        const auto localEdit=[&](const auto& item){
            return item.first.starts_with(prefix) && item.second.dirty();
        };
        const auto pending=[&] {
            return std::ranges::any_of(gameplayForms_,localEdit) || std::ranges::any_of(gameplayItemForms_,localEdit);
        };
        const auto nativeItem=isItem ? projectAssets().items.find(static_cast<std::uint16_t>(native)) : nullptr;
        if (isItem && !nativeItem) {
            ImGui::TextWrapped("Commit the native item before adding gameplay.");
            return;
        }
        const auto& rules=view.at("working").at("rules");
        const auto& appearance=view.at("working").at("appearance");
        std::vector<std::uint32_t> bindings;
        if (appearance.contains(family)) for (const auto& row:appearance.at(family))
            if (row.at("native")==native) bindings.push_back(row.at("id").template get<std::uint32_t>());
        auto& selected=gameplaySelectedBinding_[scope];
        if (std::find(bindings.begin(),bindings.end(),selected)==bindings.end())
            selected=bindings.empty()?0:bindings.front();
        ImGui::Text("Native %s #%u",kind.c_str(),native);
        if (!bindings.empty()) {
            ImGui::SetNextItemWidth(-1.f);
            const auto display="Gameplay "+kind+" #"+std::to_string(selected);
            if (ImGui::BeginCombo("##GameplayBinding",display.c_str())) {
                for (auto id:bindings) {
                    const auto label="Gameplay "+kind+" #"+std::to_string(id);
                    if (ImGui::Selectable(label.c_str(),selected==id)) selected=id;
                }
                ImGui::EndCombo();
            }
        } else ImGui::TextWrapped("This %s has no gameplay binding in the selected profile.",kind.c_str());
        if (bindings.empty() || ImGui::TreeNode("Add gameplay binding")) {
            auto& newId=gameplayNewIds_[scope];
            if (newId==0) {
                newId=1;
                while (newId<=std::numeric_limits<std::uint32_t>::max() &&
                       byId(rules,family,static_cast<std::uint32_t>(newId))) ++newId;
            }
            ImGui::BeginDisabled(!owned || pending());
            ImGui::SetNextItemWidth(120.f);
            ImGui::InputScalar("Gameplay ID",ImGuiDataType_S64,&newId);
            const bool idValid=newId>0 && newId<=std::numeric_limits<std::uint32_t>::max() &&
                !byId(rules,family,static_cast<std::uint32_t>(newId));
            ImGui::BeginDisabled(!idValid);
            const bool create=ImGui::Button("Create gameplay binding");
            ImGui::EndDisabled();
            ImGui::EndDisabled();
            if (create) {
                const auto command=isItem
                    ? GameplayItemForm::create(static_cast<std::uint32_t>(newId),static_cast<std::uint16_t>(native),
                                               nativeItem->inventoryModelId.has_value())
                    : Json{{"type","npc.upsert"},{"rule",{{"id",newId}}},{"appearance",{{"id",newId},{"native",native}}}};
                if (request("apply",revision,{{"commands",Json::array({command})}})) {
                    selected=static_cast<std::uint32_t>(newId); newId=0;
                }
                if (!bindings.empty()) ImGui::TreePop();
                return;
            }
            if (!bindings.empty()) ImGui::TreePop();
        }
        if (selected!=0) {
            const auto* rule=byId(rules,family,selected);
            const auto* visual=byId(appearance,family,selected);
            if (!rule || !visual) throw std::runtime_error("Missing paired gameplay binding");
            const auto key=scope+"/"+std::to_string(selected);
            const auto drawForm=[&](auto& form, auto reload, auto draw, auto commands) {
                if (form.stale(revision))
                    ImGui::TextWrapped("The profile changed while you were editing. Reload the fields before applying.");
                if (form.dirty() && ImGui::Button("Reload gameplay fields")) reload();
                ImGui::PushID(key.c_str());
                ImGui::BeginDisabled(!owned || form.stale(revision));
                draw();
                ImGui::EndDisabled();
                ImGui::BeginDisabled(!owned || form.stale(revision) || !form.dirty());
                const bool apply=ImGui::Button("Apply gameplay changes");
                ImGui::EndDisabled();
                ImGui::PopID();
                if (apply && request("apply",form.revision,{{"commands",commands()}})) {
                    form.accepted();
                    return true;
                }
                if (form.dirty()) ImGui::TextDisabled("Unapplied fields are local to this editor session.");
                return false;
            };
            if (isItem) {
                auto& form=gameplayItemForms_[key];
                form.refresh(*rule,*visual,rules,appearance,revision);
                if (drawForm(form,[&]{form.reset(*rule,*visual,rules,appearance,revision);},
                        [&]{itemFields(form,appearance,static_cast<std::uint16_t>(native),projectAssets());},
                        [&]{return form.commands();})) {
                    const auto target=form.item.at("appearance").at("native").template get<std::uint32_t>();
                    if (target!=native) {
                        gameplaySelectedBinding_[prefix+family+"/"+std::to_string(target)]=selected;
                        gameplayInspectorStatus_="Gameplay item #"+std::to_string(selected)+
                            " now uses native item #"+std::to_string(target)+". Open that item to edit this binding.";
                    }
                    return;
                }
            } else {
                auto& form=gameplayForms_[key];
                form.refresh(*rule,*visual,revision);
                if (drawForm(form,[&]{form.reset(*rule,*visual,revision);},
                        [&]{npcFields(form,rules,appearance,projectAssets());},
                        [&]{return Json::array({form.command()});})) return;
            }
            const bool primaryWeapon=isItem && appearance.contains("melee") &&
                appearance.at("melee").at("weapon")==selected;
            if (primaryWeapon) ImGui::TextDisabled("The profile's primary weapon is required.");
            ImGui::BeginDisabled(!owned || pending() || primaryWeapon);
            if (ImGui::Button("Remove gameplay binding…")) {
                gameplayConfirmation_={scope,"remove",revision,selected};
                ImGui::OpenPopup("Remove gameplay binding");
            }
            ImGui::EndDisabled();
            if (ImGui::BeginPopupModal("Remove gameplay binding",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+420.f);
                if (isItem) ImGui::TextWrapped("Remove this item from the profile? First remove its starter quantity, drops and other references. The native item stays in the project.");
                else ImGui::TextWrapped("Remove this rule and its appearance binding? Existing spawns must be removed first.");
                const bool current=gameplayConfirmation_.matches(scope,"remove",revision,selected);
                if (!current) ImGui::TextWrapped("Binding changed. Cancel and review the current revision.");
                ImGui::BeginDisabled(!owned || pending() || !current || primaryWeapon);
                if (ImGui::Button("Remove binding")) {
                    if (request("apply",revision,{{"commands",Json::array({Json{{"type",isItem?"item.remove":"npc.remove"},{"id",selected}}})}})) {
                        ImGui::CloseCurrentPopup();
                        selected=0;
                    }
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Cancel removal")) ImGui::CloseCurrentPopup();
                ImGui::PopTextWrapPos();
                ImGui::EndPopup();
            }
        }
        ImGui::Separator();
        ImGui::TextUnformatted("Profile changes");
        if (pending()) {
            ImGui::TextWrapped("Apply or discard local fields before changing the profile history.");
            if (ImGui::Button("Discard unapplied fields")) ImGui::OpenPopup("Discard gameplay fields");
            if (ImGui::BeginPopupModal("Discard gameplay fields",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+420.f);
                ImGui::TextWrapped("Discard unapplied Inspector fields for this profile only? Accepted Forge edits are unchanged.");
                if (ImGui::Button("Discard local fields")) {
                    std::erase_if(gameplayForms_,localEdit);
                    std::erase_if(gameplayItemForms_,localEdit);
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Keep fields")) ImGui::CloseCurrentPopup();
                ImGui::PopTextWrapPos();
                ImGui::EndPopup();
            }
        }
        ImGui::BeginDisabled(!owned || pending() || !view.value("can_undo",false));
        if (ImGui::Button("Undo gameplay")) request("undo",revision);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!owned || pending() || !view.value("can_redo",false));
        if (ImGui::Button("Redo gameplay")) request("redo",revision);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!owned || pending() || !view.value("dirty",false));
        if (ImGui::Button("Commit gameplay changes")) {
            gameplayConfirmation_={prefix,"commit",revision,0};
            ImGui::OpenPopup("Commit gameplay profile");
        }
        ImGui::SameLine();
        if (ImGui::Button("Revert profile…")) {
            gameplayConfirmation_={prefix,"revert",revision,0};
            ImGui::OpenPopup("Revert gameplay profile");
        }
        ImGui::EndDisabled();
        for (const auto commit : {true,false}) {
            const char* popup=commit?"Commit gameplay profile":"Revert gameplay profile";
            if (ImGui::BeginPopupModal(popup,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+420.f);
                ImGui::TextWrapped("%s",commit?"Commit all pending changes in this gameplay profile to the workspace? The native cache and source manifests will not change.":"Discard all accepted pending changes in this gameplay profile and restore the last gameplay commit?");
                const bool current=gameplayConfirmation_.matches(prefix,commit?"commit":"revert",revision);
                if (!current) ImGui::TextWrapped("Profile changed. Cancel and review the current revision.");
                ImGui::BeginDisabled(!owned || pending() || !current);
                if (ImGui::Button(commit?"Commit profile":"Revert profile"))
                    if (request(commit?"commit":"revert",revision)) ImGui::CloseCurrentPopup();
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Cancel profile action")) ImGui::CloseCurrentPopup();
                ImGui::PopTextWrapPos();
                ImGui::EndPopup();
            }
        }
        if (owned && !pending() && ImGui::BeginCombo("Hand off gameplay","Choose participant")) {
            for (const auto& agent:status.at("agents")) {
                const auto name=agent.at("agent").template get<std::string>();
                if (name==status.at("local_editor").template get<std::string>()) continue;
                if (ImGui::Selectable(name.c_str())) request("take_over",revision,{{"assignee",name}});
            }
            ImGui::EndCombo();
        }
        if (!gameplayInspectorStatus_.empty()) ImGui::TextWrapped("%s",gameplayInspectorStatus_.c_str());
        ImGui::TextWrapped("Use Gameplay > Local server to check the profile when starting a playtest.");
      })) ImGui::TextDisabled("Forge busy. Retry when the workspace is available.");
    } catch (const std::exception& error) { ImGui::TextWrapped("%s",error.what()); }
    ImGui::Separator();
}

namespace {
Json spawnTile(const world::TilePosition& p) { return Json::array({p.x,p.y,p.plane}); }
Json spawnCommand(const char* type,const GameplaySpawnKey& key) {
    return {{"type",type},{"npc",key.npc},{"tile",spawnTile(key.tile)}};
}
std::string spawnLabel(const GameplaySpawnMarker& marker) {
    const auto& p=marker.key.tile;
    return marker.label+" ("+std::to_string(p.x)+", "+std::to_string(p.y)+", "+std::to_string(p.plane)+")";
}
constexpr const char* FacingNames[]={"North","North-east","East","South-east","South","South-west","West","North-west"};
}

bool CacheExplorer::changeGameplaySpawnProfile(const char* action,std::optional<std::uint64_t> revision,Json extra) {
    bool accepted=false;
    if (!authoringHost_) return false;
    try {
        if (!authoringHost_->tryAccess([&](auto& workspace) {
            const auto status=workspace.status();
            Json input={{"op","gameplay"},{"action",action},{"world",gameplayWorld_},{"profile",gameplayProfile_},
                {"session",workspace.localEditorSession()},{"id","gameplay-spawns-ui-"+std::to_string(status.at("change").template get<std::uint64_t>())}};
            if (revision) input["revision"]=*revision;
            input.update(extra);
            const auto reply=workspace.run(input);
            accepted=reply.value("ok",false);
            gameplaySpawnStatus_=accepted?"Gameplay profile updated":reply.value("message","Gameplay operation rejected");
        })) gameplaySpawnStatus_="Forge busy; retry the operation.";
    } catch (const std::exception& e) { gameplaySpawnStatus_=e.what(); }
    return accepted;
}

void CacheExplorer::refreshGameplaySpawnView() {
    auto& state=state_;
    state.gameplaySpawnOwned=false;
    state.gameplaySpawnMarkers.clear();
    const auto scope=gameplayWorld_+"/"+gameplayProfile_;
    if (gameplaySpawnScope_!=scope) {
        gameplaySpawnScope_=scope;
        state.gameplaySpawnSelection.reset();
        state.gameplaySpawnGesture.reset();
        state.gameplaySpawnDrop.reset();
        state.gameplaySpawnDestination.reset();
        gameplaySpawnNpc_=0;
    }
    if (auto drop=std::exchange(state.gameplaySpawnDrop,std::nullopt)) {
        auto command=drop->gesture.placement
            ? spawnCommand("spawn.add",{drop->gesture.from.npc,drop->destination})
            : spawnCommand(drop->gesture.duplicate?"spawn.duplicate":"spawn.move",drop->gesture.from);
        if (drop->gesture.placement) command["facing"]=drop->gesture.facing;
        else command["destination"]=spawnTile(drop->destination);
        if (changeGameplaySpawnProfile("apply",drop->gesture.revision,{{"commands",Json::array({command})}}))
            state.gameplaySpawnSelection=GameplaySpawnKey{drop->gesture.from.npc,drop->destination};
    }
    gameplaySpawnView_=Json::object();
    if (!authoringHost_) return;
    try {
        if (!authoringHost_->tryAccess([&](auto& workspace) {
            const auto session=workspace.localEditorSession();
            const auto query=[&](const char* action) {
                auto reply=workspace.run({{"op","gameplay"},{"action",action},{"world",gameplayWorld_},
                    {"profile",gameplayProfile_},{"session",session}});
                if (!reply.value("ok",false)) throw std::runtime_error(reply.value("message","Gameplay query failed"));
                return reply;
            };
            if (gameplayProfiles_.empty()) {
                const auto list=query("profiles");
                for (const auto& p:list.at("profiles")) gameplayProfiles_.push_back(p.at("profile").template get<std::string>());
            }
            gameplaySpawnView_=query("inspect");
            if (!gameplaySpawnView_.value("open",false)) return;
            const auto revision=gameplaySpawnView_.at("revision").template get<std::uint64_t>();
            if (state.gameplaySpawnGesture && state.gameplaySpawnGesture->revision!=revision)
                state.gameplaySpawnGesture.reset();
            state.gameplaySpawnRevision=revision;
            state.gameplaySpawnOwned=gameplaySpawnView_.at("owner")==workspace.status().at("local_editor");
            const auto& rules=gameplaySpawnView_.at("working").at("rules");
            const auto& visuals=gameplaySpawnView_.at("working").at("appearance");
            for (const auto& entry:rules.value("npc_spawns",Json::array())) {
                const auto spawn=app::content::readNpcSpawn(entry);
                const auto id=static_cast<std::uint32_t>(spawn.definition);
                const auto* rule=byId(rules,"npcs",id);
                const auto* visual=byId(visuals,"npcs",id);
                if (!rule || !visual) continue;
                const auto settings=app::content::readNpcRule(*rule);
                const auto native=visual->at("native").template get<std::uint16_t>();
                std::string name="NPC #"+std::to_string(native);
                // Use the native name when available; identities remain explicit.
                if (const auto nativeNpc=projectAssets().npcs.find(native);
                    nativeNpc && !nativeNpc->name.empty() && nativeNpc->name!="null")
                    name=nativeNpc->name+" ("+name+")";
                state.gameplaySpawnMarkers.push_back({{id,spawn.home},
                    name+" / "+std::to_string(id),int(spawn.facing),
                    settings.wanderRadius,settings.leashRadius});
            }
            if (state.gameplaySpawnSelection &&
                std::none_of(state.gameplaySpawnMarkers.begin(),state.gameplaySpawnMarkers.end(),
                    [&](const auto& marker){return marker.key==*state.gameplaySpawnSelection;}))
                state.gameplaySpawnSelection.reset();
        })) { gameplaySpawnStatus_="Forge busy; spawn controls temporarily unavailable."; }
    } catch (const std::exception& e) {
        gameplaySpawnView_=Json::object();
        state.gameplaySpawnOwned=false;
        state.gameplaySpawnMarkers.clear();
        gameplaySpawnStatus_=e.what();
    }
}

void CacheExplorer::renderGameplaySpawnInspector() {
    auto& state=state_;
    ImGui::TextUnformatted("NPC spawns");
    ImGui::SetNextItemWidth(-1.f);
    if (ImGui::BeginCombo("##SpawnProfile",gameplayProfile_.c_str())) {
        for (const auto& profile:gameplayProfiles_) {
            if (ImGui::Selectable(profile.c_str(),profile==gameplayProfile_)) {
                gameplayProfile_=profile;
                ImGui::EndCombo();
                return;
            }
        }
        ImGui::EndCombo();
    }
    if (!gameplaySpawnView_.value("open",false)) {
        if (ImGui::Button("Open spawn profile")) changeGameplaySpawnProfile("open",{});
        ImGui::TextWrapped("%s",gameplaySpawnStatus_.c_str());
        return;
    }
    const auto revision=state.gameplaySpawnRevision;
    const bool owned=state.gameplaySpawnOwned;
    ImGui::TextDisabled("Revision %llu | %s",static_cast<unsigned long long>(revision),
        gameplaySpawnView_.value("dirty",false)?"Pending changes":"Committed");
    if (!owned) {
        ImGui::TextWrapped("Owned by %s",gameplaySpawnView_.at("owner").get<std::string>().c_str());
        if (ImGui::Button("Take over spawns")) { changeGameplaySpawnProfile("take_over",revision); return; }
    }
    const auto apply=[&](Json command) {
        return changeGameplaySpawnProfile("apply",revision,{{"commands",Json::array({std::move(command)})}});
    };
    const auto& working=gameplaySpawnView_.at("working");
    const auto& visuals=working.at("appearance");
    const auto* binding=byId(visuals,"npcs",gameplaySpawnNpc_);
    const auto label=[](const Json& v){return "NPC #"+std::to_string(v.at("native").get<unsigned>())+" / gameplay "+std::to_string(v.at("id").get<unsigned>());};
    ImGui::SetNextItemWidth(-1.f);
    if (ImGui::BeginCombo("##SpawnNpc",binding?label(*binding).c_str():"Choose gameplay NPC")) {
        for (const auto& npc:visuals.value("npcs",Json::array())) {
            const auto id=npc.at("id").get<std::uint32_t>();
            if (ImGui::Selectable(label(npc).c_str(),gameplaySpawnNpc_==id)) gameplaySpawnNpc_=id;
        }
        ImGui::EndCombo();
    }
    binding=byId(visuals,"npcs",gameplaySpawnNpc_);
    ImGui::Combo("New facing",&gameplaySpawnFacing_,FacingNames,8);
    ImGui::BeginDisabled(!owned || !binding);
    ImGui::Button("Drag NPC onto map",ImVec2(-1,0));
    if (owned && binding && ImGui::BeginDragDropSource()) {
        const GameplaySpawnGesture payload{{gameplaySpawnNpc_,{}},revision,false,true,gameplaySpawnFacing_};
        ImGui::SetDragDropPayload("ELFORGE_NPC_SPAWN",&payload,sizeof(payload));
        ImGui::TextUnformatted(label(*binding).c_str());
        ImGui::EndDragDropSource();
    }
    ImGui::EndDisabled();
    const auto destination=state.gameplaySpawnDestination;
    if (destination) ImGui::Text("Tile %d, %d, plane %d",destination->x,destination->y,destination->plane);
    else ImGui::TextDisabled("Click terrain to choose a tile.");
    ImGui::BeginDisabled(!owned || !binding || !destination);
    if (ImGui::Button("Place NPC at tile") && destination) {
        auto cmd=spawnCommand("spawn.add",{gameplaySpawnNpc_,*destination});
        cmd["facing"]=gameplaySpawnFacing_;
        if (apply(cmd)) state.gameplaySpawnSelection=GameplaySpawnKey{gameplaySpawnNpc_,*destination};
    }
    ImGui::EndDisabled();
    ImGui::Separator();
    ImGui::TextUnformatted("Spawns in this region");
    const auto origin=state.activeMap->region.origin();
    int count=0;
    for (const auto& marker:state.gameplaySpawnMarkers) {
        const auto& t=marker.key.tile;
        if (t.plane!=int(state.mapPlane) || t.x<origin.x || t.x>=origin.x+64 || t.y<origin.y || t.y>=origin.y+64) continue;
        ++count;
        if (ImGui::Selectable(spawnLabel(marker).c_str(),state.gameplaySpawnSelection==marker.key)) {
            state.gameplaySpawnSelection=marker.key;
            state.activeMap->cameraOffset={float(t.x-origin.x)-31.5f,0,float(t.y-origin.y)-31.5f};
            state.mapViewportDirty=true;
        }
    }
    if (!count) ImGui::TextDisabled("No NPC spawns on this plane.");
    const auto selected=std::find_if(state.gameplaySpawnMarkers.begin(),state.gameplaySpawnMarkers.end(),
        [&](const auto& marker){return state.gameplaySpawnSelection==marker.key;});
    if (selected!=state.gameplaySpawnMarkers.end()) {
        const auto& marker=*selected;
        ImGui::TextWrapped("%s",spawnLabel(marker).c_str());
        ImGui::Text("Wander %d / leash %d",marker.wander,marker.leash);
        ImGui::BeginDisabled(!owned);
        int facing=marker.facing;
        if (ImGui::Combo("Spawn facing",&facing,FacingNames,8)) {
            auto cmd=spawnCommand("spawn.face",marker.key); cmd["facing"]=facing; apply(cmd);
        }
        ImGui::BeginDisabled(!destination || destination==marker.key.tile);
        for (const bool duplicate:{false,true}) {
            if (ImGui::Button(duplicate?"Duplicate NPC to tile":"Move NPC to tile") && destination) {
                auto cmd=spawnCommand(duplicate?"spawn.duplicate":"spawn.move",marker.key);
                cmd["destination"]=spawnTile(*destination);
                if (apply(cmd)) state.gameplaySpawnSelection=GameplaySpawnKey{marker.key.npc,*destination};
            }
        }
        ImGui::EndDisabled();
        if (ImGui::Button("Remove spawn")) {
            gameplaySpawnConfirmation_={gameplaySpawnScope_,"remove",revision,marker.key.npc};
            ImGui::OpenPopup("Remove NPC spawn");
        }
        ImGui::EndDisabled();
        if (ImGui::BeginPopupModal("Remove NPC spawn",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Remove the selected spawn instance?");
            ImGui::BeginDisabled(!owned || !gameplaySpawnConfirmation_.matches(gameplaySpawnScope_,"remove",revision,marker.key.npc));
            if (ImGui::Button("Remove instance")) { apply(spawnCommand("spawn.remove",marker.key)); ImGui::CloseCurrentPopup(); }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Keep instance")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }
    ImGui::Separator();
    ImGui::BeginDisabled(!owned);
    ImGui::BeginDisabled(!gameplaySpawnView_.value("can_undo",false));
    if (ImGui::Button("Undo spawns")) changeGameplaySpawnProfile("undo",revision);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!gameplaySpawnView_.value("can_redo",false));
    if (ImGui::Button("Redo spawns")) changeGameplaySpawnProfile("redo",revision);
    ImGui::EndDisabled();
    for (const bool commit:{true,false}) {
        const char* action=commit?"commit":"revert";
        const char* popup=commit?"Commit spawn profile":"Revert spawn profile";
        if (ImGui::Button(popup)) {
            gameplaySpawnConfirmation_={gameplaySpawnScope_,action,revision,0};
            ImGui::OpenPopup(popup);
        }
        if (ImGui::BeginPopupModal(popup,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("This affects the entire gameplay profile, including NPCs, items and equipment.");
            ImGui::BeginDisabled(!owned || !gameplaySpawnConfirmation_.matches(gameplaySpawnScope_,action,revision));
            if (ImGui::Button(commit?"Commit gameplay profile":"Revert gameplay profile")) {
                changeGameplaySpawnProfile(action,revision); ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Cancel spawn profile action")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("Drag a marker to move it or hold Ctrl to duplicate. Pick a free tile near the NPC and choose Gameplay > Play Here. Clear Committed only to include pending spawns.");
    if (!gameplaySpawnStatus_.empty()) ImGui::TextWrapped("%s",gameplaySpawnStatus_.c_str());
}

}
