#include "explorer/CacheExplorer.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <imgui.h>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "model/ModelWriter.h"

namespace eld::elforge {

void CacheExplorer::clearModelForgePreview() {
    state_.modelForgePreview.reset();
    if (cameraBeforeModelPreview_) {
        state_.camera = cameraBeforeModelPreview_->camera;
        state_.viewportCameraPivot = cameraBeforeModelPreview_->pivot;
        state_.viewportCameraDistance = cameraBeforeModelPreview_->distance;
        cameraBeforeModelPreview_.reset();
    }
}

void CacheExplorer::renderModelForge() {
    if (!modelForgeOpen_) {
        clearModelForgePreview();
        return;
    }
    const auto* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + std::max(0.0f, viewport->WorkSize.x - 460.0f),
                                  viewport->WorkPos.y + 60.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(440.0f, 430.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Model Forge", &modelForgeOpen_)) {
        ImGui::End();
        return;
    }

    using namespace eld::forge;
    const auto perform = [&](auto action) {
        try {
            action();
        } catch (const std::exception& error) {
            modelForgeStatus_ = error.what();
        }
    };
    const auto open = [&](ModelTarget target) {
        modelSession_ = std::make_unique<ModelSession>(modelStore_, textureStore_, std::move(target));
        clearModelForgePreview();
        modelForgeStatus_ = "Draft opened";
    };
    const auto show = [&] {
        const bool fit = !state_.modelForgePreview;
        state_.modelForgePreview = modelSession_->preview(graphics::ModelBuilder(textureLibrary_), modelCompiledPreview_);
        if (fit && state_.modelForgePreview->bounds) {
            cameraBeforeModelPreview_ = ModelForgeCamera{state_.camera, state_.viewportCameraPivot,
                                                        state_.viewportCameraDistance};
            const auto& bounds = *state_.modelForgePreview->bounds;
            state_.viewportCameraPivot = (bounds.minimum + bounds.maximum) * 0.5f;
            state_.viewportCameraDistance = std::max(1.0f, (bounds.maximum - bounds.minimum).length() * 1.6f);
            const auto pitch = state_.camera.rotation.x;
            const auto yaw = state_.camera.rotation.y;
            const math::Vec3 forward{std::cos(pitch) * std::sin(yaw), -std::sin(pitch),
                                     std::cos(pitch) * std::cos(yaw)};
            state_.camera.position = state_.viewportCameraPivot - forward * state_.viewportCameraDistance;
        }
    };

    if (ImGui::Button("New model")) {
        perform([&] { open(NewModel{}); });
    }
    ImGui::SameLine();
    if (ImGui::Button("Open selected model")) {
        perform([&] {
            const auto selection = state_.selection;
            if (selection.type != CacheTreeNodeType::Model || selection.fileId < 0 ||
                selection.fileId > std::numeric_limits<std::uint16_t>::max()) {
                throw ForgeError(ErrorKind::Target, "Select a native model in the cache explorer");
            }
            open(CachedModel{static_cast<std::uint16_t>(selection.fileId)});
        });
    }
    ImGui::InputText("Model file", modelFilePath_.data(), modelFilePath_.size());
    if (ImGui::Button("Import GLB or OBJ")) {
        perform([&] { open(ImportedModel{modelFilePath_.data()}); show(); });
    }
    ImGui::InputText("Forge recipe", modelRecipePath_.data(), modelRecipePath_.size());
    if (ImGui::Button("Apply model recipe")) {
        perform([&] {
            const auto sequence = CommandReader{}.load(modelRecipePath_.data());
            const auto* target = std::get_if<ModelTarget>(&sequence.target);
            if (!target) {
                throw ForgeError(ErrorKind::Target, "Select a model recipe");
            }
            auto session = std::make_unique<ModelSession>(modelStore_, textureStore_, *target);
            CommandExecutor{}.execute(*session, sequence);
            modelSession_ = std::move(session);
            show();
            modelForgeStatus_ = "Recipe applied";
        });
    }
    if (modelSession_) {
        if (ImGui::Button("Add cube")) {
            perform([&] {
                modelSession_->execute({CreatePrimitive{}, {}});
                show();
                modelForgeStatus_ = "Cube added";
            });
        }
        ImGui::SameLine();
        if (ImGui::Button("Undo")) {
            perform([&] { if (modelSession_->undo()) show(); });
        }
        ImGui::SameLine();
        if (ImGui::Button("Redo")) {
            perform([&] { if (modelSession_->redo()) show(); });
        }
        ImGui::Checkbox("Preview compiled model", &modelCompiledPreview_);
        if (ImGui::Button("Show preview")) {
            perform(show);
        }
        ImGui::SameLine();
        if (ImGui::Button("Hide preview")) {
            clearModelForgePreview();
        }
        if (ImGui::Button("Validate for cache")) {
            perform([&] {
                const auto validation = modelSession_->validate();
                modelForgeStatus_ = validation.valid() ? "Model can be encoded" : validation.errors.front().message;
            });
        }
        ImGui::SameLine();
        if (ImGui::Button("Commit to staging cache")) {
            perform([&] {
                const auto id = modelSession_->commit();
                modelLibrary_.invalidate(id);
                modelForgeStatus_ = "Published model " + std::to_string(id);
            });
        }
        if (ImGui::Button("Export OBJ")) {
            perform([&] { graphics::ModelWriter{}.write(modelFilePath_.data(), modelSession_->document()); });
        }
    }
    ImGui::TextWrapped("%s", modelForgeStatus_.c_str());
    ImGui::End();
}

}
