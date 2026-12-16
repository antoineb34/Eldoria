#include "observation/StudioDraft.h"

#include <nlohmann/json.hpp>

#include "animation/FrameSession.h"
#include "animation/FrameStore.h"
#include "command/CommandReader.h"
#include "definition/DefinitionSession.h"
#include "image/ImageSession.h"
#include "inspection/WorldInspection.h"
#include "model/ModelSession.h"

namespace eld::elforge {

namespace {

std::string assetName(std::string_view family, std::optional<std::uint16_t> id) {
    return std::string(family) + (id ? " " + std::to_string(*id) : " (new)");
}

}

RecipePreview prepareStudioRecipe(const std::filesystem::path& path,
                                  const std::filesystem::path& recipePath,
                                  std::string_view bytes) {
    using namespace forge;
    auto recipe = CommandReader{}.read(bytes);
    CommandReader::resolveImports(recipe, recipePath.parent_path());
    const cache::Cache cache(path);
    const auto revision = contentFingerprint(bytes);
    std::string operation = std::to_string(recipe.commands.size()) + " recipe commands";
    if (!recipe.commands.empty()) {
        const auto input = nlohmann::json::parse(bytes);
        operation += " · " + input.at("commands").back().at("type").get<std::string>();
    }
    if (const auto* target = std::get_if<WorldTarget>(&recipe.target)) {
        if (target->regions.empty()) throw ForgeError(ErrorKind::Target,"World observation requires a target region");
        const WorldInspection inspection(cache, recipe);
        const auto region = target->regions.front();
        return {worldCaptureScene(cache, inspection, region, 0, revision),
                assetName("World · region", region), operation};
    }
    if (const auto* target = std::get_if<ModelTarget>(&recipe.target)) {
        ModelSession session(cache, *target);
        session.execute(recipe);
        std::optional<std::uint16_t> id;
        if (const auto* stored = std::get_if<StoredModel>(target)) id = stored->id;
        if (const auto* imported = std::get_if<ImportedModel>(target)) id = imported->replace;
        ObservedModel model{modelCaptureScene({.model = session.preview(ModelPreviewKind::Editable)}, revision, id)};
        try {
            model.compiled = modelCaptureScene({.model = session.preview(ModelPreviewKind::Compiled)}, revision, id);
        } catch (const ForgeError& error) {
            model.warning = error.what();
        }
        const auto& clips = session.draft().document.animations;
        if (!clips.empty()) {
            model.clip = clips.front().name;
            try {
                model.animation = std::make_shared<const ModelAnimationPreview>(
                    session.previewAnimation(NamedGeometry{clips.front().name}));
            } catch (const ForgeError& error) {
                if (!model.warning.empty()) model.warning += '\n';
                model.warning += error.what();
            }
        }
        return {std::move(model), assetName("Model", id), operation};
    }
    if (const auto* target = std::get_if<ImageTarget>(&recipe.target)) {
        auto session = std::make_shared<ImageSession>(cache, *target);
        session->execute(recipe);
        auto label = std::string("Image draft");
        if (const auto* texture = std::get_if<TextureTarget>(target)) label = assetName("Texture", texture->id);
        if (const auto* sprite = std::get_if<SpriteTarget>(target))
            label = assetName("Sprite", sprite->member) + " · frame " + std::to_string(sprite->frame);
        const auto& image = session->draft();
        auto dimensions = std::to_string(image.width) + " × " + std::to_string(image.height);
        const auto frames = session->previewFrameCount();
        return {ObservedImage{std::move(session), std::move(dimensions), frames}, std::move(label), operation};
    }
    if (const auto* target = std::get_if<animation::FrameTarget>(&recipe.target)) {
        assets::animation::FrameStore store(cache);
        animation::FrameSession session(store, *target);
        session.execute(recipe);
        return {session.draft(), assetName("Frame set", target->fileId), operation};
    }
    const auto& target = std::get<DefinitionTarget>(recipe.target);
    DefinitionSession session(cache, target);
    session.execute(recipe);
    const auto validation = session.preview();
    std::string warning;
    for (const auto* report : {&validation.native, &validation.references}) {
        for (const auto& issue : report->errors) {
            if (!warning.empty()) warning += '\n';
            warning += issue.message;
        }
    }
    return {session.inspect(), assetName(definitionFamilyName(target.family), target.id), operation, std::move(warning)};
}

}
