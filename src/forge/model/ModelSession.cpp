#include "model/ModelSession.h"

#include <algorithm>

#include "command/CommandSequence.h"
#include "graphics/image/ImageBuilder.h"
#include "graphics/model/ModelBuilder.h"
#include "graphics/model/ModelDocumentBuilder.h"
#include "model/ModelOperations.h"

namespace eld::forge {
namespace {

std::optional<assets::model::ModelId> destination(const ModelTarget& target) {
    if (const auto* stored = std::get_if<StoredModel>(&target)) {
        return stored->id;
    }
    if (const auto* imported = std::get_if<ImportedModel>(&target)) {
        return imported->replace;
    }
    return std::nullopt;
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

ModelSession::ModelSession(const cache::Cache& cache, ModelTarget target)
    : target_(std::move(target)), models_(cache), images_(cache), textures_(images_) {
    try {
        if (const auto id = destination(target_)) {
            expected_ = models_.read(*id);
        }
        if (const auto* imported = std::get_if<ImportedModel>(&target_)) {
            draft_.document = graphics::ModelReader{}.read(imported->file);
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

assets::model::Model ModelSession::compile(const graphics::ModelCompileOptions& requested) const {
    auto options = requested;
    try {
        for (const auto& source : draft_.document.textures) {
            if (options.textures.contains(source.id)) {
                continue;
            }
            if (const auto* id = std::get_if<assets::image::TextureId>(&source.source)) {
                if (const auto resolved = images_.find(*id)) {
                    const auto pixels = graphics::ImageBuilder{}.build(*resolved, graphics::ImageBounds::Canvas);
                    const bool opaque = std::ranges::all_of(pixels.pixels, [](const auto& pixel) {
                        return pixel.alpha == 255;
                    });
                    options.textures.emplace(source.id, graphics::NativeTextureBinding{*id, opaque});
                }
            }
        }
        return graphics::ModelCompiler{}.compile(draft_.document, options);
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
    const graphics::ModelBuilder builder(textures_);
    if (kind == ModelPreviewKind::Compiled) {
        return builder.build(compile(options));
    }
    return builder.build(draft_.document);
}

void ModelSession::exportModel(const std::filesystem::path& file, graphics::ModelFormat format,
                               const graphics::ModelWriteOptions& options) const {
    graphics::ModelWriter{}.write(draft_.document, file, format, options);
}

ModelCommitResult ModelSession::commit(const graphics::ModelCompileOptions& options) {
    const auto authored = compile(options);
    auto baseline = draft_;
    const auto existing = destination(target_);
    assets::model::ModelId id;
    try {
        if (existing) {
            id = *existing;
            models_.update(id, authored, expected_.get());
        } else {
            id = models_.create(authored);
        }
        expected_ = models_.read(id);
    } catch (const cache::WriteConflict& error) {
        throw ForgeError(ErrorKind::Conflict, error.what());
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Publication, error.what());
    }
    target_ = StoredModel{id};
    baseline_ = std::move(baseline);
    history_.clear();
    return {id, !existing, true};
}

}
