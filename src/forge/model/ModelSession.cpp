#include "ModelSession.h"

#include "model/ModelCompiler.h"
#include "model/ModelDocumentBuilder.h"
#include "model/ModelReader.h"

namespace eld::forge {

ModelSession::ModelSession(ModelTarget target) : target_(std::move(target)) { load(); }

ModelSession::ModelSession(assets::model::ModelStore& models, const assets::image::TextureStore& textures,
                           ModelTarget target)
    : target_(std::move(target)), models_(&models), textures_(&textures) {
    load();
}

void ModelSession::load() {
    if (const auto* cached = std::get_if<CachedModel>(&target_)) {
        if (!models_) {
            throw ForgeError(ErrorKind::Target, "Opening a cache model requires a model Store");
        }
        source_ = models_->read(cached->id);
        draft_.document = graphics::ModelDocumentBuilder{}.build(*source_);
    } else if (const auto* imported = std::get_if<ImportedModel>(&target_)) {
        draft_.document = graphics::ModelReader{}.read(imported->file);
    }

    const auto& doc = draft_.document;
    for (const auto& [id, node] : doc.nodes) {
        draft_.results.emplace("node." + std::to_string(id), ModelCommandResult{.mesh = node.mesh, .node = id});
    }
    for (const auto& [id, mesh] : doc.meshes) {
        draft_.results.emplace("mesh." + std::to_string(id), ModelCommandResult{.mesh = id});
    }
    for (const auto& [id, material] : doc.materials) {
        draft_.results.emplace("material." + std::to_string(id), ModelCommandResult{.material = id});
    }
    original_ = draft_;
}

ModelCommandResult ModelSession::execute(const ModelCommand& command) {
    if (!command.saveAs.empty() && draft_.results.contains(command.saveAs)) {
        throw ForgeError(ErrorKind::Selection, "Named model result already exists: " + command.saveAs);
    }
    try {
        auto candidate = draft_;
        auto result = applyModelAction(candidate.document, command.action, candidate.results);
        std::size_t elements = 0;
        for (const auto& [id, mesh] : candidate.document.meshes) {
            elements += mesh.vertices.size() + mesh.edges.size() + mesh.projections.size();
            for (const auto& [faceId, face] : mesh.faces) {
                elements += 1 + face.corners.size();
            }
        }
        if (elements > 200000) {
            throw ForgeError(ErrorKind::Operation, "Model edit exceeds the session geometry limit");
        }
        candidate.document.validate();
        for (const auto id : result.createdNodes) {
            candidate.results.emplace("node." + std::to_string(id),
                ModelCommandResult{.mesh = candidate.document.nodes.at(id).mesh, .node = id});
        }
        for (const auto id : result.createdMeshes) {
            candidate.results.emplace("mesh." + std::to_string(id), ModelCommandResult{.mesh = id});
        }
        if (!command.saveAs.empty()) {
            candidate.results.emplace(command.saveAs, result);
        }
        history_.record(draft_, 12);
        draft_ = std::move(candidate);
        return result;
    } catch (const ForgeError&) {
        throw;
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Operation, error.what());
    }
}

bool ModelSession::undo() {
    const auto ids = draft_.document;
    const bool changed = history_.undo(draft_);
    draft_.document.preserveAllocatedIds(ids);
    return changed;
}

bool ModelSession::redo() {
    const auto ids = draft_.document;
    const bool changed = history_.redo(draft_);
    draft_.document.preserveAllocatedIds(ids);
    return changed;
}

void ModelSession::rollback() {
    auto original = original_;
    original.document.preserveAllocatedIds(draft_.document);
    draft_ = std::move(original);
    history_.clear();
}

assets::model::Model ModelSession::compile() const {
    return textures_ ? graphics::ModelCompiler(*textures_).compile(draft_.document)
                     : graphics::ModelCompiler{}.compile(draft_.document);
}

Validation ModelSession::validate() const {
    try {
        compile();
        return {};
    } catch (const std::exception& error) {
        return {{{ErrorKind::Compilation, error.what()}}};
    }
}

std::shared_ptr<const render::Model> ModelSession::preview(const graphics::ModelBuilder& builder, bool compiled) const {
    return compiled ? builder.build(compile()) : builder.build(draft_.document);
}

assets::model::ModelId ModelSession::commit() {
    if (!models_) {
        throw ForgeError(ErrorKind::Publication, "Committing a model requires a ModelStore");
    }
    auto candidate = compile();
    auto baseline = draft_;
    auto immutable = std::make_shared<const assets::model::Model>(candidate);
    assets::model::ModelId id;
    try {
        if (const auto* current = std::get_if<CachedModel>(&target_)) {
            id = current->id;
            models_->update(id, candidate, source_.get());
        } else {
            id = models_->create(candidate);
        }
    } catch (const cache::WriteConflict& error) {
        throw ForgeError(ErrorKind::Conflict, error.what());
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Publication, error.what());
    }
    target_ = CachedModel{id};
    source_ = std::move(immutable);
    original_ = std::move(baseline);
    history_.clear();
    return id;
}

}
