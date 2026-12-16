#include "explorer/CacheExplorer.h"

#include <algorithm>
#include <limits>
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
    {CacheTreeNodeType::Widget, DefinitionFamily::Widget},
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
    const auto archiveFor = [&](DefinitionFamily family) {
        return family == DefinitionFamily::Widget ? widgetArchive_ : definitionArchive_;
    };
    const auto open = [&](DefinitionTarget target) {
        auto archive = archiveFor(target.family);
        archive->refresh();
        definitionSession_ = std::make_unique<DefinitionSession>(std::move(archive), target);
        syncFields();
        definitionForgeStatus_.clear();
    };
    if (ImGui::Button("Open selected definition")) perform([&] {
        const auto& selected = state_.selection;
        const auto match = std::ranges::find(Families, selected.type, &std::pair<CacheTreeNodeType, DefinitionFamily>::first);
        if (match == std::end(Families) || selected.definitionId < 0 ||
            selected.definitionId > std::numeric_limits<std::uint16_t>::max()) {
            throw ForgeError(ErrorKind::Target, "Select a configuration definition in the explorer");
        }
        open({match->second, static_cast<std::uint16_t>(selected.definitionId)});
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
        auto session = std::make_unique<DefinitionSession>(archiveFor(target->family), *target);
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
        } else {
            ImGui::Text("New %s", definitionFamilyName(target.family).data());
        }
        ImGui::SeparatorText("Fields");
        ImGui::InputTextMultiline("##DefinitionFields", definitionFields_.data(), definitionFields_.size(), {-1.f, 235.f});
        if (ImGui::Button("Apply fields")) perform([&] {
            session.execute(DefinitionCommand{definitionFields_.data()});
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
        if (ImGui::Button("Validate")) perform([&] {
            const auto result = session.validate();
            definitionForgeStatus_ = result.valid() ? "Draft is representable" : result.errors.front().message;
        });
        ImGui::SameLine();
        if (ImGui::Button("Commit draft to cache")) perform([&] {
            const auto published = session.commit();
            definitionForgeStatus_ = "Published definition " + std::to_string(*published.id);
            state_.rootNode = treeBuilder_.build(cache_, textureStore_.listIds());
            handleSelectionChanged();
        });
    }
    if (!definitionForgeStatus_.empty()) ImGui::TextWrapped("%s", definitionForgeStatus_.c_str());
    ImGui::End();
}

}
