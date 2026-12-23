#include "live/WorkingAssets.h"

#include "animation/FrameSession.h"
#include "animation/FrameStore.h"
#include "definition/DefinitionSession.h"
#include "image/ImageSession.h"
#include "model/ModelSession.h"
#include "session/Validation.h"

namespace eld::forge::live {

void writeWorkingAsset(const cache::Cache& destination, const CommandTarget& target, const ModelSession& session) {
    destination.requireStagedWrite();
    const auto* model = std::get_if<StoredModel>(&std::get<ModelTarget>(target));
    if (!model) throw ForgeError(ErrorKind::Target, "Working preview needs an existing native model");
    assets::model::ModelStore(destination).update(model->id, session.compileWithReport().model);
}

void writeWorkingAsset(const cache::Cache& destination, const CommandTarget& target, const ImageSession& session) {
    destination.requireStagedWrite();
    const auto& image = std::get<ImageTarget>(target);
    if (image != session.target()) throw ForgeError(ErrorKind::Target, "Image preview target changed");
    if (const auto* texture = std::get_if<TextureTarget>(&image)) {
        assets::image::TextureStore(destination).update(texture->id, session.compile().image);
    } else if (const auto* sprite = std::get_if<SpriteTarget>(&image)) {
        assets::image::SpriteStore store(destination, sprite->archive);
        // Each frame is a document. Compile against the latest group so edits to
        // siblings, their appended frames and their shared palette all survive.
        const auto current = store.read(sprite->member);
        store.update(sprite->member, {session.compileSpritePreview(current->indexed).image}, current.get());
    } else {
        throw ForgeError(ErrorKind::Target, "Working preview needs an existing indexed image");
    }
}

void writeWorkingAsset(const cache::Cache& destination, const CommandTarget& target,
                       const animation::FrameSession& session) {
    destination.requireStagedWrite();
    const auto file = std::get<animation::FrameTarget>(target).fileId;
    if (!file) throw ForgeError(ErrorKind::Target, "Working preview needs an existing native frame set");
    assets::animation::FrameStore(destination).update(*file, session.draft());
}

void writeWorkingAsset(const cache::Cache& destination, const CommandTarget& target, const DefinitionSession& session) {
    if (std::get<DefinitionTarget>(target) != session.target())
        throw ForgeError(ErrorKind::Target, "Definition preview target changed");
    session.writePreview(destination);
}

}
