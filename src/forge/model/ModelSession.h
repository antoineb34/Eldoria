#pragma once

#include <memory>

#include "model/ModelEditing.h"
#include "model/ModelStore.h"
#include "model/ModelBuilder.h"
#include "session/History.h"
#include "session/Validation.h"

namespace eld::forge {

class ModelSession {
public:
    explicit ModelSession(ModelTarget target = NewModel{});
    ModelSession(assets::model::ModelStore& models, const assets::image::TextureStore& textures, ModelTarget target);

    const ModelTarget& target() const { return target_; }
    const graphics::ModelDocument& document() const { return draft_.document; }
    const ModelResults& results() const { return draft_.results; }

    ModelCommandResult execute(const ModelCommand& command);
    bool undo();
    bool redo();
    void rollback();

    assets::model::Model compile() const;
    Validation validate() const;
    std::shared_ptr<const render::Model> preview(const graphics::ModelBuilder& builder, bool compiled = false) const;
    assets::model::ModelId commit();

private:
    struct Draft {
        graphics::ModelDocument document;
        ModelResults results;
    };

    void load();

    ModelTarget target_;
    assets::model::ModelStore* models_ = nullptr;
    const assets::image::TextureStore* textures_ = nullptr;
    std::shared_ptr<const assets::model::Model> source_;
    Draft original_;
    Draft draft_;
    History<Draft> history_;
};

}
