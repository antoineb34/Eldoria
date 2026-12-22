#include "live/AssetActions.h"
#include "assets/region/RegionEncoder.h"
#include "assets/region/RegionStore.h"
#include "inspection/WorldInspection.h"

#include <cmath>
#include <type_traits>

#include "animation/FrameSession.h"
#include "animation/FrameStore.h"
#include "appearance/ComponentFit.h"
#include "assets/model/ModelStore.h"
#include "command/CommandWriter.h"
#include "command/RecipeJson.h"
#include "command/StagedInput.h"
#include "definition/DefinitionFields.h"
#include "definition/DefinitionSession.h"
#include "graphics/image/PngWriter.h"
#include "image/ImageSession.h"
#include "live/HeldWeapon.h"
#include "live/LiveWorkspace.h"
#include "model/ModelSession.h"

namespace eld::forge::live {
namespace {
using Json = nlohmann::json;
using recipe::bad;
using recipe::number;
using assets::image::SpriteArchive;

SpriteArchive archive(const std::string& name) {
    if (name == "media") return SpriteArchive::Media;
    if (name == "title") return SpriteArchive::Title;
    bad("Expected the media or title sprite archive");
}

Json destination(const Json& args) {
    if (args.at("family") == "texture") return {{"type","texture"}};
    auto name = args.at("name").get<std::string>();
    const auto category = args.value("destination_archive",args.value("archive","media"));
    archive(category);
    if (!name.empty() && name.find('.') == std::string::npos) name += ".dat";
    if (name.size() <= 4 || !name.ends_with(".dat")) bad("Sprite group names must end in .dat");
    if (name.size() > 255 || name.find_first_of("/\\") != std::string::npos ||
        name.find('\0') != std::string::npos) bad("Choose a sprite name without a directory");
    return {{"type","sprite"},{"archive",category},{"name",name}};
}

Json initial(Json target, Json commands = Json::array()) {
    return {{"target",std::move(target)},{"commands",std::move(commands)}};
}

// Native inventory projection centers Y using half the height above the
// origin. A model built around an arbitrary pivot needs extra translation.
// Leave two pixels for the outline and shadow on a 32-pixel icon.
void frameItem(item::ItemDefinition& item, const graphics::ComponentBounds& bounds) {
    const auto& lo = bounds.min;
    const auto& hi = bounds.max;
    const double halfHeight = std::max(0.,-lo[1]) * .5;
    const auto offset = [](double n) {
        return static_cast<std::int16_t>(std::clamp(std::round(n), -32768., 32767.));
    };
    item.offsetX = offset(-(lo[0]+hi[0]) * .5);
    item.offsetY = offset(-(lo[1]+hi[1]) * .5 - halfHeight);
    const double radius = std::max({std::abs(lo[0]+item.offsetX), std::abs(hi[0]+item.offsetX),
        std::abs(lo[1]+halfHeight+item.offsetY), std::abs(hi[1]+halfHeight+item.offsetY)});
    const double depth = std::max(64., std::ceil(radius * 512. / 14.));
    item.zoom = static_cast<std::uint16_t>(std::clamp(depth - lo[2] - item.offsetY, 1., 65535.));
}

Json itemFromModel(const cache::Cache& cache, const Json& args) {
    recipe::keys(args,{"family","model","name","weapon","male_model","female_model","male_offset",
                       "female_offset","zoom","rotation_x","rotation_y","rotation_z","offset_x","offset_y",
                       "project_revision"});
    const auto modelId = number<std::uint16_t>(args.at("model"));
    const assets::model::ModelStore models(cache);
    const auto model = [&](std::uint16_t id) {
        const auto data = models.find(id);
        if (!data || data->vertices.empty() || data->faces.empty())
            throw ForgeError(ErrorKind::Target,"Select a committed model with geometry. Check model ID " +
                             std::to_string(id));
        return data;
    };
    const auto bounds = graphics::componentBounds(*model(modelId));
    if (!bounds) bad("Item model has invalid bounds");

    item::ItemDefinition value;
    value.name = args.value("name","Item " + std::to_string(modelId));
    if (value.name.empty() || value.name == "null") bad("Choose an item name");
    value.inventoryModelId = modelId;
    value.groundActions[2] = "Take";
    value.inventoryActions[4] = "Drop";
    const auto read = [&]<class T>(const char* name, T& field) {
        if (args.contains(name)) field = number<T>(args.at(name));
    };
    read("rotation_x",value.rotationX);
    read("rotation_y",value.rotationY);
    read("rotation_z",value.rotationZ);
    if (!value.rotationX && !value.rotationY && !value.rotationZ) frameItem(value,*bounds);
    read("zoom",value.zoom);
    read("offset_x",value.offsetX);
    read("offset_y",value.offsetY);
    if (!value.zoom) bad("Use a positive inventory zoom");

    if (args.value("weapon",false)) {
        value.wearPosition = item::ItemWearPosition::RightHand;
        value.inventoryActions[1] = "Wield";
        const auto worn = [&](const char* key) {
            auto id = modelId;
            read(key,id);
            if (id != modelId) model(id);
            return id;
        };
        value.maleModelIds[0] = worn("male_model");
        value.femaleModelIds[0] = worn("female_model");
        read("male_offset",value.maleModelOffset);
        read("female_offset",value.femaleModelOffset);
    } else if (args.contains("male_model") || args.contains("female_model") ||
               args.contains("male_offset") || args.contains("female_offset")) {
        bad("Set weapon=true for held models and offsets");
    }

    // Validate as a normal native definition before allocating a live tab.
    DefinitionSession session(cache, {DefinitionFamily::Item,{},{}});
    session.replace(value);
    if (const auto result = session.validate(); !result.valid())
        throw ForgeError(result.errors.front().kind,result.errors.front().message);
    return initial({{"type","new_definition"},{"family","item"}},
        Json::array({{{"type","definition.set"},{"fields",definitionFields(session.draft())}}}));
}

Json regionAction(const Workspace& workspace, const std::string& action, const Json& args) {
    const auto id = number<std::uint16_t>(args.at("id"));
    Json regions = Json::array({id});
    Json command{{"id",id}};
    if (action == "import") {
        if (!args.at("terrain").is_object() || !args.at("locations").is_object())
            bad("Region imports require two staged inputs");
        command.update({{"type","import_region"},{"terrain",args.at("terrain")},{"locations",args.at("locations")}});
    } else if (action == "copy") {
        const auto source = number<std::uint16_t>(args.at("source"));
        if (source == id) bad("Choose a different destination region");
        if (args.value("document",false)) {
            // A copied map must not acquire the source region's edit rights.
            // Snapshot its native streams into the new independent recipe.
            const auto from = workspace.worldRevision(source);
            auto region = from ? workspace.worldInspection(from->name).session().sourceRegion(source)
                               : *assets::region::RegionStore(workspace.projectCache()).read(source);
            // Implicit plane-zero heights depend on the region ID. Encode for
            // the destination so copies retain their actual source elevation.
            region.id = id;
            auto encoded = assets::region::RegionEncoder{}.encode(region);
            command.update({{"type","import_region"},
                            {"terrain",StagedInput{"terrain",std::move(encoded.terrain)}.describe()},
                            {"locations",StagedInput{"locations",std::move(encoded.locations)}.describe()}});
        } else {
            regions.push_back(source);
            command.update({{"type","copy_region"},{"source",source}});
        }
    } else command["type"] = "create_region";
    return initial({{"type","world"},{"regions",std::move(regions)}},Json::array({std::move(command)}));
}

Json copyFrames(const assets::animation::FrameSet& frames) {
    CommandSequence sequence{animation::FrameTarget{},{}};
    const auto append = [&](animation::FrameCommand operation) {
        if (sequence.commands.size() == 4096) bad("Frame set copy exceeds the recipe command limit");
        sequence.commands.emplace_back(std::move(operation));
    };
    std::uint16_t index = 0;
    for (const auto& slot : frames.skeleton.slots)
        append(animation::InsertSlot{index++,slot});
    for (const auto& frame : frames.frames) {
        append(animation::CreateFrame{frame.id,frame.delay});
        for (const auto& transform : frame.transforms)
            append(animation::SetTransform{frame.id,transform});
    }
    return Json::parse(CommandWriter{}.write(sequence));
}

// Freeze the displayed values. Later edits to the source, or delivery of
// another draft with the same source ID, cannot change this new document.
Json copyAsset(const Workspace& workspace, const Json& args) {
    const auto family = args.at("family").get<std::string>();
    std::optional<CommandTarget> target;
    std::optional<std::string> draft;
    if (args.contains("source_draft")) {
        if (args.contains("id") || args.contains("member")) bad("Choose one source for a copy");
        draft = args.at("source_draft").get<std::string>();
    } else {
        target = assetSourceTarget(args);
        draft = workspace.editorDocument(*target);
    }
    const auto view = workspace.projectView();
    if (family == "model") {
        if (draft) return workspace.modelCopyRecipe(*draft);
        const auto id = std::get<StoredModel>(std::get<ModelTarget>(*target)).id;
        const auto model = assets::model::ModelStore(*view.cache).read(id);
        return initial({{"type","new_model"},{"source_native",nativeModelHex(*model)}});
    }
    if (family == "texture" || family == "sprite" || family == "title" || family == "image") {
        const auto encode = [&](const ImageSession& image) {
            if (assetFamily(image.target()) != family) bad("The selected image belongs to another family");
            const StagedInput png{"png",graphics::PngWriter{}.encode(image.draft())};
            return initial({{"type","import"},{"input",png.describe()},{"destination",destination(args)}});
        };
        if (draft) return encode(workspace.imageInspection(*draft));
        return encode(ImageSession(*view.cache,std::get<ImageTarget>(*target)));
    }
    if (family == "frame_set") {
        if (draft) return copyFrames(workspace.frameInspection(*draft).draft());
        const auto id = std::get<animation::FrameTarget>(*target).fileId.value();
        return copyFrames(*assets::animation::FrameStore(*view.cache).read(id));
    }
    const auto encode = [&](const DefinitionSession& session) {
        const auto source = session.target();
        if (definitionFamilyName(source.family) != family) bad("The selected definition belongs to another family");
        if (source.family == DefinitionFamily::Npc && source.id && view.npcOverrides.contains(*source.id))
            throw ForgeError(ErrorKind::Conflict,"Commit the private model links before copying this NPC");
        const auto fields = definitionFields(session.draft());
        if (fields.empty()) bad("This definition has no editable fields");
        return initial({{"type","new_definition"},{"family",family}},
                       Json::array({{{"type","definition.set"},{"fields",fields}}}));
    };
    if (draft) return encode(workspace.definitionInspection(*draft));
    return encode(DefinitionSession(*view.cache,std::get<DefinitionTarget>(*target)));
}
}

std::string assetFamily(const CommandTarget& target) {
    if (std::holds_alternative<ModelTarget>(target)) return "model";
    if (std::holds_alternative<WorldTarget>(target)) return "region";
    if (std::holds_alternative<animation::FrameTarget>(target)) return "frame_set";
    if (const auto* definition = std::get_if<DefinitionTarget>(&target))
        return std::string(definitionFamilyName(definition->family));
    return std::visit([](const auto& value) -> std::string {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T,TextureTarget>) return "texture";
        else if constexpr (std::is_same_v<T,SpriteTarget>) return "sprite";
        else if constexpr (std::is_same_v<T,TitleBackground>) return "title";
        else if (std::holds_alternative<NewTexture>(value.destination)) return "texture";
        else if (std::holds_alternative<NewSprite>(value.destination)) return "sprite";
        else return "image";
    },std::get<ImageTarget>(target));
}

CommandTarget assetSourceTarget(const Json& args) {
    const auto family = args.at("family").get<std::string>();
    if (family == "title") return ImageTarget{TitleBackground{}};
    if (family == "sprite") {
        const auto frame = args.contains("frame") ? number<std::uint16_t>(args.at("frame")) : std::uint16_t{};
        return ImageTarget{SpriteTarget{archive(args.value("archive","media")),
            number<std::uint16_t>(args.at("member")),frame}};
    }
    const auto id = number<std::uint16_t>(args.at("id"));
    if (family == "model") return ModelTarget{StoredModel{id}};
    if (family == "texture") return ImageTarget{TextureTarget{id}};
    if (family == "frame_set") return animation::FrameTarget{id};
    return DefinitionTarget{definitionFamily(family),id,{}};
}

Json assetRecipe(const Workspace& workspace, const std::string& action, const Json& args) {
    if (action != "new" && action != "copy" && action != "import") bad("Unknown asset action");
    const auto family = args.at("family").get<std::string>();
    if (family == "region") {
        if (action == "import")
            recipe::keys(args,{"family","id","terrain","locations","project_revision","revision","document"});
        else if (action == "copy")
            recipe::keys(args,{"family","id","source","project_revision","revision","document"});
        else recipe::keys(args,{"family","id","project_revision","revision","document"});
        return regionAction(workspace,action,args);
    }
    if (action == "copy") {
        recipe::keys(args,{"family","id","source_draft","revision","project_revision","archive","member",
                           "frame","destination_archive","name"});
        return copyAsset(workspace,args);
    }
    if (action == "import") {
        recipe::keys(args,{"family","input","archive","name","project_revision"});
        const auto& input = args.at("input");
        if (!input.is_object()) bad("Expected an immutable input for import");
        if (family == "model") return initial({{"type","import_model"},{"input",input}});
        if (family == "texture" || family == "sprite")
            return initial({{"type","import"},{"input",input},{"destination",destination(args)}});
        bad("Unsupported asset import family");
    }
    if (family == "model") {
        if (args.contains("held_from")) return heldWeaponRecipe(workspace.projectCache(),args);
        recipe::keys(args,{"family","primitive","name","size","face_up","project_revision"});
        auto commands = Json::array();
        if (args.contains("primitive")) {
            Json command{{"type","primitive"},{"kind",args.at("primitive")},{"name",args.value("name","Shape")}};
            if (args.contains("size")) command["size"] = args.at("size");
            if (args.at("primitive") == "plane") command["face_up"] = args.value("face_up", true);
            commands.push_back(std::move(command));
        }
        return initial({{"type","new_model"}},std::move(commands));
    }
    if (family == "texture" || family == "sprite") {
        recipe::keys(args,{"family","width","height","fill","archive","name","project_revision"});
        return initial({{"type","new"},{"width",args.contains("width") ? args.at("width") : Json(64u)},
            {"height",args.contains("height") ? args.at("height") : Json(64u)},
            {"fill",args.value("fill",Json::array({0,0,0,0}))},{"destination",destination(args)}});
    }
    if (family == "item" && args.contains("model")) return itemFromModel(workspace.projectCache(),args);
    recipe::keys(args,{"family","project_revision"});
    if (family == "frame_set") return initial({{"type","frame_set"}});
    const auto kind = definitionFamily(family);
    if (kind == DefinitionFamily::Message || kind == DefinitionFamily::MessageAnimation)
        bad("This definition has no editable fields");
    return initial({{"type","new_definition"},{"family",family}});
}

}
