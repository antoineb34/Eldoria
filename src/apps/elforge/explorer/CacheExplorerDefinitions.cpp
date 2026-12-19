#include <set>
#include "ui/IconButton.h"
#include "publication/PublicationPlan.h"
#include "live/LiveWorkspace.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include "explorer/CacheExplorer.h"
#include "appearance/NpcAppearanceBuilder.h"
#include "appearance/LocationAppearanceBuilder.h"
#include <cstdio>
#include <type_traits>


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

    if (found == studioDefinitionDrafts_.end())
        return;

    const auto& draft = found->second->draft();

    resetAnimationView();
    state_.activeModel.reset();
    state_.activePose.reset();

    if (const auto* npc =
            std::get_if<eld::npc::NpcDefinition>(&draft)) {

        state_.activeNpc =
            std::make_shared<eld::npc::NpcDefinition>(*npc);

        const eld::graphics::NpcAppearanceBuilder builder;

        auto model = builder.build(*npc, assets_.models);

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
                buildPreview(*object, assets_.models);

        if (model) {
            state_.activeModel = *model;
            state_.activeRenderModel =
                modelLibrary_.create(*model);

            animationSource_ =
                eld::graphics::LocationAppearanceBuilder::
                    buildAnimationSource(
                        *object, assets_.models);

            animationTargetKind_ =
                AnimationTargetKind::Location;

            startAnimationView(object->animationId);
        }
    }
}


void CacheExplorer::renderExplorerNpcEditor() {
    using namespace eld::forge;
    const auto key = state_.selection.key;
    if (!authoringHost_ || !sharedDefinitions_.contains(key) ||
        !studioDefinitionDrafts_.contains(key) || !studioDefinitionDrafts_.at(key)) {
        ImGui::TextDisabled("Shared draft unavailable");
        return;
    }
    try {
        // Refresh before accepting input. A busy service must not accept stale edits.
        const auto target = studioDefinitionDrafts_.at(key)->target();
        if (!syncStudioDefinition(target, false)) {
            ImGui::TextDisabled("Forge busy; waiting for draft");
            return;
        }
        const auto& session = *studioDefinitionDrafts_.at(key);
        auto original = session;
        original.rollback();
        auto next = session.draft();
        auto& npc = std::get<eld::npc::NpcDefinition>(next);
        const auto& base = std::get<eld::npc::NpcDefinition>(original.draft());
        bool changed = false;
        ImGui::TextUnformatted("NPC draft");
        ImGui::TextDisabled("%s", npc == base ? "Original values" : "Modified values");
        const auto reset = [&](auto& value, const auto& baseline) {
            if (value == baseline) return;
            ImGui::SameLine();
            if (ImGui::SmallButton("Reset")) { value = baseline; changed = true; }
        };
        const auto number = [&](const char* label, auto& value, const auto& baseline, int low, int high) {
            ImGui::PushID(label);
            ImGui::TextUnformatted(label);
            reset(value, baseline);
            int v = static_cast<int>(value);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputInt("##value", &v, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue)) {
                value = static_cast<std::remove_reference_t<decltype(value)>>(std::clamp(v, low, high));
                changed = true;
            }
            ImGui::PopID();
        };
        if (ImGui::CollapsingHeader("General", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::PushID("name");
            ImGui::TextUnformatted("Name"); reset(npc.name, base.name);
            std::array<char,4096> name{};
            if (npc.name.size() < name.size()) {
                std::snprintf(name.data(), name.size(), "%s", npc.name.c_str());
                ImGui::SetNextItemWidth(-1);
                if (ImGui::InputText("##value", name.data(), name.size(), ImGuiInputTextFlags_EnterReturnsTrue)) {
                    npc.name = name.data(); changed = true;
                }
            }
            ImGui::PopID();
            ImGui::PushID("combat");
            ImGui::TextUnformatted("Combat level (-1 = none)"); reset(npc.combatLevel, base.combatLevel);
            int combat = npc.combatLevel ? int(*npc.combatLevel) : -1;
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputInt("##value", &combat, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue)) {
                if (combat == -1) { npc.combatLevel.reset(); changed = true; }
                else if (combat >= 0 && combat < 65535) { npc.combatLevel = static_cast<std::uint16_t>(combat); changed = true; }
            }
            ImGui::PopID();
            number("Tile footprint", npc.size, base.size, 1, 127);
            ImGui::PushID("minimap");
            changed |= ImGui::Checkbox("Visible on minimap", &npc.visibleOnMinimap);
            reset(npc.visibleOnMinimap, base.visibleOnMinimap);
            ImGui::PopID();
        }
        if (ImGui::CollapsingHeader("Appearance", ImGuiTreeNodeFlags_DefaultOpen)) {
            number("Horizontal scale (128 = native)", npc.scaleX, base.scaleX, 1, 65535);
            number("Vertical scale (128 = native)", npc.scaleY, base.scaleY, 1, 65535);
        }
        if (ImGui::Button("Restore original values")) ImGui::OpenPopup("##restoreNpc");
        if (ImGui::BeginPopup("##restoreNpc")) {
            ImGui::TextUnformatted("Restore all original NPC fields?");
            if (ImGui::Button("Restore")) { next = original.draft(); changed = true; ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (changed) submitStudioDefinition(next);
        else {
            if (ImGui::SmallButton("Undo")) studioDefinitionHistory("undo");
            ImGui::SameLine();
            if (ImGui::SmallButton("Redo")) studioDefinitionHistory("redo");
        }
        ImGui::TextDisabled("Enter to apply. Shared draft only.");
    } catch (const std::exception& e) { studioDefinitionStatus_ = e.what(); }
    if (!studioDefinitionStatus_.empty()) ImGui::TextWrapped("%s", studioDefinitionStatus_.c_str());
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
        ImGui::TextDisabled(
            "Shared draft | revision %llu",
            static_cast<unsigned long long>(
                sharedDefinitions_.at(selection.key).revision));
    } else {
        ImGui::TextDisabled("Local unpublished draft");
    }
    ImGui::Separator();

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

    if (ImGui::Button("Undo")) perform([&] {
        if (shared)
            studioDefinitionHistory("undo");
        else if (session->undo())
            previewStudioDefinition();
    });

    ImGui::SameLine();

    if (ImGui::Button("Redo")) perform([&] {
        if (shared)
            studioDefinitionHistory("redo");
        else if (session->redo())
            previewStudioDefinition();
    });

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
                "Shared project transactions are already saved";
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
    const std::filesystem::path& destination) {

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

                if (summary.at("target") ==
                        encoded.at("target")) {
                    resolved = candidate;
                    break;
                }
            }

            if (!workspace.definitionRevision(resolved)) {

                if (!open)
                    return;

                const auto result = workspace.run({
                    {"op", "open"},
                    {"session", workspace.localEditorSession()},
                    {"draft", resolved},
                    {"id", "open-" + resolved},
                    {"target", encoded.at("target")},
                    {"shared", true}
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

        const auto revision =
            workspace.definitionRevision(view.name);

        if (!revision)
            throw std::runtime_error(
                "Shared definition no longer exists");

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
    });

    if (!accessed) {
        studioDefinitionStatus_ =
            "Forge busy; waiting for shared draft";
        return false;
    }

    if (refreshed)
        previewStudioDefinition();

    return sharedDefinitions_.contains(key);
}

void CacheExplorer::submitStudioDefinition(
    const eld::forge::DefinitionDraft& value) {

    using namespace eld::forge;

    const auto key = state_.selection.key;
    auto& view = sharedDefinitions_.at(key);

    const auto target =
        studioDefinitionDrafts_.at(key)->target();

    const auto expected = view.revision;

    CommandSequence sequence{
        target,
        {DefinitionCommand{value, std::nullopt}}
    };

    const bool accessed = authoringHost_->tryAccess(
        [&](auto& workspace) {

        const auto result = workspace.applyDefinition(
            workspace.localEditorSession(),
            view.name,
            expected,
            "edit-" + view.name + "-" +
                std::to_string(expected),
            sequence);

        if (!result.value("ok", false))
            throw std::runtime_error(
                result.value("message",
                    "Definition transaction rejected"));
    });

    if (!accessed)
        throw std::runtime_error(
            "Forge busy; retry the edit");

    syncStudioDefinition(target, false);

    studioDefinitionStatus_ =
        "Shared definition transaction saved";
}

void CacheExplorer::studioDefinitionHistory(
    const char* operation) {

    const auto key = state_.selection.key;
    auto& view = sharedDefinitions_.at(key);

    const auto target =
        studioDefinitionDrafts_.at(key)->target();

    const bool accessed = authoringHost_->tryAccess(
        [&](auto& workspace) {

        const auto result = workspace.run({
            {"op", operation},
            {"session", workspace.localEditorSession()},
            {"draft", view.name},
            {"revision", view.revision},
            {"id", std::string(operation) + "-" +
                view.name + "-" +
                std::to_string(view.revision)}
        });

        if (!result.value("ok", false))
            throw std::runtime_error(
                result.value("message",
                    "History transaction rejected"));
    });

    if (!accessed)
        throw std::runtime_error(
            "Forge busy; retry history operation");

    syncStudioDefinition(target, false);

    studioDefinitionStatus_ =
        std::string(operation) + " saved";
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

            if (summary.value("delivered", false))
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

            if (!studioDefinitionDrafts_[key] ||
                binding.previewRevision !=
                    revision->previewRevision) {

                studioDefinitionDrafts_[key] =
                    std::make_unique<DefinitionSession>(
                        authoritative);
            }

            binding = SharedDefinitionView{
                name,
                revision->revision,
                revision->previewRevision
            };

            const auto found = std::find_if(
                studioCreatedAssets_.begin(),
                studioCreatedAssets_.end(),
                [&](const auto& asset) {
                    return asset.key == key;
                });

            if (found != studioCreatedAssets_.end())
                continue;

            CacheSelection selection;

            selection.type =
                target.family == DefinitionFamily::Npc
                    ? CacheTreeNodeType::Npc
                    : CacheTreeNodeType::Location;

            selection.key = key;
            selection.label = name;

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
            name = "studio-asset-" +
                std::to_string(++studioDraftSerial_);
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
            {"shared", true}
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

    studioDefinitionStatus_ =
        "Shared asset created and saved";
}


}
