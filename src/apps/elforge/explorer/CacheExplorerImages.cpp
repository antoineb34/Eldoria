#include "explorer/CacheExplorer.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <imgui.h>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "image/ImageSession.h"
#include "image/PngWriter.h"

namespace eld::elforge {

void CacheExplorer::renderImageForge() {
    using namespace eld::forge;
    using assets::image::SpriteArchive;
    if (!imageForgeOpen_) return;
    if (!ImGui::Begin("Image Forge", &imageForgeOpen_)) {
        ImGui::End();
        return;
    }
    const ImageStores stores{&assets_.textures, &assets_.sprites, &assets_.titleSprites};
    const auto perform = [&](auto action) {
        try {
            action();
        } catch (const std::exception& error) {
            imageForgeStatus_ = error.what();
        }
    };
    const auto& selected = state_.selection;
    const auto selectedTarget = [&]() -> ImageTarget {
        constexpr auto Max = std::numeric_limits<std::uint16_t>::max();
        if (selected.fileId < 0 || selected.fileId > Max || selected.frameId > Max)
            throw ForgeError(ErrorKind::Target, "Select an image in the cache explorer");
        const auto member = static_cast<std::uint16_t>(selected.fileId);
        switch (selected.type) {
            case CacheTreeNodeType::Texture: return TextureTarget{member};
            case CacheTreeNodeType::Sprite:
            case CacheTreeNodeType::SpriteFrame:
                return SpriteTarget{selected.archiveId == 1 ? SpriteArchive::Title : SpriteArchive::Media,
                                    member, static_cast<std::uint16_t>(std::max(0, selected.frameId))};
            case CacheTreeNodeType::Image:
                if (selected.name == "title.dat") return TitleBackground{};
                break;
            default: break;
        }
        throw ForgeError(ErrorKind::Target, "Select a texture, sprite, or title image in the explorer");
    };
    if (ImGui::Button("Open selected image")) perform([&] {
        imageSession_ = std::make_unique<ImageSession>(assets_.cache(), selectedTarget(), stores);
        imageForgeStatus_ = "Draft opened";
    });
    ImGui::SameLine();
    if (ImGui::Button("Reload selected image")) perform([&] {
        const auto target = selectedTarget();
        if (const auto* texture = std::get_if<TextureTarget>(&target)) {
            textureLibrary_.reload(texture->id);
            modelLibrary_.invalidateMaterials();
        } else if (const auto* sprite = std::get_if<SpriteTarget>(&target)) {
            (sprite->archive == SpriteArchive::Title ? assets_.titleSprites : assets_.sprites).refresh();
        } else {
            assets_.title.refresh();
        }
        handleSelectionChanged();
        if (std::holds_alternative<TitleBackground>(target) && !state_.activeImage) {
            throw ForgeError(ErrorKind::Target, "The refreshed title JPEG is unavailable");
        }
        imageForgeStatus_ = "Cache image reloaded";
    });

    ImGui::InputText("Recipe file", imageRecipePath_.data(), imageRecipePath_.size());
    if (ImGui::Button("Open and apply recipe")) perform([&] {
        const auto sequence = CommandReader{}.load(imageRecipePath_.data());
        const auto* target = std::get_if<ImageTarget>(&sequence.target);
        if (!target) throw ForgeError(ErrorKind::Target, "Open this recipe in Model Forge");
        auto session = std::make_unique<ImageSession>(assets_.cache(), *target, stores);
        CommandExecutor{}.execute(*session, sequence);
        imageSession_ = std::move(session);
        imageForgeStatus_ = "Recipe applied to draft";
    });

    if (imageSession_) {
        auto& session = *imageSession_;
        const auto execute = [&](ImageCommand command) {
            perform([&] {
                session.execute(command);
                imageForgeStatus_ = "Draft updated";
            });
        };
        const auto& image = session.draft();
        ImGui::Text("%u x %u pixels", image.width, image.height);
        ImGui::InputInt4("Rectangle X, Y, width, height", imageSelectionBounds_.data());
        if (ImGui::Button("Select rectangle")) {
            const auto& r = imageSelectionBounds_;
            execute({Selection{"rectangle", Rectangle{{static_cast<std::uint32_t>(r[0]), static_cast<std::uint32_t>(r[1])},
                              static_cast<std::uint32_t>(r[2]), static_cast<std::uint32_t>(r[3])}}});
        }
        ImGui::ColorEdit4("Fill colour", imageFillColour_.data());
        if (ImGui::Button("Fill rectangle")) {
            const auto c = [&](std::size_t i) {
                return static_cast<std::uint8_t>(std::lround(std::clamp(imageFillColour_[i], 0.f, 1.f) * 255));
            };
            execute({ImageOperation{Fill{"rectangle", {c(0), c(1), c(2), c(3)}}}});
        }
        ImGui::SliderFloat("Brightness", &imageBrightness_, -1, 1);
        if (ImGui::Button("Apply brightness")) execute({ImageOperation{Brightness{"all", imageBrightness_}}});
        ImGui::SameLine();
        if (ImGui::Button("Rotate 90 degrees")) execute({ImageOperation{Rotate{1}}});
        if (ImGui::Button("Undo")) session.undo();
        ImGui::SameLine();
        if (ImGui::Button("Redo")) session.redo();
        ImGui::SameLine();
        if (ImGui::Button("Rollback draft")) session.rollback();

        const char* previews[] = {"Original", "Modified", "Side by side", "Difference", "Enlarged", "Palette", "Tiled", "Sprite sheet"};
        ImGui::Combo("Preview mode", &imagePreviewKind_, previews, IM_ARRAYSIZE(previews));
        if (ImGui::Button("Show draft preview")) perform([&] {
            auto preview = session.preview({static_cast<PreviewKind>(imagePreviewKind_)});
            if (state_.activeTexture) {
                state_.activeTexture = imagePreviewKind_ == int(PreviewKind::Modified) ? session.previewTexture()
                    : textureLibrary_.create(preview.pixels);
            } else if (state_.activeSpritePreview) {
                state_.activeSpritePreview = std::move(preview.pixels);
            } else {
                state_.activeImage = std::move(preview.pixels);
            }
            imageForgeStatus_ = "Preview updated";
        });
        ImGui::InputText("PNG output", imageExportPath_.data(), imageExportPath_.size());
        if (ImGui::Button("Export preview PNG")) perform([&] {
            const auto preview = session.preview({static_cast<PreviewKind>(imagePreviewKind_)});
            graphics::PngWriter{}.write(imageExportPath_.data(), preview.pixels);
            imageForgeStatus_ = "PNG exported";
        });

        ImGui::Checkbox("Quantize colours for native publication", &imageQuantize_);
        graphics::ImageCompileOptions options;
        if (imageQuantize_) options.palette = graphics::PalettePolicy::Quantize;
        if (ImGui::Button("Validate")) perform([&] {
            const auto result = session.validate(options);
            imageForgeStatus_ = result.valid() ? "Draft is representable" : result.errors.front().message;
        });
        ImGui::SameLine();
        if (ImGui::Button("Commit to cache")) perform([&] {
            const auto result = session.commit(options);
            if (result.invalidateTexture) {
                textureLibrary_.invalidate(*result.invalidateTexture);
                modelLibrary_.invalidateMaterials();
            }
            state_.rootNode = treeBuilder_.build(assets_.cache(), assets_.textures.listIds());
            handleSelectionChanged();
            imageForgeStatus_ = "Image published and reloaded";
        });
    }
    if (!imageForgeStatus_.empty()) ImGui::TextWrapped("%s", imageForgeStatus_.c_str());
    ImGui::End();
}

}
