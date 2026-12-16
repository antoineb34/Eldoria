#include "explorer/CacheExplorer.h"

#include <algorithm>
#include <limits>

#include <imgui.h>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"

namespace eld::elforge {

void CacheExplorer::renderModelForge() {
    using namespace eld::forge;
    if (!modelForgeOpen_) {
        return;
    }
    if (!ImGui::Begin("Model Forge", &modelForgeOpen_)) {
        ImGui::End();
        return;
    }

    const auto perform = [&](auto&& action) {
        try {
            action();
        } catch (const std::exception& error) {
            modelForgeStatus_ = error.what();
        }
    };
    if (ImGui::Button("New model")) perform([&] {
        modelSession_ = std::make_unique<ModelSession>(cache_, NewModel{});
        modelForgeStatus_ = "Empty draft opened";
    });
    ImGui::SameLine();
    if (ImGui::Button("Open selected model")) perform([&] {
        const auto& selected = state_.selection;
        if (selected.type != CacheTreeNodeType::Model || selected.fileId < 0 ||
            selected.fileId > std::numeric_limits<assets::model::ModelId>::max()) {
            throw ForgeError(ErrorKind::Target, "Select a native model in the cache explorer");
        }
        modelSession_ = std::make_unique<ModelSession>(cache_, StoredModel{static_cast<assets::model::ModelId>(selected.fileId)});
        modelForgeStatus_ = "Model draft opened";
    });
    ImGui::InputText("Recipe file", modelRecipePath_.data(), modelRecipePath_.size());
    if (ImGui::Button("Open and apply recipe")) perform([&] {
        const auto recipe = CommandReader{}.load(modelRecipePath_.data());
        const auto* target = std::get_if<ModelTarget>(&recipe.target);
        if (!target) {
            throw ForgeError(ErrorKind::Target, "Open this recipe in Image Forge");
        }
        auto session = std::make_unique<ModelSession>(cache_, *target);
        CommandExecutor{}.execute(*session, recipe);
        modelSession_ = std::move(session);
        modelForgeStatus_ = "Recipe applied to draft";
    });

    if (modelSession_) {
        auto& session = *modelSession_;
        const auto& document = session.draft().document;
        ImGui::Text("%zu meshes, %zu materials", document.meshes.size(), document.materials.size());
        if (ImGui::Button("Add cube")) perform([&] {
            session.execute(AddPrimitive{PrimitiveKind::Cube, "Cube " + std::to_string(document.meshes.size() + 1)});
            modelForgeStatus_ = "Cube added";
        });
        ImGui::SameLine();
        if (ImGui::Button("Undo")) session.undo();
        ImGui::SameLine();
        if (ImGui::Button("Redo")) session.redo();
        ImGui::SameLine();
        if (ImGui::Button("Rollback draft")) session.rollback();

        ImGui::Checkbox("Quantize native colours and opacity", &modelQuantize_);
        const graphics::ModelCompileOptions options{
            .quantizeColor = modelQuantize_, .quantizeAlpha = modelQuantize_, .textures = {}
        };
        const auto show = [&](ModelPreviewKind kind) {
            auto preview = session.preview(kind, options);
            state_.selection = {.type = CacheTreeNodeType::Model, .label = "Model draft", .key = "forge/model-draft"};
            lastSelectedKey_ = state_.selection.key;
            handleSelectionChanged();
            state_.activeRenderModel = std::move(preview);
            state_.modelTransform = {};
            if (const auto& bounds = state_.activeRenderModel->bounds; bounds) {
                state_.viewportCameraPivot = (bounds->minimum + bounds->maximum) * 0.5f;
                state_.viewportCameraDistance = std::max(8.0f, (bounds->maximum - bounds->minimum).length() * 2);
            }
            modelForgeStatus_ = "Preview updated";
        };
        if (ImGui::Button("Show editable preview")) perform([&] { show(ModelPreviewKind::Editable); });
        ImGui::SameLine();
        if (ImGui::Button("Show compiled preview")) perform([&] { show(ModelPreviewKind::Compiled); });
        if (ImGui::Button("Validate")) perform([&] {
            const auto validation = session.validate(options);
            modelForgeStatus_ = validation.valid() ? "Draft is representable" : validation.errors.front().message;
        });
        ImGui::SameLine();
        if (ImGui::Button("Commit to isolated cache copy")) perform([&] {
            const auto result = session.commit(options);
            modelLibrary_.reload(result.id);
            state_.rootNode = treeBuilder_.build(cache_, textureStore_.listIds());
            const auto id = std::to_string(result.id);
            state_.selection = {.type = CacheTreeNodeType::Model, .label = "Model " + id,
                                .key = "index/1/file/" + id, .indexId = 1, .fileId = result.id};
            lastSelectedKey_ = state_.selection.key;
            handleSelectionChanged();
            modelForgeStatus_ = "Model " + id + " published and reloaded";
        });
    }
    if (!modelForgeStatus_.empty()) {
        ImGui::TextWrapped("%s", modelForgeStatus_.c_str());
    }
    ImGui::End();
}

}
