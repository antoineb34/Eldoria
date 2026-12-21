#include <set>
#include "model/ModelAttributes.h"
#include <array>
#include "ui/PropertyTable.h"
#include "ui/NativeIdPicker.h"
#include "ui/InspectorCategories.h"
#include "authoring/definition/DefinitionProperties.h"
#include "explorer/AssetNavigation.h"
#include "definition/DefinitionFields.h"
#include "appearance/PlayerAppearanceBuilder.h"
#include "appearance/ItemAppearanceBuilder.h"
#include "views/floor/FloorView.h"
#include "views/spot_animation/SpotAnimationView.h"
#include "ui/IconButton.h"
#include "publication/PublicationPlan.h"
#include "live/LiveWorkspace.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include "explorer/CacheExplorer.h"
#include "appearance/NpcAppearanceBuilder.h"
#include "definition/npc/NpcStore.h"
#include "appearance/LocationAppearanceBuilder.h"
#include <cstdio>
#include <type_traits>
#include <utility>


#include <algorithm>
#include <limits>
#include <tuple>
#include <imgui.h>


#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"

namespace eld::elforge {
namespace {

using forge::DefinitionFamily;

constexpr std::pair<CacheTreeNodeType, DefinitionFamily> Families[]{
    {CacheTreeNodeType::Floor, DefinitionFamily::Floor},
    {CacheTreeNodeType::IdentityKit, DefinitionFamily::IdentityKit},
    {CacheTreeNodeType::Item, DefinitionFamily::Item},
    {CacheTreeNodeType::Location, DefinitionFamily::Location},
    {CacheTreeNodeType::Message, DefinitionFamily::Message},
    {CacheTreeNodeType::MessageAnimation, DefinitionFamily::MessageAnimation},
    {CacheTreeNodeType::Npc, DefinitionFamily::Npc},
    {CacheTreeNodeType::Parameter, DefinitionFamily::Parameter},
    {CacheTreeNodeType::Sequence, DefinitionFamily::Sequence},
    {CacheTreeNodeType::SpotAnimation, DefinitionFamily::SpotAnimation},
    {CacheTreeNodeType::Varbit, DefinitionFamily::Varbit},
    {CacheTreeNodeType::Varp, DefinitionFamily::Varp},
};

}

void CacheExplorer::renderDefinitionForge() {
    using namespace forge;
    if (!definitionForgeOpen_) return;
    ImGui::SetNextWindowSize({580.f, 525.f}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Definition Forge", &definitionForgeOpen_)) {
        ImGui::End();
        return;
    }
    const auto perform = [&](auto action) {
        try {
            action();
        } catch (const std::exception& error) {
            definitionForgeStatus_ = error.what();
        }
    };
    const auto syncFields = [&] {
        const auto fields = definitionSession_->inspect();
        definitionFields_.assign(std::max(fields.size() + 1, std::size_t{1024 * 1024 + 1}), '\0');
        std::ranges::copy(fields, definitionFields_.begin());
    };
    const auto open = [&](DefinitionTarget target) {
        definitionSession_ = std::make_unique<DefinitionSession>(assets_.cache(), target);
        syncFields();
        definitionForgeStatus_.clear();
    };
    const auto selectedTarget = [&] {
        const auto& selected = state_.selection;
        const auto match = std::ranges::find(Families, selected.type, &std::pair<CacheTreeNodeType, DefinitionFamily>::first);
        if (match == std::end(Families) || selected.definitionId < 0 ||
            selected.definitionId > std::numeric_limits<std::uint16_t>::max()) {
            throw ForgeError(ErrorKind::Target, "Select a configuration definition in the explorer");
        }
        return DefinitionTarget{match->second, static_cast<std::uint16_t>(selected.definitionId), {}};
    };
    if (ImGui::Button("Open selected definition")) perform([&] { open(selectedTarget()); });
    ImGui::SameLine();
    if (ImGui::Button("Duplicate selected definition")) perform([&] {
        const auto source = selectedTarget();
        open({source.family, {}, source.id});
    });
    const auto newFamily = static_cast<DefinitionFamily>(definitionNewFamily_);
    ImGui::SetNextItemWidth(220.f);
    if (ImGui::BeginCombo("New definition family", definitionFamilyName(newFamily).data())) {
        for (const auto& [type, family] : Families) {
            if (ImGui::Selectable(definitionFamilyName(family).data(), family == newFamily)) {
                definitionNewFamily_ = static_cast<int>(family);
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::Button("New definition")) perform([&] {
        open({static_cast<DefinitionFamily>(definitionNewFamily_), std::nullopt});
    });
    ImGui::InputText("Recipe file", definitionRecipePath_.data(), definitionRecipePath_.size());
    if (ImGui::Button("Open and apply recipe")) perform([&] {
        const auto recipe = CommandReader{}.load(definitionRecipePath_.data());
        const auto* target = std::get_if<DefinitionTarget>(&recipe.target);
        if (!target) throw ForgeError(ErrorKind::Target, "Choose a definition recipe");
        auto session = std::make_unique<DefinitionSession>(assets_.cache(), *target);
        CommandExecutor{}.execute(*session, recipe);
        definitionSession_ = std::move(session);
        syncFields();
        definitionForgeStatus_ = "Recipe applied to draft";
    });

    if (definitionSession_) {
        auto& session = *definitionSession_;
        const auto target = session.target();
        if (ImGui::Button("Save draft recipe")) perform([&] {
            CommandWriter{}.save(definitionRecipePath_.data(), session.recipe());
            definitionForgeStatus_ = "Draft recipe saved";
        });
        if (target.id) {
            ImGui::Text("%s %u", definitionFamilyName(target.family).data(), unsigned(*target.id));
        } else if (target.copyFrom) {
            ImGui::Text("Copy of %s %u", definitionFamilyName(target.family).data(), unsigned(*target.copyFrom));
        } else {
            ImGui::Text("New %s", definitionFamilyName(target.family).data());
        }
        ImGui::SeparatorText("Fields");
        ImGui::InputTextMultiline("##DefinitionFields", definitionFields_.data(), definitionFields_.size(), {-1.f, 235.f});
        if (ImGui::Button("Apply fields")) perform([&] {
            session.execute(CommandReader{}.readDefinitionEdit(target.family, definitionFields_.data()));
            syncFields();
            definitionForgeStatus_ = "Draft updated";
        });
        ImGui::SameLine();
        if (ImGui::Button("Undo") && session.undo()) syncFields();
        ImGui::SameLine();
        if (ImGui::Button("Redo") && session.redo()) syncFields();
        ImGui::SameLine();
        if (ImGui::Button("Rollback")) {
            session.rollback();
            syncFields();
        }
        if (ImGui::Button("Compare")) perform([&] { definitionForgeStatus_ = session.compare(); });
        ImGui::SameLine();
        if (ImGui::Button("Preview draft")) perform([&] {
            const auto result = session.preview();
            definitionForgeStatus_ = result.nativeBytes
                ? "Encoded size " + std::to_string(*result.nativeBytes) + " bytes"
                : "Native encoding failed";
            for (const auto& error : result.native.errors) definitionForgeStatus_ += "\n" + error.message;
            for (const auto& error : result.references.errors) definitionForgeStatus_ += "\n" + error.message;
            definitionForgeStatus_ += "\nChanged fields\n" + session.compare();
        });
        ImGui::SameLine();
        if (false /* Direct publication disabled during migration */) perform([&] {
            const auto published = session.commit();
            definitionForgeStatus_ = "Published definition " + std::to_string(*published.id);
            assets_.refreshDefinitions();
            animationLibrary_.invalidate();
            state_.rootNode = treeBuilder_.build(assets_);
            handleSelectionChanged();
        });
    }
    if (!definitionForgeStatus_.empty()) ImGui::TextWrapped("%s", definitionForgeStatus_.c_str());
    ImGui::End();
}


void CacheExplorer::previewStudioDefinition() {
    const auto found =
        studioDefinitionDrafts_.find(state_.selection.key);

    if (found == studioDefinitionDrafts_.end() || !found->second)
        return;

    const auto& draft = found->second->draft();
    eld::assets::model::ModelStore projectModels(found->second->sourceCache());

    resetAnimationView();
    state_.activeModel.reset();
    state_.activeRenderModel.reset();
    state_.activePose.reset();

    if (const auto* npc =
            std::get_if<eld::npc::NpcDefinition>(&draft)) {

        state_.activeNpc =
            std::make_shared<eld::npc::NpcDefinition>(*npc);

        const eld::graphics::NpcAppearanceBuilder builder;

        auto model = builder.build(*npc, projectModels);

        if (model) {
            state_.activeModel = *model;
            state_.activeRenderModel =
                modelLibrary_.create(*model);

            animationSource_ = *model;
            animationTargetKind_ = AnimationTargetKind::Npc;

            startAnimationView(
                npc->idleAnimationId
                    ? npc->idleAnimationId
                    : npc->walkAnimationId);
        }

    } else if (const auto* object =
            std::get_if<eld::location::LocationDefinition>(
                &draft)) {

        state_.activeLocation =
            std::make_shared<
                eld::location::LocationDefinition>(*object);

        auto model =
            eld::graphics::LocationAppearanceBuilder::
                buildPreview(*object, projectModels);

        if (model) {
            state_.activeModel = *model;
            state_.activeRenderModel =
                modelLibrary_.create(*model);

            animationSource_ =
                eld::graphics::LocationAppearanceBuilder::
                    buildAnimationSource(
                        *object, projectModels);

            animationTargetKind_ =
                AnimationTargetKind::Location;

            startAnimationView(object->animationId);
        }
    } else if (const auto* item = std::get_if<eld::item::ItemDefinition>(&draft)) {
        state_.activeItem = *item;
        showItemInventoryView();
        if (auto model=eld::graphics::ItemAppearanceBuilder{}.buildInventory(*item,projectModels)) {
            state_.activeModel=*model;
            state_.activeRenderModel=modelLibrary_.create(*model);
        }
    } else if (const auto* kit = std::get_if<eld::identity_kit::IdentityKitDefinition>(&draft)) {
        state_.activeIdentityKit = *kit;
        if (auto model = eld::graphics::PlayerAppearanceBuilder{}.buildKit(*kit,projectModels)) {
            state_.activeModel = *model;
            state_.activeRenderModel = modelLibrary_.create(*model);
        }
    } else if (const auto* floor = std::get_if<eld::floor::FloorDefinition>(&draft)) {
        state_.activeFloor = *floor;
        state_.activeTexture.reset();
        state_.activeImage.reset();
        if (floor->textureId) state_.activeTexture = textureLibrary_.find(*floor->textureId);
        if (!state_.activeTexture && (floor->rgb || floor->secondaryRgb))
            state_.activeImage = FloorView{}.build(*floor);
    } else if (const auto* spot = std::get_if<eld::spot_animation::SpotAnimationDefinition>(&draft)) {
        state_.activeSpotAnimation = CacheExplorerState::SpotAnimationSelection{
            static_cast<std::uint16_t>(state_.selection.definitionId),*spot};
        const SpotAnimationView view;
        if (auto model = view.build(*spot,projectModels)) {
            state_.activeModel = *model;
            state_.activeRenderModel = modelLibrary_.create(*model);
            animationSource_ = view.buildAnimationSource(*spot,projectModels);
            if (animationSource_) {
                animationTargetKind_ = AnimationTargetKind::SpotAnimation;
                startAnimationView(spot->sequenceId);
            }
        }
    } else if (const auto* sequence = std::get_if<eld::sequence::SequenceDefinition>(&draft)) {
        state_.activeSequence = *sequence;
    } else if (const auto* varp = std::get_if<eld::varp::VarpDefinition>(&draft)) {
        state_.activeVarp = *varp;
    } else if (const auto* varbit = std::get_if<eld::varbit::VarbitDefinition>(&draft)) {
        state_.activeVarbit = *varbit;
    } else if (const auto* parameter = std::get_if<eld::parameter::ParameterDefinition>(&draft)) {
        state_.activeParameter = *parameter;
    }
}


void CacheExplorer::updateExplorerNpcGizmo() {
    const auto pending = std::exchange(state_.npcPendingScale, std::nullopt);
    const auto& target = state_.npcScaleTarget;
    if (!target || target->key != state_.selection.key) return;
    const auto matches = [&](const auto& edit) {
        return edit.key == target->key && edit.revision == target->revision;
    };
    try {
        const auto* snapshot = explorerDefinitionSnapshot();
        if (!snapshot) return;
        auto next = snapshot->draft();
        auto& npc = std::get<eld::npc::NpcDefinition>(next);
        const auto apply = [&](const NpcScaleValues& v) {
            npc.scaleX = v.horizontal;
            npc.scaleY = v.vertical;
        };
        if (pending && matches(*pending)) {
            apply(pending->values);
            definitionTransientPreview_.reset();
            if (pending->values != target->values) submitExplorerDefinition(next,target->revision);
            return;
        }
        if (state_.npcScalePreview && matches(*state_.npcScalePreview)) {
            apply(state_.npcScalePreview->values);
            const eld::graphics::NpcAppearanceBuilder builder;
            if (auto model = builder.build(npc, assets_.models))
                definitionTransientPreview_ = modelLibrary_.create(*model);
        }
    } catch (const std::exception& error) {
        definitionTransientPreview_.reset();
        state_.npcScalePreview.reset();
        studioDefinitionStatus_ = error.what();
    }
}

// Browsing a cache does not consume Forge's limited live draft slots. A
// read-only codec snapshot is promoted to a shared draft only on a real edit.
const eld::forge::DefinitionSession* CacheExplorer::explorerDefinitionSnapshot() const {
    if (!editableDefinitionFamily(state_.selection.type)) return nullptr;
    const auto& key = state_.selection.key;
    if (sharedDefinitions_.contains(key)) {
        if (auto it=studioDefinitionDrafts_.find(key); it!=studioDefinitionDrafts_.end())
            return it->second.get();
    }
    return explorerOriginalKey_ == key ? explorerOriginalDefinition_.get() : nullptr;
}

void CacheExplorer::prepareExplorerDefinition() {
    using namespace eld::forge;
    const auto family=editableDefinitionFamily(state_.selection.type);
    if (!family) return;
    if (state_.selection.definitionId<0 && state_.selection.key.starts_with("studio/draft/")) {
        if (const auto* snapshot=explorerDefinitionSnapshot(); snapshot && authoringHost_) {
            const auto target=snapshot->target();
            try { syncStudioDefinition(target,false); }
            catch (const std::exception& error) { studioDefinitionStatus_=error.what(); }
        }
        return;
    }
    if (state_.selection.definitionId<0 || state_.selection.definitionId>65535) return;
    const DefinitionTarget target{*family,static_cast<std::uint16_t>(state_.selection.definitionId),{}};
    const auto key=state_.selection.key;
    try {
        if (!sharedDefinitions_.contains(key) &&
            (explorerOriginalKey_!=key || !explorerOriginalDefinition_)) {
            explorerOriginalDefinition_=std::make_unique<DefinitionSession>(assets_.cache(),target);
            explorerOriginalKey_=key;
        }
        if (authoringHost_) syncStudioDefinition(target,false);
    } catch (const std::exception& error) {
        studioDefinitionStatus_=error.what();
    }
}

void CacheExplorer::submitExplorerDefinition(const eld::forge::DefinitionDraft& value,
                                             std::uint64_t expectedRevision) {
    const auto key=state_.selection.key;
    const auto* snapshot=explorerDefinitionSnapshot();
    if (!snapshot || !authoringHost_) throw std::runtime_error("Connect the shared Forge authoring host to edit");
    if (snapshot->draft()==value) return;
    if (expectedRevision==UINT64_MAX) {
        const auto before=snapshot->draft();
        const auto target=snapshot->target();
        if (!syncStudioDefinition(target,true))
            throw std::runtime_error("Forge is busy; retry the edit");
        if (studioDefinitionDrafts_.at(key)->draft()!=before)
            throw std::runtime_error("A collaborator already changed this definition; review the new draft");
    } else if (!sharedDefinitions_.contains(key) || sharedDefinitions_.at(key).revision!=expectedRevision) {
        throw std::runtime_error("Draft revision changed; retry the edit");
    }
    submitStudioDefinition(value);
}

// Both human authoring and agent clients use the same revision-checked
// Forge delivery transaction. No direct writes to the original cache.
bool CacheExplorer::renderAssetCommit(eld::forge::live::Workspace& workspace,
        const std::string& name,std::uint64_t revision,bool enabled,std::string& status) {
    const auto scope=name+"@"+std::to_string(revision);
    ImGui::PushID(scope.c_str());
    const auto caption="Commit asset##"+std::to_string(revision);
    const auto documentState=documentSaveStates_.find(name);
    const bool owned=documentState!=documentSaveStates_.end() && documentState->second.owned;
    ImGui::BeginDisabled(!enabled || !owned);
    if (ImGui::Button("Save")) {
        try {
            const auto result=workspace.run({{"op","save_document"},{"session",workspace.localEditorSession()},
                {"draft",name},{"revision",revision},{"id","save-document-"+std::to_string(workspace.status().at("change").get<std::uint64_t>())}});
            if (!result.value("ok",false))
                throw std::runtime_error(result.value("message","Save rejected"));
            documentSaveStates_[name]={true,false,false,true};
            status="Document saved";
            enabled=false; // displayed revision changes; do not commit old revision.
        } catch (const std::exception& error) { status=error.what(); }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Save this working document without committing or publishing the cache.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!enabled);
    if (ImGui::Button(caption.c_str())) ImGui::OpenPopup("##CommitAsset");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Validate and commit this draft to the project cache. Original cache is unchanged.");
    bool committed=false;
    if (ImGui::BeginPopup("##CommitAsset")) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+380.f);
        ImGui::TextWrapped("Commit this revision to the project? This assigns a native ID and seals the draft. Publish cache separately to export the project.");
        ImGui::PopTextWrapPos();
        ImGui::BeginDisabled(!enabled);
        if (ImGui::Button("Commit")) {
            try {
                const auto result=workspace.run({{"op","deliver"},{"session",workspace.localEditorSession()},
                    {"draft",name},{"revision",revision},{"id","deliver-"+name+"-"+std::to_string(revision)}});
                if (!result.value("ok",false)) throw std::runtime_error(result.value("message","Commit rejected"));
                status="Committed to project";
                for (const auto& asset:workspace.publishedAssets()) if (asset.name==name) {
                    if (const auto* model=std::get_if<eld::forge::StoredModel>(&asset.identity))
                        status+=" · Model #"+std::to_string(model->id);
                    if (const auto* definition=std::get_if<eld::forge::DefinitionTarget>(&asset.identity); definition && definition->id)
                        status+=" · ID "+std::to_string(*definition->id);
                }
                committed=true;
                ImGui::CloseCurrentPopup();
            } catch (const std::exception& error) {
                status=error.what();
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return committed;
}

void CacheExplorer::renderExplorerDefinitionEditor() {
    using namespace eld::forge;
    using Json=nlohmann::json;
    using ui::PropertyTable;
    using G=DefinitionPropertyGroup;
    using C=ui::InspectorCategory;
    using I=ui::Icon;
    const auto* snapshot=explorerDefinitionSnapshot();
    if (!snapshot) return;
    const auto key=state_.selection.key;
    const auto binding=sharedDefinitions_.find(key);
    const bool shared=binding!=sharedDefinitions_.end();
    const auto revision=shared ? binding->second.revision : UINT64_MAX;
    const bool scaling=state_.npcScalePreview && state_.npcScalePreview->key==key;
    const bool unavailable=!authoringHost_ || pendingDefinitionTransaction_ || scaling ||
        (shared && (!binding->second.fresh || binding->second.delivered));
    const auto identity=key+"@"+std::to_string(revision);
    struct IdScope {
        explicit IdScope(const std::string& id) { ImGui::PushID(id.c_str()); }
        ~IdScope() { ImGui::PopID(); }
    } scope(key);
    const auto fields=definitionFields(snapshot->draft());
    const auto original=definitionFields(snapshot->original());
    Json changes=Json::object();
    bool restore=false;
    std::optional<std::size_t> recolorRequest;
    const auto family=snapshot->target().family;
    const auto properties=definitionProperties(family);
    // Model references are typed values, not JSON text. Fixed optional slots
    // are cleared rather than erased; variable arrays support add/remove.
    const auto modelField=[](const std::string& field) {
        return field=="modelIds" || field=="headModelIds" || field=="additionalModelIds" ||
            field=="models" || field=="inventoryModelId" || field=="modelId" ||
            field=="maleModelIds" || field=="femaleModelIds" ||
            field=="maleHeadModelIds" || field=="femaleHeadModelIds";
    };
    const auto fixedModelField=[&](const std::string& field) {
        return field=="additionalModelIds" || (field=="headModelIds" && family==DefinitionFamily::IdentityKit) ||
            field.starts_with("male") || field.starts_with("female");
    };
    std::optional<std::pair<std::string,std::size_t>> modelRequest;
    if (!unavailable && newDefinitionModelPrompt_==key) {
        if (family==DefinitionFamily::Npc) modelRequest={{"modelIds",0}};
        if (family==DefinitionFamily::Location) modelRequest={{"models",0}};
        newDefinitionModelPrompt_.reset();
    }
    const auto preview=[&](const Json& edits) {
        try {
            auto draft=snapshot->draft();
            applyDefinitionCommand(draft,parseDefinitionFields(family,edits));
            std::optional<eld::assets::model::Model> model;
            eld::assets::model::ModelStore projectModels(snapshot->sourceCache());
            if (const auto* npc=std::get_if<eld::npc::NpcDefinition>(&draft))
                model=eld::graphics::NpcAppearanceBuilder{}.build(*npc,projectModels);
            else if (const auto* location=std::get_if<eld::location::LocationDefinition>(&draft))
                model=eld::graphics::LocationAppearanceBuilder::buildPreview(*location,projectModels);
            else if (const auto* item=std::get_if<eld::item::ItemDefinition>(&draft)) {
                if (itemViewMode_==ItemViewMode::Inventory)
                    model=eld::graphics::ItemAppearanceBuilder{}.buildInventory(*item,projectModels);
            }
            if (model) definitionTransientPreview_=modelLibrary_.create(*model);
        } catch (...) { /* Invalid intermediate input is never committed. */ }
    };
    if (!authoringHost_) ImGui::TextDisabled("Connect Forge to edit");
    else if (pendingDefinitionTransaction_) ImGui::TextDisabled("Waiting for Forge");
    else if (shared && binding->second.delivered) ImGui::TextDisabled("Delivered to project");
    else if (shared && !binding->second.fresh) ImGui::TextDisabled("Waiting for latest revision");
    else if (shared) ImGui::TextDisabled("%s · r%llu",documentDraftStatus(binding->second.name),(unsigned long long)revision);
    else ImGui::TextDisabled("Native asset · edits create a shared draft");

    if (!studioDefinitionStatus_.empty())
        ImGui::TextWrapped("%s",studioDefinitionStatus_.c_str());

    std::optional<std::uint16_t> committedId;
    if (shared) {
        bool committed=false;
        if (authoringHost_) {
            try {
                if (!authoringHost_->tryAccess([&](auto& workspace) {
                    const auto current=workspace.definitionRevision(binding->second.name);
                    if (current && current->delivered) {
                        for (const auto& asset:workspace.publishedAssets())
                            if (asset.name==binding->second.name)
                                if (const auto* target=std::get_if<DefinitionTarget>(&asset.identity)) committedId=target->id;
                    } else committed=renderAssetCommit(workspace,binding->second.name,revision,
                        !unavailable && current && current->revision==revision,studioDefinitionStatus_);
                })) ImGui::TextDisabled("Forge busy");
            } catch (const std::exception& error) { studioDefinitionStatus_=error.what(); }
        }
        if (committed) return;
        IdScope historyScope(identity+"/history");
        ImGui::BeginDisabled(unavailable || !binding->second.canUndo);
        const bool undo=ui::iconButton("Undo",I::Undo,"Undo edit [Ctrl+Z]",ImVec2(24,23));
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(unavailable || !binding->second.canRedo);
        const bool redo=ui::iconButton("Redo",I::Redo,"Redo edit [Ctrl+Shift+Z]",ImVec2(24,23));
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(unavailable || !snapshot->modified());
        if (ImGui::Button("Restore original")) ImGui::OpenPopup("##restore");
        if (ImGui::BeginPopup("##restore")) {
            ImGui::TextUnformatted("Restore all original definition values?");
            if (ImGui::Button("Restore")) { restore=true; ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::EndDisabled();
        const auto& io=ImGui::GetIO();
        const bool shortcuts=!unavailable && !io.WantTextInput && !ImGui::IsAnyItemActive() &&
            ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && io.KeyCtrl;
        if (undo || (shortcuts && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z,false))) {
            try { studioDefinitionHistory("undo"); } catch (const std::exception& error) { studioDefinitionStatus_=error.what(); } return;
        }
        if (redo || (shortcuts && (ImGui::IsKeyPressed(ImGuiKey_Y,false) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z,false))))) {
            try { studioDefinitionHistory("redo"); } catch (const std::exception& error) { studioDefinitionStatus_=error.what(); } return;
        }
    }

    const auto hexOpcode=[&](const DefinitionProperty& property) {
        if (PropertyTable::focusedOpcode && PropertyTable::scrollToFocusedProperty &&
            std::find(property.opcodes.begin(),property.opcodes.end(),*PropertyTable::focusedOpcode)!=property.opcodes.end())
            return *PropertyTable::focusedOpcode;
        return hexInspector_.propertyOpcode(assets_.cache(),state_.selection,property.opcodes);
    };

    // Existing decoded colors, not an invented palette. Textured faces are
    // excluded because a native color swap does not recolor the texture.
    std::set<std::uint16_t> sourceColors;
    if (state_.activeModel && (family!=DefinitionFamily::Item || itemViewMode_==ItemViewMode::Inventory))
        for (const auto& face:state_.activeModel->faces)
        if (!face.textureId) sourceColors.insert(face.provenance ? face.provenance->originalColor : face.color);

    const auto recolors=fields.contains("recolors") ? fields.at("recolors") : Json::array();
    const auto unusedColor=[&]() -> std::optional<std::uint16_t> {
        for (const auto color:sourceColors)
            if (std::none_of(recolors.begin(),recolors.end(),[&](const Json& entry){return entry.at("source")==color;}))
                return color;
        return std::nullopt;
    };
    const auto swatch=[](unsigned code) {
        const auto c=eld::graphics::expandNativeColor(static_cast<std::uint16_t>(code),0);
        return ImVec4(c.x,c.y,c.z,1.f);
    };

    const auto colorButton=[&](const char* id,unsigned code,float width) {
        const auto color=swatch(code);
        const bool pressed=ImGui::ColorButton(id,color,ImGuiColorEditFlags_NoTooltip,ImVec2(width,ImGui::GetFrameHeight()));
        const auto number=std::to_string(code);
        const auto size=ImGui::CalcTextSize(number.c_str());
        const auto min=ImGui::GetItemRectMin(), max=ImGui::GetItemRectMax();
        if (size.x+4.f<=max.x-min.x) {
            const auto ink=.299f*color.x+.587f*color.y+.114f*color.z>.5f ? IM_COL32(15,15,15,255) : IM_COL32(255,255,255,255);
            ImGui::GetWindowDrawList()->AddText(ImVec2((min.x+max.x-size.x)*.5f,(min.y+max.y-size.y)*.5f),ink,number.c_str());
        }
        return pressed;
    };
    {
        ui::InspectorCategories categories({
            {C::Identity,I::Identity,"Identity"}, {C::Appearance,I::Appearance,"Appearance"},
            {C::Animation,I::Animation,"Animation"}, {C::Gameplay,I::Gameplay,"Gameplay"}
        });
        const auto group=[&](G group,C category,const char* title) {
            if (std::none_of(properties.begin(),properties.end(),[&](const auto& p){return p.group==group;})) return;
            if (!categories.section(category,title)) return;
            PropertyTable table(title);
            if (group==G::Identity) {
                if (committedId) table.row("ID",*committedId);
                else if (state_.selection.definitionId>=0) table.row("ID",state_.selection.definitionId);
                else table.row("ID","Assigned on commit");
            }
            for (const auto& property:properties) {
                if (property.group!=group) continue;
                const std::string field(property.field);
                if (!fields.contains(field)) continue;
                const auto& value=fields.at(field);
                const auto& base=original.at(field);
                const auto label=propertyLabel(field);
                const bool focused=PropertyTable::scrollToFocusedProperty && PropertyTable::focusedOpcode &&
                    std::find(property.opcodes.begin(),property.opcodes.end(),*PropertyTable::focusedOpcode)!=property.opcodes.end();
                if (!modelField(field) && !PropertyTable::matches(label,value.dump()) && !focused) continue;
                if (modelField(field) && !PropertyTable::matches(label,value.dump()) && !focused &&
                    !(family==DefinitionFamily::Npc && (field=="modelIds" || field=="headModelIds"))) continue;
                const auto opcode=hexOpcode(property);
                const auto links=hexInspector_.propertyLinks(assets_.cache(),state_.selection,field,property.opcodes);
                IdScope fieldId(identity+"/"+field);
                // Row tint indicates a changed typed field, not merely a byte offset.
                struct Modified {
                    explicit Modified(bool changed) { PropertyTable::modifiedOpcode=[changed](unsigned){return changed;}; }
                    ~Modified() { PropertyTable::modifiedOpcode={}; }
                } modified(value!=base);

                if (modelField(field)) {
                    const bool array=value.is_array();
                    const bool fixed=fixedModelField(field);
                    const auto drawModel=[&](std::size_t index,const Json& entry,const std::string& name) {
                        const auto model=field=="models" ? entry.at("id") : entry;
                        const auto caption=model.is_null()?"Choose model…":("Model #"+model.dump());
                        std::string rowName=name;
                        if (family==DefinitionFamily::Npc && field=="modelIds")
                            rowName="Model "+std::to_string(index+1);
                        else if (family==DefinitionFamily::Npc && field=="headModelIds")
                            rowName="Dialogue head "+std::to_string(index+1);
                        if (!PropertyTable::matches(rowName,caption) && !PropertyTable::matches(label,value.dump()) && !focused) return;
                        const auto hover=[&] { if (!model.is_null()) PropertyTable::hoveredModel=model.get<std::uint16_t>(); };
                        const auto path=field+"/"+std::to_string(index);
                        const auto rowLinks=array?hexInspector_.propertyLinks(assets_.cache(),state_.selection,
                            path+(field=="models"?"/id":""),{}):links;
                        const bool rowChanged=array?(index>=base.size() || base[index]!=entry):value!=base;
                        PropertyTable::modifiedOpcode=[rowChanged](unsigned){return rowChanged;};
                        table.editRow(rowName.c_str(),opcode,[&] {
                            ImGui::BeginDisabled(unavailable);
                            ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign,ImVec2(0,.5f));
                            if (ImGui::Button(caption.c_str(),ImVec2(-1,0))) modelRequest={{field,index}};
                            ImGui::PopStyleVar();
                            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                                hover();
                                if (family==DefinitionFamily::Npc && field=="headModelIds")
                                    ImGui::SetTooltip("Dialogue head model; not part of the full-body preview");
                                else if (family==DefinitionFamily::Npc && field=="modelIds")
                                    ImGui::SetTooltip("Native body model slot. Anatomical role is not encoded in the cache.");
                            }
                            ImGui::EndDisabled();
                            if (!model.is_null() && authoringHost_ && ImGui::BeginPopupContextItem("##ComponentActions")) {
                                ImGui::TextDisabled("Shared model");
                                if (ImGui::MenuItem("Edit geometry"))
                                    requestComponentEditor(model.get<std::uint16_t>(),eld::studio::Workspace::Modeling);
                                if (ImGui::MenuItem("Edit textures and UVs"))
                                    requestComponentEditor(model.get<std::uint16_t>(),eld::studio::Workspace::Materials);
                                ImGui::EndPopup();
                            }
                        },&rowLinks,[&] {
                            if (model.is_null()) return;
                            ImGui::BeginDisabled(unavailable);
                            if (ui::iconButton("RemoveModel",I::Erase,"Remove model reference",ImVec2(22,22))) {
                                auto edited=value;
                                if (!array || fixed) {
                                    if (array) edited[index]=nullptr;
                                    else edited=nullptr;
                                } else edited.erase(index);
                                try {
                                    (void)parseDefinitionFields(family,Json{{field,edited}});
                                    changes[field]=std::move(edited);
                                } catch (const std::exception& error) {studioDefinitionStatus_=error.what();}
                            }
                            ImGui::EndDisabled();
                        },hover);
                        // Preserve access to every typed location model role.
                        if (field=="models") {
                            const auto role=entry.at("type");
                            const auto roleLinks=hexInspector_.propertyLinks(assets_.cache(),state_.selection,path+"/type",{});
                            table.editRow("  Location type",opcode,[&] {
                                ImGui::BeginDisabled(unavailable || role.is_null());
                                int type=role.is_null()?10:role.get<int>();
                                ImGui::SetNextItemWidth(-1);
                                if (ImGui::InputInt("##type",&type,0,0,ImGuiInputTextFlags_EnterReturnsTrue)) {
                                    auto edited=value;
                                    if (type>=0 && type<=255) { edited[index]["type"]=type; changes[field]=std::move(edited); }
                                }
                                ImGui::EndDisabled();
                                if (role.is_null() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                                    ImGui::SetTooltip("Untyped location list. Convert all entries together using the type control below.");
                            },&roleLinks);
                        }
                    };
                    if (array) {
                        for (std::size_t i=0;i<value.size();++i)
                            drawModel(i,value[i],label+" "+std::to_string(i+1));
                        if (!fixed && (PropertyTable::matches(label,value.dump()) || focused)) {
                            PropertyTable::modifiedOpcode={};
                            const std::vector<NativePropertyLink> noBytes;
                            table.editRow(label.c_str(),opcode,[&] {
                                ImGui::BeginDisabled(unavailable || value.size()>=255);
                                if (ImGui::Button(value.empty()?"Choose model…":"+ Add model",ImVec2(-1,0))) modelRequest={{field,value.size()}};
                                ImGui::EndDisabled();
                            },&noBytes);
                        }
                        if (field=="models" && !value.empty()) {
                            const bool typed=std::all_of(value.begin(),value.end(),[](const auto& entry){return !entry.at("type").is_null();});
                            table.controlRow("Typed models",[&] {
                                bool enabled=typed;
                                ImGui::BeginDisabled(unavailable);
                                if (ImGui::Checkbox("##typed",&enabled)) {
                                    auto edited=value;
                                    for (auto& entry:edited) entry["type"]=enabled?Json(10):Json(nullptr);
                                    changes[field]=std::move(edited);
                                }
                                ImGui::EndDisabled();
                            });
                        }
                    } else drawModel(0,value,label);
                    continue;
                }

                if (field=="recolors") {
                    for (std::size_t i=0;i<value.size();++i) {
                        const auto from=value[i].at("source").get<unsigned>();
                        const auto to=value[i].at("destination").get<unsigned>();
                        const auto name="Recolor ["+std::to_string(i)+"]";
                        const bool pairChanged=i>=base.size() || value[i]!=base[i];
                        PropertyTable::modifiedOpcode=[pairChanged](unsigned){return pairChanged;};
                        const auto pairLinks=hexInspector_.propertyLinks(assets_.cache(),state_.selection,
                            "recolors/"+std::to_string(i),{});
                        table.editRow(name.c_str(),opcode,[&] {
                            ImGui::BeginDisabled(unavailable);
                            const float width=std::max(16.f,(ImGui::GetContentRegionAvail().x-6.f)*.5f);
                            const bool pickSource=colorButton("##source",from,width);
                            if (ImGui::IsItemHovered()) { PropertyTable::hoveredRecolor=PropertyTable::RecolorPair{static_cast<std::uint16_t>(from),static_cast<std::uint16_t>(to)}; ImGui::SetTooltip("Source %u",from); }
                            ImGui::SameLine(0,6);
                            const bool pickDestination=colorButton("##destination",to,width);
                            if (ImGui::IsItemHovered()) { PropertyTable::hoveredRecolor=PropertyTable::RecolorPair{static_cast<std::uint16_t>(from),static_cast<std::uint16_t>(to)}; ImGui::SetTooltip("Destination %u",to); }
                            if (pickSource || pickDestination) recolorRequest=i;
                            ImGui::EndDisabled();
                        },&pairLinks,[&] {
                            ImGui::BeginDisabled(unavailable);
                            if (ui::iconButton("RemoveRecolor",I::Erase,"Remove this recolor",ImVec2(22,22))) {
                                auto edited=recolors;
                                edited.erase(i);
                                changes["recolors"]=std::move(edited);
                            }
                            ImGui::EndDisabled();
                        });
                    }
                    PropertyTable::modifiedOpcode={};
                    const std::vector<NativePropertyLink> noBytes;
                    table.editRow("Add recolor",opcode,[&] {
                        const auto unused=unusedColor();
                        ImGui::BeginDisabled(unavailable || !unused || value.size()>=255);
                        if (ImGui::Button("+ Color",ImVec2(-1,0))) recolorRequest=value.size();
                        ImGui::EndDisabled();
                        if (!unused) {
                            const char* model=family==DefinitionFamily::Npc?"modelIds":
                                family==DefinitionFamily::Location?"models":
                                family==DefinitionFamily::Item?"inventoryModelId":nullptr;
                            if (!state_.activeModel && model && fields.contains(model)) {
                                ImGui::BeginDisabled(unavailable);
                                if (ImGui::Button("Choose model…",ImVec2(-1,0))) modelRequest={{model,0}};
                                ImGui::EndDisabled();
                            } else ImGui::TextDisabled("No unused face colors");
                        }
                    },&noBytes);
                    continue;
                }

                // Use the same typed definition field transaction as numeric edits,
                // but browse real native assets instead of memorizing numeric IDs.
                const bool textureReference=field=="textureId";
                const bool sequenceReference=field=="sequenceId" || field=="animationId" ||
                    field=="idleAnimationId" || field=="walkAnimationId" || field=="turnAroundAnimationId" ||
                    field=="turnRightAnimationId" || field=="turnLeftAnimationId";
                if (textureReference || sequenceReference) {
                    auto selected=value.is_null()?std::optional<std::uint16_t>{}:
                        std::optional<std::uint16_t>{value.get<std::uint16_t>()};
                    table.editRow(label.c_str(),opcode,[&] {
                        ImGui::BeginDisabled(unavailable);
                        try {
                            const auto ids=[&] {
                                std::vector<std::uint16_t> result;
                                if (authoringHost_ && authoringHost_->tryAccess([&](auto& workspace) {
                                    const auto cache=workspace.projectCache();
                                    result=textureReference?eld::assets::image::TextureStore(cache).listIds():
                                        eld::sequence::SequenceStore(cache).listIds();
                                })) return result;
                                return textureReference?assets_.textures.listIds():assets_.sequences.listIds();
                            };
                            const auto thumb=[&](std::uint16_t id) {
                                using K=eld::asset::AssetKind;
                                auto* image=textureReference?assetThumbnail({K::Texture,id}):animationThumbnail(id,true);
                                if (image) {
                                    ImGui::BeginTooltip();
                                    ImGui::Image((ImTextureID)(std::intptr_t)image,ImVec2(96,96));
                                    ImGui::EndTooltip();
                                }
                            };
                            if (ui::nativeIdPicker("##asset",textureReference?"Texture":"Sequence",ids,selected,true,thumb)) {
                                Json edited=selected?Json(*selected):Json(nullptr);
                                (void)parseDefinitionFields(family,Json{{field,edited}});
                                changes[field]=std::move(edited);
                            }
                        } catch (const std::exception& error) { studioDefinitionStatus_=error.what(); }
                        ImGui::EndDisabled();
                    },&links,[&] {
                        if (sequenceReference && selected && animationSource_ &&
                            ui::iconButton("PreviewSequence",I::Play,"Preview animation",ImVec2(22,22))) {
                            clearNpcActionView();
                            startAnimationView(selected);
                        }
                    });
                    continue;
                }

                table.editRow(label.c_str(),opcode,[&] {
                    ImGui::BeginDisabled(unavailable);
                    ImGui::PushStyleColor(ImGuiCol_FrameBg,ImVec4(0,0,0,0));
                    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered,ImVec4(0,0,0,0));
                    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,0);
                    const float resetWidth=0.f;
                    ImGui::SetNextItemWidth(std::max(10.f,ImGui::GetContentRegionAvail().x-resetWidth));
                    try {
                        if (value.is_boolean()) {
                            bool edited=value.get<bool>();
                            if (ImGui::Checkbox("##value",&edited)) changes[field]=edited;
                        } else if (value.is_array() || value.is_object()) {
                            const auto caption=std::to_string(value.size())+" entries##value";
                            if (ImGui::Button(caption.c_str(),ImVec2(std::max(1.f,ImGui::GetContentRegionAvail().x-resetWidth),0))) {
                                const auto text=value.dump(2);
                                explorerFieldBuffer_.identity=identity+"/"+field;
                                explorerFieldBuffer_.text.assign(std::max<std::size_t>(65536,text.size()+8192),0);
                                std::copy(text.begin(),text.end(),explorerFieldBuffer_.text.begin());
                                explorerFieldBuffer_.error.clear();
                                ImGui::OpenPopup("##structured");
                            }
                            if (ImGui::BeginPopup("##structured")) {
                                if (explorerFieldBuffer_.identity==identity+"/"+field && !unavailable) {
                                    ImGui::TextUnformatted(label.c_str());
                                    ImGui::InputTextMultiline("##entries",explorerFieldBuffer_.text.data(),explorerFieldBuffer_.text.size(),ImVec2(360,180));
                                    if (!explorerFieldBuffer_.error.empty()) ImGui::TextWrapped("%s",explorerFieldBuffer_.error.c_str());
                                    if (ImGui::Button("Apply")) {
                                        try {
                                            auto edited=Json::parse(explorerFieldBuffer_.text.data());
                                            (void)parseDefinitionFields(family,Json{{field,edited}});
                                            changes[field]=std::move(edited);
                                            ImGui::CloseCurrentPopup();
                                        } catch (const std::exception& error) { explorerFieldBuffer_.error=error.what(); }
                                    }
                                    ImGui::SameLine();
                                    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
                                } else ImGui::CloseCurrentPopup();
                                ImGui::EndPopup();
                            }
                        } else {
                            const bool text=value.is_string();
                            std::string display=text ? value.get<std::string>() : value.dump();
                            if (scaling && field=="scaleX") display=std::to_string(state_.npcScalePreview->values.horizontal);
                            if (scaling && field=="scaleY") display=std::to_string(state_.npcScalePreview->values.vertical);
                            std::vector<char> buffer(std::max<std::size_t>(1024,display.size()+128),0);
                            std::copy(display.begin(),display.end(),buffer.begin());
                            const bool entered=ImGui::InputText("##value",buffer.data(),buffer.size(),ImGuiInputTextFlags_EnterReturnsTrue);
                            if (ImGui::IsItemActive()) {
                                ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),
                                    ImGui::GetColorU32(ImGuiCol_SeparatorActive),2.f);
                                if (!scaling && (field=="scaleX" || field=="scaleY")) {
                                    const auto edited=Json::parse(buffer.data(),nullptr,false);
                                    if (edited.is_number_integer()) preview(Json{{field,edited}});
                                }
                            }
                            if (ImGui::BeginPopupContextItem("##ValueActions")) {
                                bool nullable=false;
                                try { (void)parseDefinitionFields(family,Json{{field,nullptr}}); nullable=true; } catch (...) {}
                                if (nullable && ImGui::MenuItem("Unset value")) changes[field]=nullptr;
                                if (ImGui::MenuItem("Restore original")) changes[field]=base;
                                ImGui::EndPopup();
                            }
                            if (entered) {
                                auto edited=text ? Json(std::string(buffer.data())) : Json::parse(buffer.data());
                                (void)parseDefinitionFields(family,Json{{field,edited}});
                                changes[field]=std::move(edited);
                            }
                        }
                    } catch (const std::exception& error) { studioDefinitionStatus_=error.what(); }
                    ImGui::PopStyleVar();
                    ImGui::PopStyleColor(2);
                    ImGui::EndDisabled();
                },&links,[&] {
                    ImGui::BeginDisabled(unavailable);
                    if (value!=base && ui::iconButton("ResetField",I::Undo,"Restore original field",ImVec2(22,22)))
                        changes[field]=base;
                    ImGui::EndDisabled();
                });
            }
        };
        group(G::Identity,C::Identity,"Identity");
        group(G::Appearance,C::Appearance,"Appearance");
        group(G::Animation,C::Animation,"Animation");
        group(G::Gameplay,C::Gameplay,"Gameplay");
    }

    {
        IdScope modelScope(identity+"/models");
        auto& picker=explorerModelPicker_;
        if (modelRequest && !unavailable) {
            picker.identity=identity;
            picker.field=modelRequest->first; picker.index=modelRequest->second;
            picker.search.fill(0); picker.npcSearch.fill(0);
            picker.sourceNpc.reset();
            ImGui::OpenPopup("##ChooseModel");
        }
        if (ImGui::BeginPopup("##ChooseModel")) {
            if (unavailable || picker.identity!=identity || !fields.contains(picker.field))
                ImGui::CloseCurrentPopup();
            else {
                ImGui::Text("Choose model · %s",propertyLabel(picker.field).c_str());
                const auto& fieldValue=fields.at(picker.field);
                if (ImGui::Button(picker.sourceNpc?"Change source NPC…":"From NPC…")) {
                    picker.npcSearch.fill(0);
                    ImGui::OpenPopup("##SourceNpc");
                }
                if (picker.sourceNpc) {
                    ImGui::SameLine();
                    if (ImGui::Button("All models")) {picker.sourceNpc.reset();}
                }
                if (ImGui::BeginPopup("##SourceNpc")) {
                    ImGui::SetNextItemWidth(300);
                    ImGui::InputTextWithHint("##npcsearch","NPC name or ID…",picker.npcSearch.data(),picker.npcSearch.size());
                    const auto query=AssetCatalog::normalize(picker.npcSearch.data());
                    std::vector<const CacheTreeNode*> matches;
                    const auto collect=[&](const auto& self,const CacheTreeNode& node)->void {
                        if (node.type==CacheTreeNodeType::Npc && node.definitionId>=0 &&
                            AssetCatalog::normalize(node.label).find(query)!=std::string::npos) matches.push_back(&node);
                        for (const auto& child:node.children) self(self,child);
                    };
                    collect(collect,state_.rootNode);
                    ImGui::BeginChild("##NPCs",ImVec2(300,230),true);
                    ImGuiListClipper clipper; clipper.Begin(static_cast<int>(matches.size()));
                    while (clipper.Step()) for (int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
                        const auto* node=matches[i];
                        ImGui::PushID(node->definitionId);
                        if (ImGui::Selectable(node->label.c_str())) {
                            picker.sourceNpc=static_cast<std::uint16_t>(node->definitionId);
                            picker.search.fill(0);
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                    ImGui::EndPopup();
                }
                ImGui::SetNextItemWidth(340);
                ImGui::InputTextWithHint("##search","Model ID, alias or slot…",picker.search.data(),picker.search.size());
                try {
                    // Committed additions are in the project overlay, not the
                    // immutable native browser. Copy the cache handle under lock.
                    auto cache=snapshot->sourceCache();
                    std::set<std::uint16_t> committedModels;
                    if (authoringHost_) authoringHost_->tryAccess([&](auto& workspace){
                        cache=workspace.projectCache();
                        for (const auto& asset:workspace.publishedAssets())
                            if (const auto* model=std::get_if<StoredModel>(&asset.identity)) committedModels.insert(model->id);
                    });
                    eld::assets::model::ModelStore store(cache);
                    auto ids=store.listIds();
                    std::map<std::uint16_t,std::string> donorLabels;
                    if (picker.sourceNpc) {
                        const auto npc=eld::npc::NpcStore(cache).read(*picker.sourceNpc);
                        ImGui::Text("NPC %u · %s",unsigned(*picker.sourceNpc),npc->name.c_str());
                        ids=npc->modelIds;
                        for (std::size_t i=0;i<npc->modelIds.size();++i)
                            donorLabels.try_emplace(npc->modelIds[i],"Model "+std::to_string(i+1));
                        for (const auto id:npc->headModelIds) {
                            if (!donorLabels.contains(id)) donorLabels[id]="Dialogue head";
                            if (std::find(ids.begin(),ids.end(),id)==ids.end()) ids.push_back(id);
                        }
                        std::set<std::uint16_t> seen;
                        std::erase_if(ids,[&](auto id){return !seen.insert(id).second;});
                    }
                    studioModelCatalog_.open(assetCatalogPath());
                    std::map<std::uint16_t,std::string> aliases;
                    const auto collect=[&](const auto& self,const CacheTreeNode& node)->void {
                        if (node.type==CacheTreeNodeType::Model && node.fileId>=0 && node.fileId<=65535) {
                            auto alias=studioModelCatalog_.alias(node.key);
                            if (!alias.empty()) aliases.emplace(static_cast<std::uint16_t>(node.fileId),std::move(alias));
                        }
                        for (const auto& child:node.children) self(self,child);
                    };
                    collect(collect,state_.rootNode);
                    const auto query=AssetCatalog::normalize(picker.search.data());
                    std::erase_if(ids,[&](auto id){
                        const auto it=aliases.find(id);
                        const auto part=donorLabels.find(id);
                        return std::to_string(id).find(query)==std::string::npos &&
                            (it==aliases.end() || AssetCatalog::normalize(it->second).find(query)==std::string::npos) &&
                            (part==donorLabels.end() || AssetCatalog::normalize(part->second).find(query)==std::string::npos);
                    });
                    ImGui::TextDisabled("%zu models",ids.size());
                    ImGui::BeginChild("##ModelResults",ImVec2(340,260),true);
                    ImGuiListClipper clipper; clipper.Begin(static_cast<int>(ids.size()),40.f+ImGui::GetStyle().ItemSpacing.y);
                    while (clipper.Step()) for (int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
                        const auto id=ids[i];
                        const auto alias=aliases.find(id);
                        const auto part=donorLabels.find(id);
                        const auto title=(part==donorLabels.end()?"":part->second+" · ")+
                            "Model #"+std::to_string(id)+(alias==aliases.end()?"":" · "+alias->second)+
                            (committedModels.contains(id)?" · project":"");
                        ImGui::PushID(static_cast<int>(id));
                        if (!committedModels.contains(id) && assets_.models.contains(id)) {
                            if (auto* image=assetThumbnail({eld::asset::AssetKind::Model,id}))
                                ImGui::Image(reinterpret_cast<ImTextureID>(image),ImVec2(40,40));
                            else ImGui::Dummy(ImVec2(40,40));
                        } else ImGui::Dummy(ImVec2(40,40));
                        ImGui::SameLine();
                        const bool choose=ImGui::Selectable(title.c_str(),false,0,ImVec2(0,40));
                        ImGui::PopID();
                        if (choose) {
                            auto edited=fields.at(picker.field);
                            if (edited.is_array()) {
                                Json entry=id;
                                if (picker.field=="models") {
                                    const auto type=picker.index<edited.size()?edited[picker.index].at("type"):
                                        (edited.empty()?Json(10):edited.front().at("type"));
                                    entry=Json{{"id",id},{"type",type}};
                                }
                                if (picker.index==edited.size() && !fixedModelField(picker.field)) edited.push_back(entry);
                                else if (picker.index<edited.size()) edited[picker.index]=entry;
                                else continue;
                            } else edited=id;
                            changes[picker.field]=std::move(edited);
                            ImGui::CloseCurrentPopup();
                        }
                    }
                    ImGui::EndChild();
                } catch (const std::exception& error) { studioDefinitionStatus_=error.what(); }
                if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    IdScope recolorScope(identity+"/recolor");
    const auto pickedColor=std::exchange(state_.viewerPickedColor,std::nullopt);
    if (pickedColor && unavailable) studioDefinitionStatus_="Forge busy; pick the color again when the draft is ready.";
    if (pickedColor && !unavailable) {
        auto existing=std::find_if(recolors.begin(),recolors.end(),[&](const auto& pair) {
            return pair.at("source")==*pickedColor;
        });
        if (existing!=recolors.end() || recolors.size()<255)
            recolorRequest=static_cast<std::size_t>(existing-recolors.begin());
        else studioDefinitionStatus_="Native recolor list is full";
    }
    if (recolorRequest && !unavailable) {
        auto& picker=explorerRecolorBuffer_;
        picker.index=*recolorRequest;
        if (picker.index<recolors.size()) {
            picker.source=recolors[picker.index].at("source").get<int>();
            picker.destination=recolors[picker.index].at("destination").get<int>();
        } else {
            picker.source=pickedColor.value_or(unusedColor().value_or(0));
            picker.destination=picker.source;
        }
        const auto color=swatch(picker.destination);
        picker.rgb={color.x,color.y,color.z};
        picker.error.clear();
        ImGui::OpenPopup("##RecolorEditor");
    }
    if (ImGui::BeginPopup("##RecolorEditor")) {
        auto& picker=explorerRecolorBuffer_;
        if (unavailable || picker.index>recolors.size()) ImGui::CloseCurrentPopup();
        else {
            ImGui::TextUnformatted("Source color");
            if (ImGui::BeginCombo("##source",std::to_string(picker.source).c_str())) {
                for (auto color:sourceColors) {
                    ImGui::PushID(static_cast<int>(color));
                    const auto code=std::to_string(color);
                    ImGui::ColorButton("##swatch",swatch(color),ImGuiColorEditFlags_NoTooltip,ImVec2(18,18));
                    ImGui::SameLine();
                    if (ImGui::Selectable(code.c_str(),picker.source==color)) picker.source=color;
                    if (ImGui::IsItemHovered()) PropertyTable::hoveredRecolor=PropertyTable::RecolorPair{color,color};
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::InputInt("Native source",&picker.source,0,0);
            if (ImGui::ColorPicker3("Destination",picker.rgb.data(),ImGuiColorEditFlags_NoSidePreview)) {
                float best=std::numeric_limits<float>::infinity();
                for (unsigned i=0;i<65536;++i) {
                    const auto c=swatch(i);
                    const float r=c.x-picker.rgb[0],g=c.y-picker.rgb[1],b=c.z-picker.rgb[2];
                    const float distance=r*r+g*g+b*b;
                    if (distance<best) {best=distance;picker.destination=static_cast<int>(i);}
                }
            }
            if (ImGui::InputInt("Native destination",&picker.destination,0,0) && picker.destination>=0 && picker.destination<=65535) {
                const auto c=swatch(picker.destination); picker.rgb={c.x,c.y,c.z};
            }
            const bool valid=picker.source>=0 && picker.source<=65535 && picker.destination>=0 && picker.destination<=65535;
            auto edited=recolors;
            if (valid) {
                const auto pair=Json{{"source",picker.source},{"destination",picker.destination}};
                if (picker.index==edited.size()) edited.push_back(pair); else edited[picker.index]=pair;
                preview(Json{{"recolors",edited}});
            }
            const bool duplicate=valid && std::count_if(edited.begin(),edited.end(),[&](const auto& entry){return entry.at("source")==picker.source;})>1;
            ImGui::BeginDisabled(!valid || duplicate);
            if (ImGui::Button("Apply")) { changes["recolors"]=edited; ImGui::CloseCurrentPopup(); }
            ImGui::EndDisabled();
            if (duplicate) ImGui::TextDisabled("This source already has a recolor");
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (!unavailable && (restore || !changes.empty())) {
        try {
            auto candidate=restore ? snapshot->original() : snapshot->draft();
            if (!restore) applyDefinitionCommand(candidate,parseDefinitionFields(family,changes));
            definitionTransientPreview_.reset();
            submitExplorerDefinition(candidate,revision);
        } catch (const std::exception& error) { studioDefinitionStatus_=error.what(); }
    }
}

void CacheExplorer::renderStudioAssetInspector() {
    using namespace eld::forge;

    const auto& selection = state_.selection;

    const bool temporary =
        selection.key.starts_with("studio/draft/");

    if ((!temporary && selection.definitionId < 0) ||
        selection.definitionId > 65535 ||
        (selection.type != CacheTreeNodeType::Npc &&
         selection.type != CacheTreeNodeType::Location)) {

        ImGui::TextWrapped(
            "Select an NPC or object to edit its properties.");
        return;
    }

    ImGui::TextWrapped("%s", selection.label.c_str());

    const auto perform = [&](auto&& action) {
        try {
            action();
        } catch (const std::exception& error) {
            studioDefinitionStatus_ = error.what();
        }
    };

    const auto family =
        selection.type == CacheTreeNodeType::Npc
            ? DefinitionFamily::Npc
            : DefinitionFamily::Location;

    const auto id =
        static_cast<std::uint16_t>(selection.definitionId);

    if (authoringHost_ &&
        (!temporary ||
         sharedDefinitions_.contains(selection.key))) {
        try {
            syncStudioDefinition(
                DefinitionTarget{
                    family,
                    temporary
                        ? std::optional<std::uint16_t>{}
                        : std::optional<std::uint16_t>{id},
                    {}
                }, false);
        } catch (const std::exception& error) {
            studioDefinitionStatus_ = error.what();
        }
    }

    auto& session = studioDefinitionDrafts_[selection.key];

    if (!session && temporary) {
        ImGui::TextDisabled("Draft unavailable");
        return;
    }

    if (!session) {
        ImGui::TextDisabled("Original asset");

        if (ImGui::Button("Edit asset", ImVec2(-1, 0))) {
            perform([&] {
                if (authoringHost_) {
                    if (!syncStudioDefinition(
                            DefinitionTarget{family, id, {}},
                            true))
                        return;
                } else {
                    session = std::make_unique<DefinitionSession>(
                        assets_.cache(),
                        DefinitionTarget{family, id, {}});
                }

                studioDefinitionStatus_ = "Draft opened";
                previewStudioDefinition();
            });
        }

        if (!session)
            return;
    }

    const bool shared =
        sharedDefinitions_.contains(selection.key);

    if (shared) {
        const auto& binding = sharedDefinitions_.at(selection.key);
        if (binding.delivered || !binding.fresh || pendingDefinitionTransaction_) {
            ImGui::TextDisabled("%s",binding.delivered ? "Delivered to project" : "Waiting for Forge");
            if (!studioDefinitionStatus_.empty()) ImGui::TextWrapped("%s",studioDefinitionStatus_.c_str());
            return;
        }
        ImGui::TextDisabled(
            "Shared draft | revision %llu",
            static_cast<unsigned long long>(
                sharedDefinitions_.at(selection.key).revision));
    } else {
        ImGui::TextDisabled("Local unpublished draft");
    }
    ImGui::Separator();

    struct StudioRevisionScope {
        explicit StudioRevisionScope(const std::string& id) { ImGui::PushID(id.c_str()); }
        ~StudioRevisionScope() { ImGui::PopID(); }
    } revisionScope(selection.key + (shared ? "@" + std::to_string(sharedDefinitions_.at(selection.key).revision) : ""));
    auto next = session->draft();
    bool changed = false;

    const auto textField = [&](const char* label,
                               std::string& value) {
        std::array<char, 4096> buffer{};

        if (value.size() >= buffer.size()) {
            ImGui::TextDisabled("%s: value too long", label);
            return;
        }

        std::snprintf(buffer.data(), buffer.size(),
                      "%s", value.c_str());

        ImGui::TextUnformatted(label);
        ImGui::SetNextItemWidth(-1);

        ImGui::PushID(label);

        if (ImGui::InputText("##Value", buffer.data(),
                             buffer.size(),
                             ImGuiInputTextFlags_EnterReturnsTrue)) {
            value = buffer.data();
            changed = true;
        }

        ImGui::PopID();
    };

    const auto integerField = [&](const char* label,
                                  auto& value,
                                  int minimum, int maximum) {
        int number = static_cast<int>(value);

        ImGui::TextUnformatted(label);
        ImGui::SetNextItemWidth(-1);
        ImGui::PushID(label);

        if (ImGui::InputInt("##Value", &number, 0, 0,
                            ImGuiInputTextFlags_EnterReturnsTrue)) {
            value = static_cast<
                std::remove_reference_t<decltype(value)>>(
                    std::clamp(number, minimum, maximum));

            changed = true;
        }

        ImGui::PopID();
    };

    const auto optionalField = [&](const char* label,
                                   auto& value) {
        int number = value
            ? static_cast<int>(*value) : -1;

        ImGui::TextUnformatted(label);
        ImGui::SetNextItemWidth(-1);
        ImGui::PushID(label);

        if (ImGui::InputInt("##Value", &number, 0, 0,
                            ImGuiInputTextFlags_EnterReturnsTrue)) {
            if (number == -1) {
                value.reset();
                changed = true;
            } else if (number >= 0 && number < 65535) {
                value = static_cast<std::uint16_t>(number);
                changed = true;
            } else {
                studioDefinitionStatus_ =
                    "Enter -1 or a valid native ID";
            }
        }

        ImGui::PopID();
    };

    if (auto* npc =
            std::get_if<eld::npc::NpcDefinition>(&next)) {

        ImGui::SeparatorText("Identity");

        textField("Name", npc->name);
        optionalField("Combat level", npc->combatLevel);
        integerField("Size", npc->size, 1, 127);

        changed |= ImGui::Checkbox(
            "Clickable", &npc->clickable);

        changed |= ImGui::Checkbox(
            "Visible on minimap", &npc->visibleOnMinimap);

        ImGui::SeparatorText("Appearance");


        ImGui::SeparatorText("Model components");

        for (std::size_t i = 0;
             i < npc->modelIds.size(); ++i) {

            ImGui::PushID(static_cast<int>(i));

            ImGui::Text("Model #%u",
                unsigned(npc->modelIds[i]));

            if (const auto model =
                    studioModelPicker("Replace model")) {
                npc->modelIds[i] = *model;
                changed = true;
            }

            const bool remove =
                ImGui::SmallButton("Remove component");

            ImGui::PopID();

            if (remove) {
                npc->modelIds.erase(
                    npc->modelIds.begin() + i);

                changed = true;
                break;
            }

            ImGui::Separator();
        }

        if (const auto model =
                studioModelPicker("Add model component")) {

            npc->modelIds.push_back(*model);
            changed = true;
        }

        integerField("Horizontal scale", npc->scaleX, 1, 65535);
        integerField("Vertical scale", npc->scaleY, 1, 65535);

        ImGui::SeparatorText("Animations");

        changed |= studioAnimationPicker("Idle", npc->idleAnimationId);
        changed |= studioAnimationPicker("Walk", npc->walkAnimationId);
        changed |= studioAnimationPicker("Turn around", npc->turnAroundAnimationId);
        changed |= studioAnimationPicker("Turn left", npc->turnLeftAnimationId);
        changed |= studioAnimationPicker("Turn right", npc->turnRightAnimationId);

    } else if (auto* object =
            std::get_if<eld::location::LocationDefinition>(&next)) {

        ImGui::SeparatorText("Identity");
        textField("Name", object->name);

        ImGui::SeparatorText("Footprint");

        integerField("Width", object->width, 1, 255);
        integerField("Length", object->length, 1, 255);

        changed |= ImGui::Checkbox("Solid", &object->solid);
        changed |= ImGui::Checkbox(
            "Impenetrable", &object->impenetrable);

        ImGui::SeparatorText("Appearance");


        ImGui::SeparatorText("Model components");

        for (std::size_t i = 0;
             i < object->models.size(); ++i) {

            ImGui::PushID(static_cast<int>(i));

            auto& component = object->models[i];

            ImGui::Text("Model #%u",
                unsigned(component.id));

            if (const auto model =
                    studioModelPicker("Replace model")) {

                component.id = *model;
                changed = true;
            }

            const char* shapes[] = {
                "Wall",
                "Diagonal wall corner",
                "Wall corner",
                "Square wall corner",
                "Wall decoration",
                "Offset wall decoration",
                "Diagonal decoration",
                "Opposite decoration",
                "Double decoration",
                "Diagonal wall",
                "Scenery",
                "Diagonal scenery",
                "Roof",
                "Roof edge",
                "Roof corner",
                "Roof corner inverted",
                "Roof flat",
                "Roof edge 2",
                "Roof edge 3",
                "Roof edge 4",
                "Roof edge 5",
                "Roof edge 6",
                "Ground decoration"
            };

            int shape = component.type
                ? static_cast<int>(*component.type)
                : 10;

            const char* preview =
                shape >= 0 && shape < 23
                    ? shapes[shape]
                    : "Other native shape";

            ImGui::SetNextItemWidth(-1);

            if (ImGui::BeginCombo(
                    "##PlacementShape", preview)) {

                for (int j = 0; j < 23; ++j) {
                    if (ImGui::Selectable(
                            shapes[j], shape == j)) {

                        component.type = j;
                        changed = true;
                    }
                }

                ImGui::EndCombo();
            }

            const bool remove =
                ImGui::SmallButton("Remove component");

            ImGui::PopID();

            if (remove) {
                object->models.erase(
                    object->models.begin() + i);

                changed = true;
                break;
            }

            ImGui::Separator();
        }

        if (const auto model =
                studioModelPicker("Add model component")) {

            using Component =
                typename std::remove_reference_t<
                    decltype(object->models)>::value_type;

            Component component{};
            component.id = *model;

            if (!object->models.empty())
                component.type =
                    object->models.front().type;

            object->models.push_back(component);
            changed = true;
        }

        integerField("Scale X", object->scaleX, 1, 65535);
        integerField("Scale Y", object->scaleY, 1, 65535);
        integerField("Scale Z", object->scaleZ, 1, 65535);

        integerField("Offset X", object->offsetX, -32768, 32767);
        integerField("Offset Y", object->offsetY, -32768, 32767);
        integerField("Offset Z", object->offsetZ, -32768, 32767);

        ImGui::SeparatorText("Animation");
        changed |= studioAnimationPicker("Animation", object->animationId);
    }

    if (changed) {
        perform([&] {
            if (shared) {
                submitStudioDefinition(next);
            } else {
                session->replace(std::move(next));
                previewStudioDefinition();
                studioDefinitionStatus_ = "Draft updated";
            }
        });
    }

    if (!studioAnimationStatus_.empty())
        ImGui::TextWrapped(
            "%s", studioAnimationStatus_.c_str());

    ImGui::TextDisabled("Enter to apply text and numbers");
    ImGui::SeparatorText("Draft history");

    ImGui::BeginDisabled(shared && !sharedDefinitions_.at(selection.key).canUndo);
    if (ImGui::Button("Undo")) perform([&] {
        if (shared)
            studioDefinitionHistory("undo");
        else if (session->undo())
            previewStudioDefinition();
    });

    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(shared && !sharedDefinitions_.at(selection.key).canRedo);
    if (ImGui::Button("Redo")) perform([&] {
        if (shared)
            studioDefinitionHistory("redo");
        else if (session->redo())
            previewStudioDefinition();
    });

    ImGui::EndDisabled();

    if (ImGui::Button("Preview draft", ImVec2(-1, 0)))
        perform([&] { previewStudioDefinition(); });

    if (ImGui::Button("Validate", ImVec2(-1, 0))) {
        perform([&] {
            const auto result = session->validate();

            studioDefinitionStatus_ = result.valid()
                ? "Validation passed"
                : result.errors.front().message;
        });
    }

    ImGui::BeginDisabled(shared);
    if (ImGui::Button("Discard changes", ImVec2(-1, 0)))
        ImGui::OpenPopup("DiscardAssetDraft");
    ImGui::EndDisabled();

    if (ImGui::BeginPopupModal(
            "DiscardAssetDraft", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {

        ImGui::TextUnformatted("Discard all changes to this asset?");

        if (ImGui::Button("Discard")) {
            session->rollback();
            previewStudioDefinition();
            studioDefinitionStatus_ = "Changes discarded";
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();

        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }


    ImGui::SeparatorText("Project");

    if (ImGui::Button("Save project", ImVec2(-1, 0))) {
        perform([&] { saveStudioAssetDrafts(); });
    }

    ImGui::TextDisabled("Ctrl+S");

    if (!studioDefinitionStatus_.empty())
        ImGui::TextWrapped(
            "%s", studioDefinitionStatus_.c_str());
}


bool CacheExplorer::studioAnimationPicker(
    const char* label,
    std::optional<std::uint16_t>& value) {

    ImGui::PushID(label);

    ImGui::TextUnformatted(label);

    bool changed = false;

    const auto findSequence =
        [&](const auto& self,
            const CacheTreeNode& node,
            std::uint16_t id) -> const CacheTreeNode* {

        if (node.type == CacheTreeNodeType::Sequence &&
            node.definitionId == id)
            return &node;

        for (const auto& child : node.children) {
            if (const auto* result =
                    self(self, child, id))
                return result;
        }

        return nullptr;
    };

    try {
        studioAnimationCatalog_.open(assetCatalogPath());

        const auto displayName =
            [&](const CacheTreeNode& node) {

            const auto alias =
                studioAnimationCatalog_.alias(node.key);

            return alias.empty()
                ? node.label
                : alias + " | " + node.label;
        };

        std::string current = "None";

        if (value) {
            const auto* node =
                findSequence(
                    findSequence,
                    state_.rootNode, *value);

            current = node
                ? displayName(*node)
                : "Sequence " + std::to_string(*value);
        }

        ImGui::SetNextItemWidth(-1);

        if (ImGui::BeginCombo("##Animation", current.c_str())) {

            ImGui::SetNextItemWidth(-1);

            ImGui::InputTextWithHint(
                "##Search",
                "Search animations...",
                studioAnimationSearch_.data(),
                studioAnimationSearch_.size());

            if (ImGui::Selectable("None", !value)) {
                value.reset();
                changed = true;
            }

            const auto query = AssetCatalog::normalize(
                studioAnimationSearch_.data());

            std::vector<const CacheTreeNode*> matches;

            const auto collect =
                [&](const auto& self,
                    const CacheTreeNode& node) -> void {

                if (node.type == CacheTreeNodeType::Sequence &&
                    node.definitionId >= 0 &&
                    node.definitionId < 65535) {

                    const auto searchable =
                        AssetCatalog::normalize(
                            displayName(node));

                    if (query.empty() ||
                        searchable.find(query) !=
                            std::string::npos)
                        matches.push_back(&node);
                }

                for (const auto& child : node.children)
                    self(self, child);
            };

            collect(collect, state_.rootNode);

            ImGui::TextDisabled(
                "%zu animations", matches.size());

            ImGui::BeginChild(
                "AnimationResults",
                ImVec2(0, 220), true);

            ImGuiListClipper clipper;
            clipper.Begin(
                static_cast<int>(matches.size()));

            while (clipper.Step()) {
                for (int i = clipper.DisplayStart;
                     i < clipper.DisplayEnd; ++i) {

                    const auto& node = *matches[i];

                    const auto id =
                        static_cast<std::uint16_t>(
                            node.definitionId);

                    ImGui::PushID(int(id));

                    if (ImGui::Selectable(
                            displayName(node).c_str(),
                            value == id)) {

                        value = id;
                        changed = true;
                    }

                    ImGui::PopID();
                }
            }

            ImGui::EndChild();
            ImGui::EndCombo();
        }

        ImGui::BeginDisabled(
            !value || !animationSource_);

        if (ImGui::SmallButton("Preview")) {
            const auto sequence =
                animationLibrary_.find(*value);

            if (sequence && !sequence->frames.empty()) {
                clearNpcActionView();
                startAnimationView(value);
                studioAnimationStatus_ = current;
            } else {
                studioAnimationStatus_ =
                    "Animation unavailable or empty";
            }
        }

        ImGui::EndDisabled();

    } catch (const std::exception& error) {
        studioAnimationStatus_ = error.what();
    }

    ImGui::PopID();
    return changed;
}


std::optional<std::uint16_t>
CacheExplorer::studioModelPicker(const char* label) {
    std::optional<std::uint16_t> selected;

    ImGui::PushID(label);

    if (ImGui::Button(label, ImVec2(-1, 0)))
        ImGui::OpenPopup("ModelLibrary");

    if (ImGui::BeginPopup("ModelLibrary")) {
        try {
            studioModelCatalog_.open(assetCatalogPath());

            ImGui::TextUnformatted("Choose a model");

            ImGui::SetNextItemWidth(320);

            ImGui::InputTextWithHint(
                "##ModelSearch",
                "Search model name or ID...",
                studioModelSearch_.data(),
                studioModelSearch_.size());

            const auto query = AssetCatalog::normalize(
                studioModelSearch_.data());

            std::vector<const CacheTreeNode*> matches;

            const auto collect =
                [&](const auto& self,
                    const CacheTreeNode& node) -> void {

                if (node.type == CacheTreeNodeType::Model &&
                    node.fileId >= 0 &&
                    node.fileId <= 65535) {

                    const auto name =
                        AssetCatalog::normalize(
                            node.label + " " +
                            studioModelCatalog_.alias(node.key));

                    if (query.empty() ||
                        name.find(query) != std::string::npos)
                        matches.push_back(&node);
                }

                for (const auto& child : node.children)
                    self(self, child);
            };

            collect(collect, state_.rootNode);

            ImGui::TextDisabled(
                "%zu models", matches.size());

            ImGui::BeginChild(
                "ModelResults",
                ImVec2(340, 300), true);

            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(matches.size()));

            while (clipper.Step()) {
                for (int i = clipper.DisplayStart;
                     i < clipper.DisplayEnd; ++i) {

                    const auto& node = *matches[i];

                    const auto alias =
                        studioModelCatalog_.alias(node.key);

                    const auto name = alias.empty()
                        ? node.label
                        : alias + " | " + node.label;

                    ImGui::PushID(node.fileId);

                    if (ImGui::Selectable(name.c_str())) {
                        selected =
                            static_cast<std::uint16_t>(
                                node.fileId);

                        ImGui::CloseCurrentPopup();
                    }

                    ImGui::PopID();
                }
            }

            ImGui::EndChild();

        } catch (const std::exception& error) {
            ImGui::TextWrapped("%s", error.what());
        }

        ImGui::EndPopup();
    }

    ImGui::PopID();
    return selected;
}


void CacheExplorer::createStudioAsset(
    eld::forge::DefinitionFamily family,
    std::optional<std::uint16_t> source) {

    using namespace eld::forge;

    if (authoringHost_) {
        createSharedStudioAsset(
            DefinitionTarget{family, std::nullopt, source});
        return;
    }

    const bool npc = family == DefinitionFamily::Npc;

    auto session = std::make_unique<DefinitionSession>(
        assets_.cache(),
        DefinitionTarget{family, std::nullopt, source});

    auto draft = session->draft();

    if (auto* value =
            std::get_if<eld::npc::NpcDefinition>(&draft)) {

        value->name = source
            ? value->name + " (copy)"
            : "New NPC";

    } else if (auto* value =
            std::get_if<
                eld::location::LocationDefinition>(&draft)) {

        value->name = source
            ? value->name + " (copy)"
            : "New object";
    }

    session->replace(std::move(draft));

    CacheSelection selection;

    selection.type = npc
        ? CacheTreeNodeType::Npc
        : CacheTreeNodeType::Location;

    selection.label = npc
        ? "New NPC draft"
        : "New object draft";

    selection.key =
        "studio/draft/" +
        std::to_string(++studioDraftSerial_);

    studioDefinitionDrafts_.emplace(
        selection.key, std::move(session));

    studioCreatedAssets_.push_back(selection);

    state_.selection = selection;
    lastSelectedKey_ = selection.key;

    handleSelectionChanged();

    studioDefinitionStatus_ =
        "New draft created. Native ID assigned on publication.";
}

void CacheExplorer::renderStudioAssetActions() {
    using namespace eld::forge;

    const auto perform = [&](auto&& action) {
        try {
            action();
        } catch (const std::exception& error) {
            studioDefinitionStatus_ = error.what();
        }
    };

    if (ui::iconButton("CanvasActionPlus", ui::Icon::Plus, "+ Create", ImVec2(32, 30))) {
        ImGui::OpenPopup("CreateStudioAsset");
    }

    if (ImGui::BeginPopup("CreateStudioAsset")) {

        if (ImGui::MenuItem("NPC"))
            perform([&] {
                createStudioAsset(DefinitionFamily::Npc);
            });

        if (ImGui::MenuItem("World object"))
            perform([&] {
                createStudioAsset(DefinitionFamily::Location);
            });

        ImGui::EndPopup();
    }

    ImGui::SameLine();

    const auto selection = state_.selection;

    const bool duplicable =
        selection.definitionId >= 0 &&
        selection.definitionId <= 65535 &&
        (selection.type == CacheTreeNodeType::Npc ||
         selection.type == CacheTreeNodeType::Location);

    ImGui::BeginDisabled(!duplicable);

    if (ui::iconButton("CanvasActionCopy", ui::Icon::Copy, "Duplicate asset", ImVec2(32, 30))) {
        perform([&] {
            createStudioAsset(
                selection.type == CacheTreeNodeType::Npc
                    ? DefinitionFamily::Npc
                    : DefinitionFamily::Location,
                static_cast<std::uint16_t>(
                    selection.definitionId));
        });
    }

    ImGui::EndDisabled();

    ImGui::SameLine();

    if (ui::iconButton("CanvasActionStorage", ui::Icon::Storage, "Open drafts", ImVec2(32, 30))) {
        ImGui::OpenPopup("StudioOpenDrafts");
    }

    if (ImGui::BeginPopup("StudioOpenDrafts")) {

        if (authoringHost_)
            perform([&] { discoverSharedStudioAssets(); });


        if (studioCreatedAssets_.empty())
            ImGui::TextDisabled("No open asset drafts");

        for (const auto& asset : studioCreatedAssets_) {

            const auto found =
                studioDefinitionDrafts_.find(asset.key);

            if (found == studioDefinitionDrafts_.end() ||
                !found->second)
                continue;

            std::string name = asset.label;

            const auto& draft = found->second->draft();

            if (const auto* npc =
                    std::get_if<
                        eld::npc::NpcDefinition>(&draft))
                name = npc->name;

            if (const auto* object =
                    std::get_if<
                        eld::location::LocationDefinition>(
                            &draft))
                name = object->name;

            ImGui::PushID(asset.key.c_str());

            if (ImGui::Selectable(
                    name.c_str(),
                    state_.selection.key == asset.key)) {

                state_.selection = asset;
                lastSelectedKey_ = asset.key;

                handleSelectionChanged();
            }

            ImGui::PopID();
        }

        ImGui::EndPopup();
    }

    ImGui::SameLine();

    if (ui::iconButton("CanvasActionDownload", ui::Icon::Download, "Save drafts", ImVec2(32, 30))) {
        perform([&] { saveStudioAssetDrafts(); });
    }

    ImGui::SameLine();


    if (ui::iconButton("CanvasActionRestart", ui::Icon::Restart, "Restore drafts", ImVec2(32, 30)))
        ImGui::OpenPopup("RestoreStudioDrafts");

    if (ImGui::BeginPopupModal(
            "RestoreStudioDrafts", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {

        ImGui::TextWrapped(
            "Open a saved draft checkpoint directory.");

        ImGui::InputText(
            "Directory",
            studioRestorePath_.data(),
            studioRestorePath_.size());

        if (ImGui::Button("Restore")) {
            perform([&] {
                restoreStudioAssetDrafts(
                    studioRestorePath_.data());

                ImGui::CloseCurrentPopup();
            });
        }

        ImGui::SameLine();

        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }

    ImGui::SameLine();

    if (ui::iconButton("CanvasActionAssetComposition", ui::Icon::AssetComposition, "Publish", ImVec2(32, 30)))
        ImGui::OpenPopup("PublishStudioAssets");

    if (ImGui::BeginPopupModal(
            "PublishStudioAssets", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {

        ImGui::TextWrapped(
            "Publish all asset drafts into a new cache. "
            "The original cache will not be modified.");

        ImGui::InputText(
            "Destination",
            studioPublishPath_.data(),
            studioPublishPath_.size());

        if (ImGui::Button("Publish assets")) {
            perform([&] {
                publishStudioAssetDrafts(
                    studioPublishPath_.data());

                ImGui::CloseCurrentPopup();
            });
        }

        ImGui::SameLine();

        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }

    ImGui::SameLine();

    if (ImGui::Button("Advanced")) {
        ImGui::OpenPopup("StudioAdvancedAssets");
    }

    if (ImGui::BeginPopup("StudioAdvancedAssets")) {

        if (ImGui::MenuItem("Model authoring"))
            modelForgeOpen_ = true;

        if (ImGui::MenuItem("Image authoring"))
            imageForgeOpen_ = true;

        if (ImGui::MenuItem("Animation authoring"))
            animationForgeOpen_ = true;

        if (ImGui::MenuItem("Definition authoring"))
            definitionForgeOpen_ = true;

        ImGui::EndPopup();
    }

    if (!studioDefinitionStatus_.empty())
        ImGui::TextWrapped(
            "%s", studioDefinitionStatus_.c_str());
}

void CacheExplorer::saveStudioAssetDrafts() {
    using namespace eld::forge;

    if (authoringHost_) {
        bool localChanges = false;

        for (const auto& [key, session] :
                studioDefinitionDrafts_) {
            if (session && !sharedDefinitions_.contains(key)) {
                localChanges = true;
                break;
            }
        }

        if (!localChanges) {
            studioDefinitionStatus_ =
                "Use Save on the current asset document";
            return;
        }
    }

    const auto directory =
        sourceCachePath_.parent_path() /
        (sourceCachePath_.filename().string() +
         ".studio-drafts");

    std::filesystem::create_directories(directory);

    // A separate save directory preserves earlier checkpoints.
    std::size_t revision = 1;

    while (std::filesystem::exists(
        directory / std::to_string(revision)))
        ++revision;

    const auto destination =
        directory / std::to_string(revision);

    if (!std::filesystem::create_directory(destination))
        throw std::runtime_error(
            "Cannot create draft checkpoint");

    std::size_t saved = 0;

    try {
        for (const auto& [key, session] :
                studioDefinitionDrafts_) {

            if (!session || sharedDefinitions_.contains(key))
                continue;

            const auto path =
                destination /
                ("asset-" +
                 std::to_string(saved + 1) + ".json");

            CommandWriter{}.save(
                path, session->recipe());

            ++saved;
        }

    } catch (...) {
        std::filesystem::remove_all(destination);
        throw;
    }

    studioDefinitionStatus_ =
        "Saved " + std::to_string(saved) +
        " drafts to " + destination.string();
}


void CacheExplorer::restoreStudioAssetDrafts(
    const std::filesystem::path& directory) {

    using namespace eld::forge;
    namespace fs = std::filesystem;

    if (!fs::is_directory(directory))
        throw std::runtime_error(
            "Choose an existing checkpoint directory");

    decltype(studioDefinitionDrafts_) restored;
    std::vector<CacheSelection> selections;

    auto serial = studioDraftSerial_;

    for (const auto& entry :
            fs::directory_iterator(directory)) {

        if (!entry.is_regular_file() ||
            entry.path().extension() != ".json")
            continue;

        const auto recipe =
            CommandReader{}.load(entry.path());

        const auto* target =
            std::get_if<DefinitionTarget>(&recipe.target);

        if (!target)
            throw std::runtime_error(
                "Checkpoint contains a non-definition recipe");

        if (target->family != DefinitionFamily::Npc &&
            target->family != DefinitionFamily::Location)
            throw std::runtime_error(
                "Unsupported draft definition family");

        auto session =
            std::make_unique<DefinitionSession>(
                assets_.cache(), *target);

        session->execute(recipe);

        CacheSelection selection;

        selection.type =
            target->family == DefinitionFamily::Npc
                ? CacheTreeNodeType::Npc
                : CacheTreeNodeType::Location;

        selection.key =
            "studio/draft/" + std::to_string(++serial);

        selection.label =
            target->family == DefinitionFamily::Npc
                ? "Restored NPC"
                : "Restored object";

        if (target->id)
            selection.definitionId = *target->id;

        restored.emplace(
            selection.key, std::move(session));

        selections.push_back(std::move(selection));
    }

    if (restored.empty())
        throw std::runtime_error(
            "No definition recipes found");

    // Merge only after every recipe has been loaded.
    studioDefinitionDrafts_.merge(restored);

    studioCreatedAssets_.insert(
        studioCreatedAssets_.end(),
        selections.begin(), selections.end());

    studioDraftSerial_ = serial;

    state_.selection = selections.front();
    lastSelectedKey_ = state_.selection.key;

    handleSelectionChanged();

    studioDefinitionStatus_ =
        "Restored " +
        std::to_string(selections.size()) +
        " asset drafts";
}


void CacheExplorer::publishStudioAssetDrafts(
    const std::filesystem::path& destination,bool omitUncommittedModels) {

    using namespace eld::forge;
    using nlohmann::json;
    namespace fs = std::filesystem;

    if (destination.empty())
        throw std::runtime_error("Choose a destination");

    const auto source =
        fs::canonical(sourceCachePath_);

    const auto output =
        fs::weakly_canonical(destination);

    const auto relative =
        output.lexically_relative(source);

    if (output == source ||
        (!relative.empty() &&
         *relative.begin() != ".."))
        throw std::runtime_error(
            "Destination must be outside the source cache");

    if (fs::exists(output))
        throw std::runtime_error(
            "Destination already exists");

    json document;
    std::optional<std::string> expectedSource;

    if (authoringHost_) {
        if (!authoringHost_->tryAccess(
                [&](auto& workspace) {

            const auto status=workspace.status();
            for (const auto& [name,summary]:status.at("drafts").items())
                if (!omitUncommittedModels && workspace.modelRevision(name) && !summary.value("delivered",false) &&
                    summary.value("history_cursor",0)>0 &&
                    (!summary.value("document_managed",false) || summary.value("document_saved",false)))
                    throw std::runtime_error("Commit model draft '"+name+"' before publishing (uncommitted models are not exported).");
            const auto result = workspace.run({
                {"op", "export-plan"},
                {"session", workspace.localEditorSession()}
            });

            if (!result.value("ok", false))
                throw std::runtime_error(
                    result.value("message",
                        "Cannot export shared project"));

            document = result.at("plan");
            expectedSource =
                result.at("source_snapshot")
                    .template get<std::string>();

        })) {
            throw std::runtime_error(
                "Forge is busy; retry publication");
        }
    } else {
        throw std::runtime_error(
            "Launch Studio with --host-authoring "
            "to publish the shared project");
    }

    // Preserve the existing Forge publication plan,
    // including delivered dependencies and world edits.
    auto& steps = document.at("steps");

    json definitions = json::array();

    std::set<std::pair<DefinitionFamily, std::uint16_t>>
        edited;

    std::size_t serial = 0;

    for (const auto& [key, session] :
            studioDefinitionDrafts_) {

        if (!session || sharedDefinitions_.contains(key))
            continue;

        const auto target = session->target();

        if (target.id &&
            !edited.emplace(
                target.family, *target.id).second)
            throw std::runtime_error(
                "Multiple Studio drafts edit the same asset");

        const auto validation = session->validate();

        if (!validation.valid())
            throw std::runtime_error(
                key + ": " +
                validation.errors.front().message);

        definitions.push_back({
            {"name", "studio-definition-" +
                std::to_string(++serial)},
            {"recipe", json::parse(
                CommandWriter{}.write(session->recipe()))}
        });
    }

    // Insert definition changes before world construction.
    // Existing delivered assets retain their original order.
    json combined = json::array();
    bool inserted = false;

    for (const auto& step : steps) {
        const auto& target =
            step.at("recipe").at("target");

        if (!inserted &&
            target.at("type") == "world") {

            for (const auto& definition : definitions)
                combined.push_back(definition);

            inserted = true;
        }

        combined.push_back(step);
    }

    if (!inserted) {
        for (const auto& definition : definitions)
            combined.push_back(definition);
    }

    if (combined.empty())
        throw std::runtime_error(
            "No project changes to publish");

    steps = std::move(combined);

    const auto plan =
        PublicationPlan::readSelfContained(
            document.dump());

    auto staging = output;
    staging += ".publishing";

    if (!fs::create_directory(staging))
        throw std::runtime_error(
            "Cannot create publication staging directory");

    try {
        // Reject symlinks to avoid copying references back
        // into the original cache.
        for (const auto& entry :
                fs::recursive_directory_iterator(source)) {
            if (entry.is_symlink())
                throw std::runtime_error(
                    "Source cache contains symbolic links");
        }

        fs::copy(
            source, staging,
            fs::copy_options::recursive);

        PublicationResult result;

        {
            const eld::cache::Cache candidate(staging);

            result = plan.publish(
                candidate,
                expectedSource
                    ? std::optional<std::string_view>(
                        *expectedSource)
                    : std::nullopt);
        }

        {
            std::ofstream report(
                staging / "studio-publication.json");

            report << writePublicationResult(result);

            report.close();

            if (!report)
                throw std::runtime_error(
                    "Cannot save publication report");
        }

        if (fs::exists(output))
            throw std::runtime_error(
                "Destination appeared during publication");

        fs::rename(staging, output);

        studioDefinitionStatus_ =
            "Project published: " + output.string();

        worldForgeStatus_ = studioDefinitionStatus_;
        cacheReloadStatus_ = studioDefinitionStatus_;

    } catch (...) {
        fs::remove_all(staging);
        throw;
    }
}


bool CacheExplorer::syncStudioDefinition(
    const eld::forge::DefinitionTarget& target,
    bool open) {

    using namespace eld::forge;
    using nlohmann::json;

    if (!authoringHost_)
        return false;

    const auto key = state_.selection.key;
    if (auto found = sharedDefinitions_.find(key); found != sharedDefinitions_.end())
        found->second.fresh = false;
    bool refreshed = false;

    const bool accessed = authoringHost_->tryAccess(
        [&](auto& workspace) {

        auto binding = sharedDefinitions_.find(key);

        if (binding == sharedDefinitions_.end()) {

            if (!target.id)
                throw std::runtime_error(
                    "New shared asset creation is not connected yet");

            const auto name =
                std::string("definition-") +
                std::string(definitionFamilyName(target.family)) +
                "-" + std::to_string(*target.id);

            const auto status = workspace.status();

            std::string resolved = name;

            const auto encoded = json::parse(
                CommandWriter{}.write(
                    CommandSequence{target, {}}));

            // Discover existing drafts created by AI agents,
            // even when they use a different draft name.
            for (const auto& [candidate, summary] :
                    status.at("drafts").items()) {

                if (summary.value("shared",false) && summary.at("target") ==
                        encoded.at("target")) {
                    resolved = candidate;
                    break;
                }
            }

            if (!workspace.definitionRevision(resolved)) {

                if (!open)
                    return;
                resolved=name+"-"+std::to_string(status.at("change").template get<std::uint64_t>());

                const auto result = workspace.run({
                    {"op", "open"},
                    {"session", workspace.localEditorSession()},
                    {"draft", resolved},
                    {"id", "open-" + resolved},
                    {"target", encoded.at("target")},
                    {"shared", true}, {"document",true}
                });

                if (!result.value("ok", false))
                    throw std::runtime_error(
                        result.value("message",
                            "Cannot open shared definition"));
            }

            binding = sharedDefinitions_.emplace(
                key,
                SharedDefinitionView{
                    resolved, UINT64_MAX, UINT64_MAX
                }).first;
        }

        auto& view = binding->second;

        auto revision = workspace.definitionRevision(view.name);
        if (revision && !revision->delivered) {
            const auto status=workspace.status();
            const auto& summary=status.at("drafts").at(view.name);
            if (!summary.value("document_managed",false) && summary.at("owner")==status.at("world_builder")) {
                const auto result=workspace.run({{"op","save_document"},{"session",workspace.localEditorSession()},
                    {"draft",view.name},{"revision",revision->revision},
                    {"id","save-document-"+std::to_string(status.at("change").template get<std::uint64_t>())}});
                if (!result.value("ok",false)) throw std::runtime_error(result.value("message","Cannot checkpoint legacy draft"));
                documentSaveStates_[view.name]={true,false,false,true};
                revision=workspace.definitionRevision(view.name);
            }
        }
        if (!revision || !revision->shared)
            throw std::runtime_error("Shared definition unavailable (a private draft is not editable here)");

        if (view.previewRevision != revision->previewRevision ||
            !studioDefinitionDrafts_[key]) {

            const auto& authoritative =
                workspace.definitionInspection(view.name);

            // The UI owns only a copy for rendering.
            auto snapshot =
                std::make_unique<DefinitionSession>(
                    authoritative);

            studioDefinitionDrafts_[key] =
                std::move(snapshot);

            refreshed = true;
        }

        view.revision = revision->revision;
        view.previewRevision = revision->previewRevision;
        view.fresh = true;
        view.delivered = revision->delivered;
        view.canUndo = revision->canUndo;
        view.canRedo = revision->canRedo;
    });

    if (!accessed) {
        if (auto found = sharedDefinitions_.find(key); found != sharedDefinitions_.end())
            found->second.fresh = false;
        return false;
    }

    if (refreshed)
        previewStudioDefinition();

    return sharedDefinitions_.contains(key);
}

void CacheExplorer::flushDefinitionTransaction(bool blocking) {
    if (!pendingDefinitionTransaction_ || !authoringHost_) return;
    const auto transaction = *pendingDefinitionTransaction_;
    bool refreshed = false;
    bool accessed = false;
    try {
        const auto execute = [&](auto& workspace) {
            const auto result = transaction.operation == DefinitionTransaction::Operation::Replace
                ? workspace.applyDefinition(workspace.localEditorSession(), transaction.name,
                    transaction.expectedRevision, transaction.requestId(),
                    eld::forge::CommandSequence{transaction.target,
                        {eld::forge::DefinitionCommand{*transaction.value, std::nullopt}}})
                : workspace.run({
                    {"op", transaction.operationName()}, {"session", workspace.localEditorSession()},
                    {"draft", transaction.name}, {"revision", transaction.expectedRevision},
                    {"id", transaction.requestId()}});
            if (!result.value("ok", false))
                throw std::runtime_error(result.value("message", "Definition transaction rejected"));
            // Snapshot the accepted revision under the same lock. A second
            // tryAccess would let a successful transaction look uncommitted.
            const auto revision = workspace.definitionRevision(transaction.name);
            if (!revision) throw std::runtime_error("Accepted draft is unavailable");
            studioDefinitionDrafts_[transaction.key] = std::make_unique<eld::forge::DefinitionSession>(
                workspace.definitionInspection(transaction.name));
            sharedDefinitions_[transaction.key] = SharedDefinitionView{
                transaction.name, revision->revision, revision->previewRevision, true,
                revision->delivered, revision->canUndo, revision->canRedo};
            refreshed = transaction.key == state_.selection.key;
        };
        if (blocking) {
            authoringHost_->access(execute);
            accessed = true;
        } else accessed = authoringHost_->tryAccess(execute);
        if (!accessed) return; // No request was executed. Keep its original revision.
        pendingDefinitionTransaction_.reset();
        studioDefinitionStatus_.clear();
        if (refreshed) previewStudioDefinition();
    } catch (const std::exception& error) {
        // Never automatically rebase or retry a rejected/uncertain transaction.
        pendingDefinitionTransaction_.reset();
        if (auto view = sharedDefinitions_.find(transaction.key); view != sharedDefinitions_.end())
            view->second.fresh = false;
        studioDefinitionStatus_ = error.what();
        if (blocking) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
            "Definition transaction %s: %s", transaction.requestId().c_str(), error.what());
    }
}

void CacheExplorer::submitStudioDefinition(const eld::forge::DefinitionDraft& value) {
    const auto key = state_.selection.key;
    const auto& view = sharedDefinitions_.at(key);
    if (pendingDefinitionTransaction_)
        throw std::runtime_error("An edit is waiting for Forge");
    if (view.delivered) throw std::runtime_error("Delivered definition is sealed");
    if (studioDefinitionDrafts_.at(key)->draft() == value) return;
    pendingDefinitionTransaction_ = DefinitionTransaction{
        key, view.name, view.revision, studioDefinitionDrafts_.at(key)->target(),
        DefinitionTransaction::Operation::Replace, value};
    flushDefinitionTransaction();
}

void CacheExplorer::studioDefinitionHistory(const char* operation) {
    const auto key = state_.selection.key;
    const auto& view = sharedDefinitions_.at(key);
    if (pendingDefinitionTransaction_) throw std::runtime_error("An edit is waiting for Forge");
    if (view.delivered || !view.fresh) return;
    const bool undo = std::string_view(operation) == "undo";
    if (!undo && std::string_view(operation) != "redo")
        throw std::invalid_argument("Unknown definition history operation");
    if ((undo && !view.canUndo) || (!undo && !view.canRedo)) return;
    pendingDefinitionTransaction_ = DefinitionTransaction{
        key, view.name, view.revision, studioDefinitionDrafts_.at(key)->target(),
        undo ? DefinitionTransaction::Operation::Undo : DefinitionTransaction::Operation::Redo,
        std::nullopt};
    flushDefinitionTransaction();
}


void CacheExplorer::discoverSharedStudioAssets() {
    using namespace eld::forge;
    using nlohmann::json;

    if (!authoringHost_)
        return;

    const bool accessed = authoringHost_->tryAccess(
        [&](auto& workspace) {

        const auto status = workspace.status();

        for (const auto& [name, summary] :
                status.at("drafts").items()) {

            if (!summary.value("shared",false))
                continue;

            if (!workspace.definitionRevision(name))
                continue;

            const auto& authoritative =
                workspace.definitionInspection(name);

            const auto target = authoritative.target();

            if (target.family != DefinitionFamily::Npc &&
                target.family != DefinitionFamily::Location)
                continue;

            std::string key = "studio/draft/" + name;
            std::optional<CacheSelection> nativeSelection;
            if (target.id && !summary.value("delivered",false)) {
                const auto kind=target.family==DefinitionFamily::Npc
                    ? eld::asset::AssetKind::Npc : eld::asset::AssetKind::Location;
                if (const auto* node=assetnav::find(state_.rootNode,{kind,*target.id})) {
                    nativeSelection=assetnav::selection(*node);
                    key=nativeSelection->key;
                }
            }

            // Reuse an existing presentation binding.
            for (const auto& [candidate, binding] :
                    sharedDefinitions_) {

                if (binding.name == name) {
                    key = candidate;
                    break;
                }
            }

            const auto revision =
                workspace.definitionRevision(name);

            auto& binding = sharedDefinitions_[key];

            const bool preserveActive = key==state_.selection.key &&
                studioDefinitionDrafts_.contains(key) && studioDefinitionDrafts_.at(key);
            if (!preserveActive && (!studioDefinitionDrafts_[key] ||
                binding.previewRevision !=
                    revision->previewRevision)) {

                studioDefinitionDrafts_[key] =
                    std::make_unique<DefinitionSession>(
                        authoritative);
            }

            if (!preserveActive) binding = SharedDefinitionView{
                name,
                revision->revision,
                revision->previewRevision, true,
                revision->delivered, revision->canUndo, revision->canRedo
            };

            const auto found = std::find_if(
                studioCreatedAssets_.begin(),
                studioCreatedAssets_.end(),
                [&](const auto& asset) {
                    return asset.key == key;
                });

            if (found != studioCreatedAssets_.end())
                continue;

            CacheSelection selection=nativeSelection.value_or(CacheSelection{});

            selection.type =
                target.family == DefinitionFamily::Npc
                    ? CacheTreeNodeType::Npc
                    : CacheTreeNodeType::Location;

            selection.key = key;
            if (!nativeSelection) selection.label = name+(summary.value("delivered",false)?" (committed)":"");

            if (target.id)
                selection.definitionId = *target.id;

            studioCreatedAssets_.push_back(
                std::move(selection));
        }
    });

    if (!accessed)
        throw std::runtime_error(
            "Forge busy; retry opening drafts");
}

void CacheExplorer::createSharedStudioAsset(
    const eld::forge::DefinitionTarget& target) {

    using namespace eld::forge;
    using nlohmann::json;

    std::string name;

    const bool accessed = authoringHost_->tryAccess(
        [&](auto& workspace) {

        const auto status = workspace.status();

        // Names remain unique across service restarts.
        do {
            name = "studio-asset-" + std::to_string(status.at("change").template get<std::uint64_t>())+
                "-" + std::to_string(++studioDraftSerial_);
        } while (status.at("drafts").contains(name));

        const auto encoded = json::parse(
            CommandWriter{}.write(
                CommandSequence{target, {}}));

        const auto result = workspace.run({
            {"op", "open"},
            {"session", workspace.localEditorSession()},
            {"draft", name},
            {"id", "open-" + name},
            {"target", encoded.at("target")},
            {"shared", true}, {"document",true}
        });

        if (!result.value("ok", false))
            throw std::runtime_error(
                result.value("message",
                    "Cannot create shared asset"));
    });

    if (!accessed)
        throw std::runtime_error(
            "Forge busy; retry creating asset");

    discoverSharedStudioAssets();

    const auto key = "studio/draft/" + name;

    const auto found = std::find_if(
        studioCreatedAssets_.begin(),
        studioCreatedAssets_.end(),
        [&](const auto& asset) {
            return asset.key == key;
        });

    if (found == studioCreatedAssets_.end())
        throw std::runtime_error(
            "Asset created; reopen the shared draft browser");

    state_.selection = *found;
    lastSelectedKey_ = key;

    handleSelectionChanged();

    auto next =
        studioDefinitionDrafts_.at(key)->draft();

    if (auto* npc =
            std::get_if<eld::npc::NpcDefinition>(&next)) {

        npc->name = target.copyFrom
            ? npc->name + " (copy)"
            : "New NPC";

    } else if (auto* object =
            std::get_if<
                eld::location::LocationDefinition>(&next)) {

        object->name = target.copyFrom
            ? object->name + " (copy)"
            : "New object";
    }

    submitStudioDefinition(next);
    if (!target.copyFrom && !target.id)
        newDefinitionModelPrompt_=key;

    studioDefinitionStatus_ =
        "New asset (unsaved)";
}


}
