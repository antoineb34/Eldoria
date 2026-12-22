#pragma once

#include <array>
#include <memory>
#include <variant>

#include "animation/FrameSet.h"
#include "capture/SceneCapture.h"
#include "image/ImagePreview.h"

namespace eld::forge {
class ImageSession;
struct ModelAnimationPreview;
}

namespace eld::elforge {

struct ObservedModel {
    forge::CaptureScene editable;
    std::optional<forge::CaptureScene> compiled;
    std::shared_ptr<const forge::ModelAnimationPreview> animation;
    std::string clip;
    std::string warning;
};

struct ObservedImage {
    std::shared_ptr<const forge::ImageSession> session;
    std::string description;
    std::size_t frames = 0;
};

struct LiveDraft {
    std::string name;
    std::string family;
    std::uint64_t revision;
    std::uint64_t previewRevision;
    std::vector<std::uint16_t> regions;
    std::string target;
    std::optional<std::array<int,3>> workingTile;

    std::string owner;
    std::uint64_t generation = 0;
    bool shared = false;
    bool delivered = false;
    std::string definitionFamily;
    std::string workingController;

    bool hasAppearance() const {
        return definitionFamily == "npc" || definitionFamily == "location" || definitionFamily == "item";
    }

    bool operator==(const LiveDraft&) const = default;
};

using StudioDraft = std::variant<forge::CaptureScene, ObservedModel, ObservedImage,
    assets::animation::FrameSet, std::string, LiveDraft>;

struct RecipePreview {
    StudioDraft draft;
    std::string asset;
    std::string operation;
    std::string warning;
};

// Replays a trusted, explicitly selected Forge recipe against the selected
// cache. The returned draft owns its preview data. Nothing is committed.
RecipePreview prepareStudioRecipe(const std::filesystem::path& cache,
                                  const std::filesystem::path& recipePath,
                                  std::string_view bytes);

}
