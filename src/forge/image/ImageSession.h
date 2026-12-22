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
    const graphics::RgbaImage& draft() const { return draft_.image(); }
    const ImageSelections& selections() const { return draft_.selections; }
    void execute(const ImageCommand& command);
    void execute(const CommandSequence& sequence);
    ImageAnalysis inspect() const;
    graphics::Rgba sample(Point point) const;
    ImageSelection analyzeSelection(const SelectionShape& shape) const;
    ImageDifference compare() const;
    ImagePreview preview(const PreviewOptions& options, graphics::ImageCompileOptions compile = {}) const;
    std::uint16_t activeFrame() const;
    std::size_t fixedFrameCount() const;
    bool editableFrame(std::size_t frame) const;
    std::size_t previewFrameCount() const;
    graphics::RgbaImage previewFrame(std::size_t frame) const;
    std::shared_ptr<const render::Texture> previewTexture() const;
    void exportPng(const std::filesystem::path& path, graphics::ImageBounds bounds = graphics::ImageBounds::Frame) const;
    void duplicate(ImageDestination destination);
    graphics::ImageCompilation compile(graphics::ImageCompileOptions options = {}) const;
    graphics::ImageCompilation compileSpritePreview(const assets::image::IndexedImage& currentGroup) const;
    Validation validate(graphics::ImageCompileOptions options = {}) const;
    bool undo();
    bool redo();
    void rollback();
    ImageCommitResult commit(graphics::ImageCompileOptions options = {});

private:
    friend class PublicationPlan;
    graphics::ImageCompilation compileWithSource(graphics::ImageCompileOptions options) const;
    void requireDestination() const;
    ImageTarget writeDraft(const assets::image::IndexedImage& native);
    // Duplicates and undo snapshots share unchanged pixels. A frame keeps
    // its own comparison baseline when it moves to another slot.
    struct Frame {
        std::shared_ptr<graphics::RgbaImage> pixels;
        std::shared_ptr<const graphics::RgbaImage> baseline;
        graphics::RgbaImage& edit();
    };
    struct Draft {
        // Slot zero is the target of this document. Further slots are its
        // appended frames. Existing siblings stay in the native source.
        std::vector<Frame> frames;
        std::size_t slot = 0;
        ImageSelections selections;
        ImageDestination destination;

        void resetImage(graphics::RgbaImage image);
        const graphics::RgbaImage& image() const { return *frames[slot].pixels; }
        const graphics::RgbaImage& baseline() const { return *frames[slot].baseline; }
    };

    graphics::RgbaImage canvasDraft() const;
    void apply(Draft& draft, const ImageCommand& command) const;
    assets::image::TextureStore& textures();
    assets::image::SpriteStore& sprites(assets::image::SpriteArchive category);
    bool isSprite(const Draft& draft) const;
    std::size_t frameCount(const Draft& draft) const;
    std::size_t frameSlot(const Draft& draft, std::size_t frame) const;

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
