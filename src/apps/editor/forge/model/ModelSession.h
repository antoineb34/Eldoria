#pragma once

#include "assets/model/ModelStore.h"
#include "graphics/animation/AnimationCompiler.h"
#include "graphics/animation/AnimationPlayer.h"
#include "graphics/animation/ModelAnimator.h"
#include "graphics/model/ModelCompiler.h"
#include "graphics/model/format/ObjWriter.h"
#include "graphics/texture/TextureLibrary.h"
#include "model/ModelDraft.h"
#include "model/ModelTarget.h"
#include "render/scene/RenderObject.h"
#include "session/History.h"
#include "session/Validation.h"

namespace eld::render {
struct RenderModel;
}

namespace eld::forge {

struct CommandSequence;

enum class ModelPreviewKind { Editable, Compiled };

struct ModelAnimationPreview {
    graphics::ModelAnimator animator;
    graphics::AnimationPlayer player;

    render::RenderObject object() const;
};

struct ModelCommitResult {
    assets::model::ModelId id;
    bool created;
    bool storeRefreshed;
};

class ModelSession {
public:
    ModelSession(const cache::Cache& cache, ModelTarget target);

    const ModelDraft& draft() const noexcept;
    void execute(const ModelCommand& command);
    void execute(const CommandSequence& sequence);
    bool undo();
    bool redo();
    void rollback();

    graphics::ModelCompilation compileWithReport(
        const graphics::ModelCompileOptions& options = {}) const;

    Validation validate(const graphics::ModelCompileOptions& options = {}) const;
    std::shared_ptr<const render::RenderModel> preview(ModelPreviewKind kind,
        const graphics::ModelCompileOptions& options = {});
    std::shared_ptr<const render::RenderModel> previewWithTextures(ModelPreviewKind kind,
        graphics::TextureLibrary& textures, const graphics::ModelCompileOptions& options = {}) const;
    ModelAnimationPreview previewAnimation(const NamedGeometry& clip);
    ModelAnimationPreview previewAnimation(const NamedGeometry& clip, graphics::TextureLibrary& textures) const;
    graphics::CompiledAnimation compileAnimation(const NamedGeometry& clip, assets::model::ModelId binding,
        const graphics::ModelCompileOptions& options = {}) const;
    void exportObj(const std::filesystem::path& file,
        const graphics::ObjWriteOptions& options = {}) const;
    ModelCommitResult commit(const graphics::ModelCompileOptions& options = {});

private:
    friend class PublicationPlan;
    ModelCommitResult writeDraft(const assets::model::Model& authored);
    assets::model::Model compile(const graphics::ModelCompileOptions& options) const;
    graphics::ModelCompileOptions compileOptions(const graphics::ModelCompileOptions& options) const;

    const bool staged_;
    ModelTarget target_;
    assets::model::ModelStore models_;
    assets::image::TextureStore images_;
    graphics::TextureLibrary textures_;
    std::shared_ptr<const assets::model::Model> expected_;
    ModelDraft baseline_;
    ModelDraft draft_;
    History<ModelDraft> history_;
};

}
