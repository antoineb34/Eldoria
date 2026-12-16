#include "image/ImageSession.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <type_traits>
#include <utility>

#include "definition/floor/FloorStore.h"
#include "image/ImageBuilder.h"
#include "image/JpegReader.h"
#include "image/PngReader.h"
#include "image/PngWriter.h"
#include "texture/TextureBuilder.h"

namespace eld::forge {
namespace {

using namespace assets::image;
using namespace graphics;

RgbaImage importImage(const std::filesystem::path& file) {
    auto extension = file.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char ch) { return std::tolower(ch); });
    if (extension == ".png") return PngReader{}.read(file);
    if (extension == ".jpg" || extension == ".jpeg") return JpegReader{}.read(file);
    throw ForgeError(ErrorKind::Target, "Image import supports PNG and JPEG");
}

}

ImageSession::ImageSession(const cache::Cache& cache, ImageTarget target, ImageStores stores)
    : cache_(cache), stores_(stores), target_(std::move(target)) {
    try {
        std::visit([&](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, TextureTarget>) {
                auto& store = textures();
                store.refresh();
                source_ = *store.read(value.id);
            } else if constexpr (std::is_same_v<T, SpriteTarget>) {
                auto& store = sprites(value.archive);
                store.refresh();
                const auto group = store.find(value.member, value.frame);
                if (!group) throw ForgeError(ErrorKind::Target, "Sprite member or frame does not exist");
                source_ = group->indexed;
                frame_ = value.frame;
            } else if constexpr (std::is_same_v<T, TitleBackground>) {
                draft_.image = JpegReader{}.read(*TitleStore(cache_).jpegBytes());
            } else if constexpr (std::is_same_v<T, BlankImage>) {
                draft_.image = blankImage(value.width, value.height, value.fill);
                draft_.destination = value.destination;
            } else {
                draft_.image = importImage(value.file);
                draft_.destination = value.destination;
            }
        }, target_);
        if (source_) draft_.image = ImageBuilder{}.build(*source_, ImageBounds::Frame, frame_);
        original_ = draft_;
    } catch (const ForgeError&) {
        throw;
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Target, error.what());
    }
}

TextureStore& ImageSession::textures() {
    if (stores_.textures) return *stores_.textures;
    if (!ownedTextures_) ownedTextures_ = std::make_unique<TextureStore>(cache_);
    return *ownedTextures_;
}

SpriteStore& ImageSession::sprites(SpriteArchive category) {
    if (category != SpriteArchive::Title && category != SpriteArchive::Media) {
        throw ForgeError(ErrorKind::Target, "Invalid sprite archive");
    }
    auto* provided = category == SpriteArchive::Title ? stores_.title : stores_.media;
    if (provided) return *provided;
    auto& owned = category == SpriteArchive::Title ? ownedTitle_ : ownedMedia_;
    if (!owned) owned = std::make_unique<SpriteStore>(cache_, category);
    return *owned;
}

bool ImageSession::isSprite(const Draft& draft) const {
    return std::holds_alternative<NewSprite>(draft.destination) ||
        (std::holds_alternative<std::monostate>(draft.destination) && std::holds_alternative<SpriteTarget>(target_));
}

void ImageSession::apply(Draft& draft, const ImageCommand& command) const {
    if (const auto* selection = std::get_if<Selection>(&command.action)) {
        if (selection->name.empty() || selection->name == "all" || selection->name.size() > 128) {
            throw ForgeError(ErrorKind::Selection, "Selection name is empty, reserved, or too long");
        }
        draft.selections.insert_or_assign(selection->name, selectPixels(draft.image, selection->shape));
        return;
    }

    const auto& op = std::get<ImageOperation>(command.action);
    if (std::holds_alternative<DuplicateFrame>(op)) {
        constexpr auto MaxFrames = std::size_t{65536};
        if (!isSprite(draft) || draft.appendedFrames.size() + (source_ ? source_->frames.size() : 1) >= MaxFrames) {
            throw ForgeError(ErrorKind::Operation, "Target cannot append a sprite frame");
        }
        draft.appendedFrames.push_back(draft.image);
    } else if (const auto* reorder = std::get_if<ReorderFrames>(&op)) {
        const auto count = draft.appendedFrames.size() + 1;
        if (!isSprite(draft) || source_ || reorder->order.size() != count) {
            throw ForgeError(ErrorKind::Operation, "Frame reordering requires an unpublished sprite group and a full permutation");
        }
        std::vector<bool> used(count);
        std::vector<RgbaImage> frames;
        frames.reserve(count);
        for (auto frame : reorder->order) {
            if (frame >= count || used[frame]) throw ForgeError(ErrorKind::Operation, "Invalid frame permutation");
            used[frame] = true;
            frames.push_back(frame == 0 ? draft.image : draft.appendedFrames[frame - 1]);
        }
        draft.image = std::move(frames.front());
        draft.appendedFrames.assign(std::make_move_iterator(frames.begin() + 1), std::make_move_iterator(frames.end()));
        draft.selections.clear();
    } else {
        applyImageOperation(draft.image, draft.selections, op);
    }
}

void ImageSession::execute(const ImageCommand& command) {
    auto next = draft_;
    apply(next, command);
    history_.record(draft_);
    draft_ = std::move(next);
}

void ImageSession::execute(const CommandSequence& sequence) {
    const auto* target = std::get_if<ImageTarget>(&sequence.target);
    if (!target || *target != target_) {
        throw ForgeError(ErrorKind::Target, "Recipe targets a different image");
    }
    if (sequence.commands.empty()) return;
    auto next = draft_;
    for (const auto& command : sequence.commands) {
        const auto* image = std::get_if<ImageCommand>(&command);
        if (!image) throw ForgeError(ErrorKind::Recipe, "Image recipe contains a command for another asset family");
        apply(next, *image);
    }
    history_.record(draft_);
    draft_ = std::move(next);
}

ImageAnalysis ImageSession::inspect() const {
    auto analysis = analyzeImage(draft_.image, draft_.selections, source_ ? &*source_ : nullptr);
    if (const auto* texture = std::get_if<TextureTarget>(&target_)) {
        try {
            floor::FloorStore floors(cache_);
            std::vector<std::uint16_t> references;
            for (auto id : floors.listIds()) {
                if (floors.read(id)->textureId == texture->id) references.push_back(id);
            }
            analysis.floorReferences = std::move(references);
        } catch (const std::exception&) {
            // Some caches do not have a readable floor archive.
        }
    }
    return analysis;
}

graphics::Rgba ImageSession::sample(Point point) const {
    if (point.x >= draft_.image.width || point.y >= draft_.image.height)
        throw ForgeError(ErrorKind::Selection, "Sample coordinates are outside the image");
    return draft_.image.pixels[std::size_t{point.y} * draft_.image.width + point.x];
}

ImageSelection ImageSession::analyzeSelection(const SelectionShape& shape) const {
    return selectPixels(draft_.image, shape);
}

ImageDifference ImageSession::compare() const { return compareImages(original_.image, draft_.image); }

ImagePreview ImageSession::preview(const PreviewOptions& options, ImageCompileOptions compileOptions) const {
    std::vector<RgbaImage> frames;
    std::vector<std::uint32_t> palette;
    if (options.kind == PreviewKind::Sheet) {
        if (!isSprite(draft_)) throw ForgeError(ErrorKind::Target, "Sheets require a sprite group");
        for (std::size_t frame = 0; frame < previewFrameCount(); ++frame) frames.push_back(previewFrame(frame));
    }
    if (options.kind == PreviewKind::Palette) palette = compile(compileOptions).image.palette;
    return previewImage(original_.image, draft_.image, options, palette, frames);
}

std::size_t ImageSession::previewFrameCount() const {
    return (source_ ? source_->frames.size() : 1) + draft_.appendedFrames.size();
}

RgbaImage ImageSession::previewFrame(std::size_t frame) const {
    if (frame >= previewFrameCount()) throw ForgeError(ErrorKind::Target, "Preview frame is outside the draft");
    if (frame == frame_) return draft_.image;
    const auto originalCount = source_ ? source_->frames.size() : 1;
    if (frame < originalCount)
        return ImageBuilder{}.build(*source_, ImageBounds::Frame, static_cast<std::uint16_t>(frame));
    return draft_.appendedFrames.at(frame-originalCount);
}

RgbaImage ImageSession::canvasDraft() const {
    if (!source_) return draft_.image;
    const auto& frame = source_->frames[frame_];
    auto canvas = blankImage(std::max<std::uint32_t>(source_->canvasWidth, frame.offsetX + draft_.image.width),
                             std::max<std::uint32_t>(source_->canvasHeight, frame.offsetY + draft_.image.height));
    for (std::size_t y = 0; y < draft_.image.height; ++y) {
        std::copy_n(draft_.image.pixels.begin() + y * draft_.image.width, draft_.image.width,
                    canvas.pixels.begin() + (y + frame.offsetY) * canvas.width + frame.offsetX);
    }
    return canvas;
}

std::shared_ptr<const render::Texture> ImageSession::previewTexture() const {
    return TextureBuilder{}.build(canvasDraft());
}

void ImageSession::exportPng(const std::filesystem::path& path, ImageBounds bounds) const {
    if (bounds == ImageBounds::Canvas) PngWriter{}.write(path, canvasDraft());
    else PngWriter{}.write(path, draft_.image);
}

void ImageSession::duplicate(ImageDestination destination) {
    if (std::holds_alternative<std::monostate>(destination))
        throw ForgeError(ErrorKind::Target, "Duplicate requires a native destination");
    history_.record(draft_);
    draft_.destination = std::move(destination);
}

ImageCompilation ImageSession::compile(ImageCompileOptions options) const {
    options.original = source_ ? &*source_ : nullptr;
    options.frame = frame_;
    auto compiled = ImageCompiler{}.compile(draft_.image, options);
    const auto opaqueCount = [](const IndexedImageFrame& frame) {
        return std::ranges::count_if(frame.indices, [](auto value) { return value != 0; });
    };
    auto opaquePixels = opaqueCount(compiled.image.frames.at(frame_));
    double weightedError = compiled.meanColourError * opaquePixels;
    for (const auto& added : draft_.appendedFrames) {
        auto& indexed = compiled.image;
        if (indexed.frames.size() > std::numeric_limits<std::uint16_t>::max()) {
            throw ForgeError(ErrorKind::Compilation, "Native sprite frame addresses are exhausted");
        }
        options.frame = static_cast<std::uint16_t>(indexed.frames.size());
        indexed.frames.push_back(indexed.frames.at(frame_));
        options.original = &indexed;
        options.preservePalette = true;
        auto result = ImageCompiler{}.compile(added, options);
        const auto addedOpaque = opaqueCount(result.image.frames.back());
        weightedError += result.meanColourError * addedOpaque;
        opaquePixels += addedOpaque;
        compiled.image = std::move(result.image);
        compiled.quantized = compiled.quantized || result.quantized;
        compiled.maxColourError = std::max(compiled.maxColourError, result.maxColourError);
        compiled.transparencyChanges += result.transparencyChanges;
        compiled.layoutChanges.emplace_back("frame_appended");
        compiled.warnings.insert(compiled.warnings.end(), result.warnings.begin(), result.warnings.end());
    }
    if (opaquePixels) compiled.meanColourError = weightedError / opaquePixels;
    return compiled;
}

Validation ImageSession::validate(ImageCompileOptions options) const {
    try {
        if (std::holds_alternative<TitleBackground>(target_) && std::holds_alternative<std::monostate>(draft_.destination)) {
            return {{{ErrorKind::Target, "Title JPEG supports reading and PNG export. Select an indexed destination to publish edits."}}};
        }
        compile(options);
        return {};
    } catch (const ForgeError& error) {
        return {{{error.kind(), error.what()}}};
    } catch (const std::exception& error) {
        return {{{ErrorKind::Compilation, error.what()}}};
    }
}

bool ImageSession::undo() { return history_.undo(draft_); }
bool ImageSession::redo() { return history_.redo(draft_); }

void ImageSession::rollback() {
    draft_ = original_;
    history_.clear();
}

void ImageSession::requireDestination() const {
    if (std::holds_alternative<std::monostate>(draft_.destination) &&
        !std::holds_alternative<TextureTarget>(target_) && !std::holds_alternative<SpriteTarget>(target_)) {
        throw ForgeError(ErrorKind::Target, "Select a native destination before publishing");
    }
}

ImageTarget ImageSession::writeDraft(const IndexedImage& native) {
    auto nextTarget = target_;
    try {
        if (std::holds_alternative<NewTexture>(draft_.destination)) {
            nextTarget = TextureTarget{textures().create(native)};
        } else if (const auto* newSprite = std::get_if<NewSprite>(&draft_.destination)) {
            nextTarget = SpriteTarget{newSprite->archive, sprites(newSprite->archive).create(newSprite->name, {native}), frame_};
        } else if (const auto* texture = std::get_if<TextureTarget>(&target_)) {
            textures().update(texture->id, native, &*source_);
        } else if (const auto* sprite = std::get_if<SpriteTarget>(&target_)) {
            const SpriteGroup expected{*source_};
            sprites(sprite->archive).update(sprite->member, {native}, &expected);
        }
    } catch (const cache::WriteConflict& error) {
        throw ForgeError(ErrorKind::Conflict, error.what());
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Publication, error.what());
    }
    return nextTarget;
}

ImageCommitResult ImageSession::commit(ImageCompileOptions options) {
    if (cache_.isStagedCandidate()) {
        throw ForgeError(ErrorKind::Publication, "A staged image must be published by its outer plan");
    }
    requireDestination();
    ImageCompilation compiled;
    try {
        compiled = compile(options);
    } catch (const ForgeError&) {
        throw;
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Compilation, error.what());
    }

    auto& native = compiled.image;
    auto nextTarget = writeDraft(native);
    target_ = std::move(nextTarget);
    source_ = std::move(native);
    draft_.image = ImageBuilder{}.build(*source_, ImageBounds::Frame, frame_);
    draft_.selections.clear();
    draft_.appendedFrames.clear();
    draft_.destination = {};
    original_ = draft_;
    history_.clear();

    if (const auto* texture = std::get_if<TextureTarget>(&target_)) {
        return {target_, true, texture->id, {"texture preview", "materials", "render objects"}};
    }
    return {target_, true, {}, {"sprite previews", "interface textures"}};
}

}
