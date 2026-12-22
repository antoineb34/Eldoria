#include "image/ImageSession.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "command/StagedInput.h"
#include "definition/floor/FloorStore.h"
#include "image/ImageBuilder.h"
#include "image/IndexedImageEncoder.h"
#include "image/JpegReader.h"
#include "image/PngReader.h"
#include "image/PngWriter.h"
#include "image/WebpReader.h"
#include "texture/TextureBuilder.h"

namespace eld::forge {
namespace {

using namespace assets::image;
using namespace graphics;

RgbaImage importImage(const ImportedImage& image) {
    if (const auto& staged = image.input) {
        if (!image.file.empty()) throw ForgeError(ErrorKind::Target, "A staged image cannot name a file");
        if (staged->format == "png") return PngReader{}.read(staged->bytes);
        if (staged->format == "jpeg") return JpegReader{}.read(staged->bytes);
        if (staged->format == "webp") return WebpReader{}.read(staged->bytes);
        throw ForgeError(ErrorKind::Target, "Unsupported staged image format");
    }
    const auto& file = image.file;
    auto extension = file.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char ch) { return std::tolower(ch); });
    if (extension == ".png") return PngReader{}.read(file);
    if (extension == ".jpg" || extension == ".jpeg") return JpegReader{}.read(file);
    if (extension == ".webp") return WebpReader{}.read(file);
    throw ForgeError(ErrorKind::Target, "Image import supports PNG, JPEG and WebP");
}

}

bool ImportedImage::operator==(const ImportedImage& other) const {
    return file == other.file && destination == other.destination &&
           (input == other.input || (input && other.input && *input == *other.input));
}

RgbaImage& ImageSession::Frame::edit() {
    if (pixels.use_count() != 1) pixels = std::make_shared<RgbaImage>(*pixels);
    return *pixels;
}

void ImageSession::Draft::resetImage(RgbaImage image) {
    auto pixels = std::make_shared<RgbaImage>(std::move(image));
    frames = {{pixels, pixels}};
    slot = 0;
    selections.clear();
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
                draft_.resetImage(JpegReader{}.read(*TitleStore(cache_).jpegBytes()));
            } else if constexpr (std::is_same_v<T, BlankImage>) {
                draft_.resetImage(blankImage(value.width, value.height, value.fill));
                draft_.destination = value.destination;
            } else {
                draft_.resetImage(importImage(value));
                draft_.destination = value.destination;
            }
        }, target_);
        if (source_) draft_.resetImage(ImageBuilder{}.build(*source_, ImageBounds::Frame, frame_));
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

std::size_t ImageSession::fixedFrameCount() const {
    return source_ ? source_->frames.size() : 0;
}

std::size_t ImageSession::frameCount(const Draft& draft) const {
    return std::max<std::size_t>(1, fixedFrameCount()) + draft.frames.size() - 1;
}

std::uint16_t ImageSession::activeFrame() const {
    if (draft_.slot == 0) return frame_;
    return static_cast<std::uint16_t>(frameCount(draft_) - draft_.frames.size() + draft_.slot);
}

bool ImageSession::editableFrame(std::size_t frame) const {
    return isSprite(draft_) && (frame == frame_ || (frame >= fixedFrameCount() && frame < frameCount(draft_)));
}

std::size_t ImageSession::frameSlot(const Draft& draft, std::size_t frame) const {
    if (frame == frame_) return 0;
    if (frame < fixedFrameCount() || frame >= frameCount(draft))
        throw ForgeError(ErrorKind::Operation, "Select an appended frame or open the published sibling in its own document");
    return frame - (frameCount(draft) - draft.frames.size());
}

void ImageSession::apply(Draft& draft, const ImageCommand& command) const {
    if (const auto* selection = std::get_if<Selection>(&command.action)) {
        if (selection->name.empty() || selection->name == "all" || selection->name.size() > 128) {
            throw ForgeError(ErrorKind::Selection, "Selection name is empty, reserved, or too long");
        }
        draft.selections.insert_or_assign(selection->name, selectPixels(draft.image(), selection->shape));
        return;
    }

    const auto& op = std::get<ImageOperation>(command.action);
    if (std::holds_alternative<DuplicateFrame>(op)) {
        if (!isSprite(draft) || frameCount(draft) > std::numeric_limits<std::uint16_t>::max()) {
            throw ForgeError(ErrorKind::Operation, "Target cannot append a sprite frame");
        }
        const auto pixels = draft.frames[draft.slot].pixels;
        draft.frames.push_back({pixels, pixels});
    } else if (const auto* select = std::get_if<SelectSpriteFrame>(&op)) {
        if (!isSprite(draft)) throw ForgeError(ErrorKind::Operation, "Frame selection requires a sprite group");
        // Appended native addresses can move if an independently edited
        // sibling appended frames between recording and replaying a recipe.
        if (select->frameCount && *select->frameCount != frameCount(draft))
            throw ForgeError(ErrorKind::Conflict, "Sprite frame count changed. Inspect the current group before selecting a frame");
        const auto slot = frameSlot(draft, select->frame);
        if (source_ && slot != 0 && !select->frameCount)
            throw ForgeError(ErrorKind::Operation, "Supply frame_count when selecting an appended native frame");
        if (draft.slot != slot) draft.selections.clear();
        draft.slot = slot;
        return;
    } else if (const auto* reorder = std::get_if<ReorderFrames>(&op)) {
        const auto count = frameCount(draft);
        if (!isSprite(draft) || reorder->order.size() != count) {
            throw ForgeError(ErrorKind::Operation, "Frame reordering requires a sprite group and a full permutation");
        }
        std::vector<bool> used(count);
        auto ordered = draft.frames;
        for (std::size_t to = 0; to < count; ++to) {
            const auto from = reorder->order[to];
            if (from >= count || used[from]) throw ForgeError(ErrorKind::Operation, "Invalid frame permutation");
            used[from] = true;
            if (to < fixedFrameCount()) {
                if (to != from) throw ForgeError(ErrorKind::Operation, "Published sprite frames have fixed addresses");
            } else {
                ordered[frameSlot(draft, to)] = draft.frames[frameSlot(draft, from)];
            }
        }
        draft.frames = std::move(ordered);
        draft.selections.clear();
        return;
    } else {
        const auto size = draft.image().pixels.size();
        applyImageOperation(draft.frames[draft.slot].edit(), draft.selections, op);
        if (draft.image().pixels.size() == size) return;
    }
    // A draft must never expand a compact duplicate recipe into an
    // unbounded sheet. The two-byte index pointer also occupies member data.
    if (draft.frames.size() > 1) {
        auto room = MaxIndexedImageMemberSize - 2;
        for (const auto& frame : draft.frames) {
            if (frame.pixels->pixels.size() > room)
                throw ForgeError(ErrorKind::Operation, "Sprite pixels exceed the native group size");
            room -= frame.pixels->pixels.size();
        }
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
    auto analysis = analyzeImage(draft(), draft_.selections, source_ ? &*source_ : nullptr);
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
    if (point.x >= draft().width || point.y >= draft().height)
        throw ForgeError(ErrorKind::Selection, "Sample coordinates are outside the image");
    return draft().pixels[std::size_t{point.y} * draft().width + point.x];
}

ImageSelection ImageSession::analyzeSelection(const SelectionShape& shape) const {
    return selectPixels(draft(), shape);
}

ImageDifference ImageSession::compare() const { return compareImages(draft_.baseline(), draft()); }

ImagePreview ImageSession::preview(const PreviewOptions& options, ImageCompileOptions compileOptions) const {
    std::vector<RgbaImage> frames;
    std::vector<std::uint32_t> palette;
    if (options.kind == PreviewKind::Sheet) {
        if (!isSprite(draft_)) throw ForgeError(ErrorKind::Target, "Sheets require a sprite group");
        for (std::size_t frame = 0; frame < previewFrameCount(); ++frame) frames.push_back(previewFrame(frame));
    }
    if (options.kind == PreviewKind::Palette) palette = compile(compileOptions).image.palette;
    return previewImage(draft_.baseline(), draft(), options, palette, frames);
}

std::size_t ImageSession::previewFrameCount() const {
    return frameCount(draft_);
}

RgbaImage ImageSession::previewFrame(std::size_t frame) const {
    if (frame >= previewFrameCount()) throw ForgeError(ErrorKind::Target, "Preview frame is outside the draft");
    if (frame != frame_ && frame < fixedFrameCount())
        return ImageBuilder{}.build(*source_, ImageBounds::Frame, static_cast<std::uint16_t>(frame));
    return *draft_.frames[frameSlot(draft_, frame)].pixels;
}

RgbaImage ImageSession::canvasDraft() const {
    if (!source_ && draft_.frames.size() == 1) return draft();
    const auto x = source_ ? source_->frames[frame_].offsetX : 0;
    const auto y = source_ ? source_->frames[frame_].offsetY : 0;
    std::uint32_t width = source_ ? source_->canvasWidth : 0;
    std::uint32_t height = source_ ? source_->canvasHeight : 0;
    for (const auto& frame : draft_.frames) {
        width = std::max(width, x + frame.pixels->width);
        height = std::max(height, y + frame.pixels->height);
    }
    auto canvas = blankImage(width, height);
    const auto& image = draft();
    for (std::size_t row = 0; row < image.height; ++row) {
        std::copy_n(image.pixels.begin() + row * image.width, image.width,
                    canvas.pixels.begin() + (row + y) * canvas.width + x);
    }
    return canvas;
}

std::shared_ptr<const render::Texture> ImageSession::previewTexture() const {
    return TextureBuilder{}.build(canvasDraft());
}

void ImageSession::exportPng(const std::filesystem::path& path, ImageBounds bounds) const {
    if (bounds == ImageBounds::Canvas) PngWriter{}.write(path, canvasDraft());
    else PngWriter{}.write(path, draft());
}

void ImageSession::duplicate(ImageDestination destination) {
    if (std::holds_alternative<std::monostate>(destination))
        throw ForgeError(ErrorKind::Target, "Duplicate requires a native destination");
    history_.record(draft_);
    draft_.destination = std::move(destination);
}

ImageCompilation ImageSession::compile(ImageCompileOptions options) const {
    options.original = source_ ? &*source_ : nullptr;
    return compileWithSource(options);
}

ImageCompilation ImageSession::compileSpritePreview(const IndexedImage& currentGroup) const {
    if (!std::holds_alternative<SpriteTarget>(target_) || !source_ ||
        currentGroup.frames.size() < source_->frames.size()) {
        throw ForgeError(ErrorKind::Target, "Working sprite group differs from the draft source");
    }
    ImageCompileOptions options;
    options.original = &currentGroup;
    return compileWithSource(options);
}

ImageCompilation ImageSession::compileWithSource(ImageCompileOptions options) const {
    options.frame = frame_;
    if (!options.original && !options.layout && draft_.frames.size() > 1) {
        // A new group has no fixed canvas. Its initial size must not
        // depend on which of its frames currently occupies slot zero.
        ImageFrameLayout layout{};
        for (const auto& frame : draft_.frames) {
            layout.canvasWidth = std::max<std::uint32_t>(layout.canvasWidth, frame.pixels->width);
            layout.canvasHeight = std::max<std::uint32_t>(layout.canvasHeight, frame.pixels->height);
        }
        options.layout = layout;
    }
    auto compiled = ImageCompiler{}.compile(*draft_.frames.front().pixels, options);
    if (draft_.frames.size() == 1) return compiled;
    options.layout.reset();
    const auto opaqueCount = [](const IndexedImageFrame& frame) {
        return std::ranges::count_if(frame.indices, [](auto value) { return value != 0; });
    };
    auto opaquePixels = opaqueCount(compiled.image.frames.at(frame_));
    double weightedError = compiled.meanColourError * opaquePixels;
    // Unedited duplicates share a snapshot. Native compilation protects
    // indices already used by sibling frames, so they can share its encoding
    // too, without rescanning the growing group for every duplicate.
    struct EncodedFrame {
        std::uint16_t index;
        double meanError;
        std::size_t transparencyChanges;
    };
    std::unordered_map<const RgbaImage*, EncodedFrame> snapshots;
    snapshots.emplace(draft_.frames.front().pixels.get(),
        EncodedFrame{frame_, compiled.meanColourError, compiled.transparencyChanges});
    for (std::size_t i = 1; i < draft_.frames.size(); ++i) {
        const auto& added = *draft_.frames[i].pixels;
        auto& indexed = compiled.image;
        if (indexed.frames.size() > std::numeric_limits<std::uint16_t>::max()) {
            throw ForgeError(ErrorKind::Compilation, "Native sprite frame addresses are exhausted");
        }
        options.frame = static_cast<std::uint16_t>(indexed.frames.size());
        compiled.layoutChanges.emplace_back("frame_appended");
        if (const auto it = snapshots.find(&added); it != snapshots.end()) {
            const auto& previous = it->second;
            indexed.frames.push_back(indexed.frames.at(previous.index));
            const auto opaque = opaqueCount(indexed.frames.back());
            weightedError += previous.meanError * opaque;
            opaquePixels += opaque;
            compiled.transparencyChanges += previous.transparencyChanges;
            continue;
        }
        // Preserve the base indices for duplicates, including duplicate
        // palette entries. A smaller frame needs a smaller placeholder so
        // a valid group cannot overflow the member limit during compilation.
        const auto& base = indexed.frames.at(frame_);
        if (base.indices.size() <= added.pixels.size()) indexed.frames.push_back(base);
        else indexed.frames.push_back({base.offsetX, base.offsetY, 1, 1, base.order, {0}});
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
        snapshots.emplace(&added, EncodedFrame{options.frame, result.meanColourError, result.transparencyChanges});
        for (const auto& warning : result.warnings) {
            if (std::ranges::find(compiled.warnings, warning) == compiled.warnings.end())
                compiled.warnings.push_back(warning);
        }
    }
    // Reused frames still count against the native member size, including
    // siblings supplied by another document in the working project.
    if (snapshots.size() < draft_.frames.size()) IndexedImageEncoder{}.encode(compiled.image);
    if (opaquePixels) compiled.meanColourError = weightedError / opaquePixels;

    // Report the union of colours over edited and appended frames. Shared
    // palette entries belonging only to fixed siblings are not reductions.
    std::unordered_set<std::uint32_t> before, after;
    for (std::size_t i = 0; i < draft_.frames.size(); ++i) {
        for (const auto& pixel : draft_.frames[i].pixels->pixels) {
            if (pixel.alpha >= options.alphaThreshold.value_or(1))
                before.insert((std::uint32_t{pixel.red} << 16) | (std::uint32_t{pixel.green} << 8) | pixel.blue);
        }
        const auto slot = i ? compiled.image.frames.size() - draft_.frames.size() + i : frame_;
        for (auto index : compiled.image.frames[slot].indices) {
            if (index) after.insert(compiled.image.palette[index]);
        }
    }
    compiled.originalColours = before.size();
    compiled.resultingColours = after.size();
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
    draft_.resetImage(ImageBuilder{}.build(*source_, ImageBounds::Frame, frame_));
    draft_.destination = {};
    original_ = draft_;
    history_.clear();

    if (const auto* texture = std::get_if<TextureTarget>(&target_)) {
        return {target_, true, texture->id, {"texture preview", "materials", "render objects"}};
    }
    return {target_, true, {}, {"sprite previews", "interface textures"}};
}

}
