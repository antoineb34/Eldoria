#include "explorer/CacheExplorer.h"

#include <algorithm>
#include <limits>
#include <tuple>
#include <imgui.h>

#include "archive/ArchiveReader.h"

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
        definitionSession_ = std::make_unique<DefinitionSession>(cache_, target);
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
        auto session = std::make_unique<DefinitionSession>(cache_, *target);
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
        if (ImGui::Button("Commit draft to cache")) perform([&] {
            const auto published = session.commit();
            definitionForgeStatus_ = "Published definition " + std::to_string(*published.id);
            const auto file = cache_.open(cache::IndexId::Config).get(2);
            auto snapshot = std::make_shared<const archive::Archive>(archive::ArchiveReader{}.read(file));
            std::apply([&](auto&... stores) { (stores.refresh(snapshot, file.entry()), ...); },
                       std::tie(floorStore_, identityKitStore_, itemStore_, locationStore_, messageStore_,
                                messageAnimationStore_, npcStore_, parameterStore_, sequenceStore_,
                                spotAnimationStore_, varbitStore_, varpStore_));
            definitionSnapshot_ = std::move(snapshot);
            state_.rootNode = treeBuilder_.build(cache_, textureStore_.listIds());
            handleSelectionChanged();
        });
    }
    if (!definitionForgeStatus_.empty()) ImGui::TextWrapped("%s", definitionForgeStatus_.c_str());
    ImGui::End();
}

}
