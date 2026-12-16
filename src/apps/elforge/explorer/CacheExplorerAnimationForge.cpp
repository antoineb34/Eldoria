#include "explorer/CacheExplorer.h"

#include <limits>
#include <utility>

#include <imgui.h>

#include "animation/AnimationBuilder.h"
#include "animation/FrameCommand.h"
#include "animation/FrameSession.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "session/Validation.h"

namespace eld::elforge {

void CacheExplorer::renderAnimationForge() {
    using namespace eld::forge;
    using namespace eld::forge::animation;
    if (!animationForgeOpen_) {
        return;
    }
    if (!ImGui::Begin("Animation Forge", &animationForgeOpen_)) {
        ImGui::End();
        return;
    }

    const auto perform = [&](const auto& action) {
        try {
            action();
        } catch (const std::exception& error) {
            animationForgeStatus_ = error.what();
        }
    };
    if (ImGui::Button("New frame set")) {
        animationSession_ = std::make_unique<FrameSession>();
        animationForgeStatus_ = "Empty draft opened";
    }
    ImGui::SameLine();
    if (ImGui::Button("Open selected frame set")) perform([&] {
        if (!state_.activeAnimation) {
            throw ForgeError(ErrorKind::Target, "Select a frame set in the cache explorer");
        }
        animationSession_ = std::make_unique<FrameSession>(assets_.frames, FrameTarget{state_.activeAnimation->fileId});
        animationForgeStatus_ = "Frame set draft opened";
    });

    ImGui::InputText("Recipe file", animationRecipePath_.data(), animationRecipePath_.size());
    if (ImGui::Button("Open and apply recipe")) perform([&] {
        const auto sequence = CommandReader{}.load(animationRecipePath_.data());
        const auto* target = std::get_if<FrameTarget>(&sequence.target);
        if (!target) {
            throw ForgeError(ErrorKind::Target, "Choose a frame set recipe");
        }
        auto session = std::make_unique<FrameSession>(assets_.frames, *target);
        CommandExecutor{}.execute(*session, sequence);
        animationSession_ = std::move(session);
        animationForgeStatus_ = "Recipe applied to draft";
    });

    if (animationSession_) {
        const auto& draft = animationSession_->draft();
        ImGui::Text("%zu frames, %zu slots", draft.frames.size(), draft.skeleton.slots.size());
        if (ImGui::Button("Undo") && animationSession_->undo()) {
            animationForgeStatus_ = "Draft edit undone";
        }
        ImGui::SameLine();
        if (ImGui::Button("Redo") && animationSession_->redo()) {
            animationForgeStatus_ = "Draft edit restored";
        }
        if (ImGui::Button("Preview draft on selected model")) perform([&] {
            const auto fileId = state_.selection.fileId;
            if (state_.selection.type != CacheTreeNodeType::Model || fileId < 0 ||
                fileId > std::numeric_limits<assets::model::ModelId>::max()) {
                throw ForgeError(ErrorKind::Target, "Select a native model with compatible skin groups");
            }
            if (draft.frames.empty()) {
                throw ForgeError(ErrorKind::Operation, "Create a frame before previewing the draft");
            }
            auto animation = graphics::AnimationBuilder{}.build(draft);
            const auto source = assets_.models.read(static_cast<assets::model::ModelId>(fileId));
            resetAnimationView();
            animationSource_ = *source;
            state_.activeModel = *source;
            animationPlayer_.setAnimation(std::move(animation));
            animationPlayer_.setLooping(true);
            animationPlayer_.play();
            rebuildAnimationFrame();
            animationForgeStatus_ = "Draft preview started";
        });
        if (animationPlayer_.animation() && !animationSequenceId_) {
            if (ImGui::Button(animationPlayer_.isPlaying() ? "Pause" : "Play")) {
                animationPlayer_.setPlaying(!animationPlayer_.isPlaying());
            }
            ImGui::SameLine();
            if (ImGui::Button("Previous frame")) {
                animationPlayer_.pause();
                animationPlayer_.stepBackward();
                rebuildAnimationFrame();
            }
            ImGui::SameLine();
            if (ImGui::Button("Next frame")) {
                animationPlayer_.pause();
                animationPlayer_.stepForward();
                rebuildAnimationFrame();
            }
        }
        if (ImGui::Button("Commit to isolated cache copy")) perform([&] {
            const auto fileId = animationSession_->commit(assets_.cache());
            assets_.frames.refresh();
            animationLibrary_.invalidate();
            state_.rootNode = treeBuilder_.build(assets_.cache(), assets_.textures.listIds());
            handleSelectionChanged();
            animationForgeStatus_ = "Frame set " + std::to_string(fileId) + " published and reloaded";
        });
    }
    if (!animationForgeStatus_.empty()) {
        ImGui::TextWrapped("%s", animationForgeStatus_.c_str());
    }
    ImGui::End();
}

}
