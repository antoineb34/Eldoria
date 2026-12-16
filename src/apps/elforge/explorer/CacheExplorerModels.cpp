#include "explorer/CacheExplorer.h"

#include <algorithm>
#include <limits>

#include <imgui.h>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "render/scene/Pose.h"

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
        modelSession_ = std::make_unique<ModelSession>(assets_.cache(), NewModel{});
        modelForgeStatus_ = "Empty draft opened";
    });
    ImGui::SameLine();
    if (ImGui::Button("Open selected model")) perform([&] {
        const auto& selected = state_.selection;
        if (selected.type != CacheTreeNodeType::Model || selected.fileId < 0 ||
            selected.fileId > std::numeric_limits<assets::model::ModelId>::max()) {
            throw ForgeError(ErrorKind::Target, "Select a native model in the cache explorer");
        }
        modelSession_ = std::make_unique<ModelSession>(assets_.cache(), StoredModel{static_cast<assets::model::ModelId>(selected.fileId)});
        modelForgeStatus_ = "Model draft opened";
    });
    ImGui::InputText("Recipe file", modelRecipePath_.data(), modelRecipePath_.size());
    if (ImGui::Button("Open and apply recipe")) perform([&] {
        const auto recipe = CommandReader{}.load(modelRecipePath_.data());
        const auto* target = std::get_if<ModelTarget>(&recipe.target);
        if (!target) {
            throw ForgeError(ErrorKind::Target, "Open this recipe in Image Forge");
        }
        auto session = std::make_unique<ModelSession>(assets_.cache(), *target);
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
        if (!document.animations.empty()) {
            modelAnimationClip_ = std::min(modelAnimationClip_, document.animations.size() - 1);
            if (ImGui::BeginCombo("Animation clip", document.animations[modelAnimationClip_].name.c_str())) {
                for (std::size_t index = 0; index < document.animations.size(); ++index) {
                    ImGui::PushID(static_cast<int>(index));
                    const auto& clip = document.animations[index];
                    const auto label = clip.name.empty() ? std::to_string(clip.id) : clip.name;
                    if (ImGui::Selectable(label.c_str(), index == modelAnimationClip_)) {
                        modelAnimationClip_ = index;
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (ImGui::Button("Play animation preview")) perform([&] {
                auto preview = session.previewAnimation(document.animations[modelAnimationClip_].id);
                auto object = preview.object();
                state_.selection = {.type = CacheTreeNodeType::Model, .label = "Animation preview",
                                    .key = "forge/animation-preview"};
                lastSelectedKey_ = state_.selection.key;
                handleSelectionChanged();
                state_.activeRenderModel = std::move(object.model);
                state_.activePose = std::move(object.pose);
                state_.modelTransform = {};
                if (const auto& bounds = state_.activePose->bounds()) {
                    state_.viewportCameraPivot = (bounds->minimum + bounds->maximum) * 0.5f;
                    state_.viewportCameraDistance = std::max(8.0f, (bounds->maximum - bounds->minimum).length() * 2);
                }
                modelAnimationPreview_ = std::move(preview);
                modelForgeStatus_ = "Animation preview running";
            });
        }
        if (modelAnimationPreview_) {
            auto& preview = *modelAnimationPreview_;
            if (ImGui::Button(preview.player.isPlaying() ? "Pause clip" : "Resume clip")) {
                preview.player.setPlaying(!preview.player.isPlaying());
            }
            double time = preview.player.sampleMilliseconds();
            const double first = 0;
            const double last = preview.player.animation()->durationMilliseconds();
            if (last > first && ImGui::SliderScalar("Time (ms)", ImGuiDataType_Double, &time, &first, &last, "%.1f")) {
                perform([&] {
                    preview.player.pause();
                    preview.player.seekMilliseconds(time);
                    state_.activePose = preview.object().pose;
                });
            }
        }
        if (ImGui::Button("Validate")) perform([&] {
            const auto validation = session.validate(options);
            modelForgeStatus_ = validation.valid() ? "Draft is representable" : validation.errors.front().message;
        });
        ImGui::SameLine();
        if (ImGui::Button("Commit to isolated cache copy")) perform([&] {
            const auto result = session.commit(options);
            modelLibrary_.reload(result.id);
            state_.rootNode = treeBuilder_.build(assets_.cache(), assets_.textures.listIds());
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
