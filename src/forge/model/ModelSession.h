#pragma once

#include "assets/model/ModelStore.h"
#include "graphics/animation/AnimationCompiler.h"
#include "graphics/animation/AnimationPlayer.h"
#include "graphics/animation/ModelAnimator.h"
#include "graphics/model/ModelCompiler.h"
#include "graphics/model/ModelWriter.h"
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

    Validation validate(const graphics::ModelCompileOptions& options = {}) const;
    std::shared_ptr<const render::RenderModel> preview(ModelPreviewKind kind,
        const graphics::ModelCompileOptions& options = {});
    ModelAnimationPreview previewAnimation(const NamedGeometry& clip);
    graphics::CompiledAnimation compileAnimation(const NamedGeometry& clip, assets::model::ModelId binding,
        const graphics::ModelCompileOptions& options = {}) const;
    void exportModel(const std::filesystem::path& file, graphics::ModelFormat format,
        const graphics::ModelWriteOptions& options = {}) const;
    ModelCommitResult commit(const graphics::ModelCompileOptions& options = {});

private:
    assets::model::Model compile(const graphics::ModelCompileOptions& options) const;
    graphics::ModelCompileOptions compileOptions(const graphics::ModelCompileOptions& options) const;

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
