#include "model/ModelSession.h"

#include <algorithm>
#include <cctype>
#include <unordered_set>

#include "assets/model/ModelDecoder.h"
#include "assets/model/ModelEncoder.h"
#include "command/CommandSequence.h"
#include "command/StagedInput.h"
#include "graphics/image/ImageBuilder.h"
#include "graphics/model/ModelBuilder.h"
#include "graphics/model/ModelDocumentBuilder.h"
#include "graphics/model/format/GlbReader.h"
#include "graphics/model/format/ObjReader.h"
#include "model/ModelOperations.h"
#include "graphics/appearance/ComponentFit.h"

namespace eld::forge {
namespace {

// The 317 footer bounds all sections to less than 1 MiB in total.
// Check before allocating the decoded bytes of an embedded snapshot.
constexpr std::size_t MaxNativeModelBytes = 1024 * 1024;
constexpr std::string_view HexDigits = "0123456789abcdef";

std::optional<assets::model::ModelId> destination(const ModelTarget& target) {
    if (const auto* stored = std::get_if<StoredModel>(&target)) {
        return stored->id;
    }
    if (const auto* imported = std::get_if<ImportedModel>(&target)) {
        return imported->replace;
    }
    return std::nullopt;
}

graphics::ModelDocument importModel(const ImportedModel& model) {
    if (const auto& staged = model.input) {
        if (!model.file.empty()) throw ForgeError(ErrorKind::Target, "A staged model cannot name a file");
        if (staged->format == "glb") return graphics::GlbReader{}.read(staged->bytes);
        if (staged->format == "obj") return graphics::ObjReader{}.read(staged->bytes);
        throw ForgeError(ErrorKind::Target, "Unsupported staged model format");
    }
    const auto& file = model.file;
    auto extension = file.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    if (extension == ".glb") return graphics::GlbReader{}.read(file);
    if (extension == ".obj") return graphics::ObjReader{}.read(file);
    throw graphics::ModelReadError(graphics::ModelReadErrorKind::Unsupported,
                                   "Model path requires a .glb or .obj extension");
}

GeometryId animationId(const graphics::ModelDocument& document, const NamedGeometry& clip) {
    if (const auto* id = std::get_if<GeometryId>(&clip)) {
        return *id;
    }
    const auto& name = std::get<std::string>(clip);
    using graphics::model::AnimationClip;
    const auto source = std::ranges::find(document.animations, name, &AnimationClip::name);
    if (source == document.animations.end() ||
        std::ranges::find(source + 1, document.animations.end(), name, &AnimationClip::name) != document.animations.end()) {
        throw ForgeError(ErrorKind::Target, "Unknown or ambiguous animation clip: " + name);
    }
    return source->id;
}

void applyCommand(ModelDraft& draft, const ModelCommand& command) {
    try {
        std::visit([&](const auto& operation) { apply(draft, operation); }, command);
        draft.document.validate();
    } catch (const graphics::ModelCompileError& error) {
        throw ForgeError(ErrorKind::Operation, error.what());
    }
}

}

bool ImportedModel::operator==(const ImportedModel& other) const {
    return file == other.file && replace == other.replace &&
           (input == other.input || (input && other.input && *input == *other.input));
}

NewModel NewModel::copyOf(const assets::model::Model& model) {
    return {assets::model::ModelEncoder{}.encode(model)};
}

NewModel NewModel::fromNativeHex(std::string_view encoded) {
    if (encoded.size() < 36 || encoded.size() > 2 * MaxNativeModelBytes || encoded.size() % 2)
        throw ForgeError(ErrorKind::Recipe, "Invalid source_native payload length");
    std::vector<std::uint8_t> bytes(encoded.size() / 2);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const auto high = HexDigits.find(encoded[2 * i]);
        const auto low = HexDigits.find(encoded[2 * i + 1]);
        if (high == HexDigits.npos || low == HexDigits.npos)
            throw ForgeError(ErrorKind::Recipe, "Expected lowercase hex in source_native");
        bytes[i] = static_cast<std::uint8_t>((high << 4) | low);
    }
    try {
        // Reject malformed payloads even in a parse-only recipe validation.
        (void)assets::model::ModelDecoder{}.decode(bytes);
    } catch (const assets::model::ModelDecodeError& error) {
        throw ForgeError(ErrorKind::Recipe, "Invalid source_native model: " + std::string(error.what()));
    }
    return {std::move(bytes)};
}

std::string nativeModelHex(std::span<const std::uint8_t> payload) {
    if (payload.size() < 18 || payload.size() > MaxNativeModelBytes)
        throw ForgeError(ErrorKind::Recipe, "Invalid native model payload length");
    std::string result;
    result.reserve(2 * payload.size());
    for (const auto byte : payload) {
        result.push_back(HexDigits[byte >> 4]);
        result.push_back(HexDigits[byte & 15]);
    }
    return result;
}

std::string nativeModelHex(const assets::model::Model& model) {
    return nativeModelHex(assets::model::ModelEncoder{}.encode(model));
}

ModelSession::ModelSession(const cache::Cache& cache, ModelTarget target)
    : staged_(cache.isStagedCandidate()), target_(std::move(target)), models_(cache), images_(cache), textures_(images_) {
    try {
        if (const auto id = destination(target_)) {
            expected_ = models_.read(*id);
        }
        if (const auto* imported = std::get_if<ImportedModel>(&target_)) {
            draft_.document = importModel(*imported);
            if (imported->input && std::ranges::none_of(draft_.document.meshes,
                    [](const auto& mesh) { return !mesh.faces.empty(); }))
                throw ForgeError(ErrorKind::Target, "Staged model has no editable faces");
        } else if (const auto* fitted=std::get_if<FittedModel>(&target_)) {
            const auto model=graphics::fitNativeComponent(*models_.read(fitted->source),*models_.read(fitted->reference));
            draft_.document=graphics::ModelDocumentBuilder{}.build(model);
        } else if (const auto* copy = std::get_if<NewModel>(&target_); copy && copy->sourceNative) {
            const auto source = assets::model::ModelDecoder{}.decode(*copy->sourceNative);
            draft_.document = graphics::ModelDocumentBuilder{}.build(source);
        } else if (expected_) {
            draft_.document = graphics::ModelDocumentBuilder{}.build(*expected_);
        }
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Target, error.what());
    }
    baseline_ = draft_;
}

const ModelDraft& ModelSession::draft() const noexcept {
    return draft_;
}

void ModelSession::execute(const ModelCommand& command) {
    auto next = draft_;
    applyCommand(next, command);
    history_.record(draft_);
    draft_ = std::move(next);
}

void ModelSession::execute(const CommandSequence& sequence) {
    const auto* target = std::get_if<ModelTarget>(&sequence.target);
    if (!target || *target != target_) {
        throw ForgeError(ErrorKind::Target, "Recipe targets a different model");
    }
    if (sequence.commands.empty()) {
        return;
    }
    auto next = draft_;
    for (const auto& command : sequence.commands) {
        const auto* model = std::get_if<ModelCommand>(&command);
        if (!model) {
            throw ForgeError(ErrorKind::Recipe, "Model recipe contains a command for another asset family");
        }
        applyCommand(next, *model);
    }
    history_.record(draft_);
    draft_ = std::move(next);
}

bool ModelSession::undo() {
    return history_.undo(draft_);
}

bool ModelSession::redo() {
    return history_.redo(draft_);
}

void ModelSession::rollback() {
    draft_ = baseline_;
    history_.clear();
}

graphics::ModelCompileOptions ModelSession::compileOptions(const graphics::ModelCompileOptions& requested) const {
    auto options = requested;
    // Native document compilation can preserve unresolved IDs for lossless
    // round trips. A project draft must resolve each active texture before
    // export or delivery, including edits to previously native faces.
    std::unordered_set<GeometryId> usedMaterials, usedTextures;
    for (const auto& mesh : draft_.document.meshes) {
        for (const auto& face : mesh.faces) {
            if (face.material) usedMaterials.insert(*face.material);
        }
    }
    for (const auto& material : draft_.document.materials) {
        if (material.baseColorTexture && usedMaterials.contains(material.id)) {
            usedTextures.insert(*material.baseColorTexture);
        }
    }
    for (const auto& source : draft_.document.textures) {
        if (!usedTextures.contains(source.id) || options.textures.contains(source.id)) {
            continue;
        }
        if (const auto* id = std::get_if<assets::image::TextureId>(&source.source)) {
            const auto resolved = images_.read(*id);
            const auto pixels = graphics::ImageBuilder{}.build(*resolved, graphics::ImageBounds::Canvas);
            const bool opaque = std::ranges::all_of(pixels.pixels, [](const auto& pixel) {
                return pixel.alpha == 255;
            });
            options.textures.emplace(source.id, graphics::NativeTextureBinding{*id, opaque});
        }
    }
    return options;
}

assets::model::Model ModelSession::compile(const graphics::ModelCompileOptions& requested) const {
    try {
        return compileWithReport(requested).model;
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Compilation, error.what());
    }
}

graphics::ModelCompilation ModelSession::compileWithReport(
    const graphics::ModelCompileOptions& requested) const {
    try {
        return graphics::ModelCompiler{}.compileWithReport(
            draft_.document, compileOptions(requested));
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Compilation, error.what());
    }
}

Validation ModelSession::validate(const graphics::ModelCompileOptions& options) const {
    try {
        compile(options);
        return {};
    } catch (const ForgeError& error) {
        return {{{error.kind(), error.what()}}};
    }
}

std::shared_ptr<const render::RenderModel> ModelSession::preview(
    ModelPreviewKind kind, const graphics::ModelCompileOptions& options
) {
    return previewWithTextures(kind, textures_, options);
}

std::shared_ptr<const render::RenderModel> ModelSession::previewWithTextures(
    ModelPreviewKind kind, graphics::TextureLibrary& textures, const graphics::ModelCompileOptions& options
) const {
    const graphics::ModelBuilder builder(textures);
    if (kind == ModelPreviewKind::Compiled) {
        return builder.build(compile(options));
    }
    return builder.build(draft_.document);
}

render::RenderObject ModelAnimationPreview::object() const {
    const auto& animation = player.animation();
    return {.model = animator.model(),
            .pose = animation ? animator.pose(*animation, player.sampleMilliseconds()) : nullptr};
}

ModelAnimationPreview ModelSession::previewAnimation(const NamedGeometry& clip) {
    return previewAnimation(clip, textures_);
}

ModelAnimationPreview ModelSession::previewAnimation(const NamedGeometry& clip, graphics::TextureLibrary& textures) const {
    const auto id = animationId(draft_.document, clip);
    const auto source = std::make_shared<const graphics::ModelDocument>(draft_.document);
    auto animation = graphics::AnimationBuilder{}.build(source, id);
    ModelAnimationPreview preview{graphics::ModelAnimator(source, graphics::ModelBuilder(textures)), {}};
    preview.player.setAnimation(std::move(animation));
    return preview;
}

graphics::CompiledAnimation ModelSession::compileAnimation(
    const NamedGeometry& clip, assets::model::ModelId binding, const graphics::ModelCompileOptions& requested) const {
    const auto id = animationId(draft_.document, clip);
    const auto& clips = draft_.document.animations;
    const auto source = std::ranges::find(clips,id,&graphics::model::AnimationClip::id);
    if (source == clips.end()) throw ForgeError(ErrorKind::Target,"Choose an existing model clip");
    if (std::ranges::any_of(source->tracks, [](const auto& track) {
        return track.property != graphics::model::TrackProperty::Translation ||
               track.interpolation != graphics::model::Interpolation::Step;
    })) throw ForgeError(ErrorKind::Compilation,"Keep this clip on the model for smooth playback, rotation or scale. "
        "Native frame conversion requires stepped translation tracks on whole 20 ms cycles.");
    try {
        return graphics::AnimationCompiler{}.compile(draft_.document, id, *models_.read(binding), compileOptions(requested));
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Compilation, error.what());
    }
}

void ModelSession::exportObj(const std::filesystem::path& file,
                               const graphics::ObjWriteOptions& options) const {
    graphics::ObjWriter{}.write(draft_.document, file, options);
}

ModelCommitResult ModelSession::writeDraft(const assets::model::Model& authored) {
    const auto existing = destination(target_);
    assets::model::ModelId id;
    try {
        if (existing) {
            id = *existing;
            models_.update(id, authored, expected_.get());
        } else {
            id = models_.create(authored);
        }
    } catch (const cache::WriteConflict& error) {
        throw ForgeError(ErrorKind::Conflict, error.what());
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Publication, error.what());
    }
    return {id, !existing, true};
}

ModelCommitResult ModelSession::commit(const graphics::ModelCompileOptions& options) {
    if (staged_) {
        throw ForgeError(ErrorKind::Publication, "A staged model must be published by its outer plan");
    }
    const auto authored = compile(options);
    auto baseline = draft_;
    const auto result = writeDraft(authored);
    expected_ = models_.read(result.id);
    target_ = StoredModel{result.id};
    baseline_ = std::move(baseline);
    history_.clear();
    return result;
}

}
