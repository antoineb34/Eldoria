#pragma once

#include <memory>
#include "command/CommandSequence.h"
#include "image/ImageAnalysis.h"
#include "image/ImagePreview.h"
#include "image/title/TitleStore.h"
#include "image/ImageCompiler.h"
#include "image/ImageBuilder.h"
#include "render/texture/Texture.h"
#include "image/ImageCommitResult.h"
#include "session/History.h"
#include "session/Validation.h"

namespace eld::forge {

struct ImageStores {
    assets::image::TextureStore* textures = nullptr;
    assets::image::SpriteStore* media = nullptr;
    assets::image::SpriteStore* title = nullptr;
};

class ImageSession {
public:
    ImageSession(const cache::Cache& cache, ImageTarget target, ImageStores stores = {});

    const ImageTarget& target() const { return target_; }
    const graphics::RgbaImage& draft() const { return draft_.image; }
    void execute(const ImageCommand& command);
    void execute(const CommandSequence& sequence);
    ImageAnalysis inspect() const;
    graphics::Rgba sample(Point point) const;
    ImageSelection analyzeSelection(const SelectionShape& shape) const;
    ImageDifference compare() const;
    ImagePreview preview(const PreviewOptions& options, graphics::ImageCompileOptions compile = {}) const;
    std::size_t previewFrameCount() const;
    graphics::RgbaImage previewFrame(std::size_t frame) const;
    std::shared_ptr<const render::Texture> previewTexture() const;
    void exportPng(const std::filesystem::path& path, graphics::ImageBounds bounds = graphics::ImageBounds::Frame) const;
    void duplicate(ImageDestination destination);
    graphics::ImageCompilation compile(graphics::ImageCompileOptions options = {}) const;
    Validation validate(graphics::ImageCompileOptions options = {}) const;
    bool undo();
    bool redo();
    void rollback();
    ImageCommitResult commit(graphics::ImageCompileOptions options = {});

private:
    friend class PublicationPlan;
    void requireDestination() const;
    ImageTarget writeDraft(const assets::image::IndexedImage& native);
    struct Draft {
        graphics::RgbaImage image;
        ImageSelections selections;
        std::vector<graphics::RgbaImage> appendedFrames;
        ImageDestination destination;
    };

    graphics::RgbaImage canvasDraft() const;
    void apply(Draft& draft, const ImageCommand& command) const;
    assets::image::TextureStore& textures();
    assets::image::SpriteStore& sprites(assets::image::SpriteArchive category);
    bool isSprite(const Draft& draft) const;

    cache::Cache cache_;
    ImageStores stores_;
    std::unique_ptr<assets::image::TextureStore> ownedTextures_;
    std::unique_ptr<assets::image::SpriteStore> ownedMedia_, ownedTitle_;
    ImageTarget target_;
    std::optional<assets::image::IndexedImage> source_;
    std::uint16_t frame_ = 0;
    Draft draft_;
    Draft original_;
    History<Draft> history_;
};

}
