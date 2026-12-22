#include "live/ProjectInspection.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string_view>

#include <nlohmann/json.hpp>

#include "graphics/appearance/ItemAppearanceBuilder.h"
#include "graphics/appearance/LocationAppearanceBuilder.h"
#include "graphics/appearance/NpcAppearanceBuilder.h"
#include "graphics/model/ModelBuilder.h"
#include "inspection/AssetInspection.h"
#include "session/Validation.h"

namespace eld::forge::live {
namespace {
using nlohmann::json;

void checkFields(const json& args, std::initializer_list<std::string_view> keys) {
    if (!args.is_object()) throw ForgeError(ErrorKind::Recipe, "Expected project query arguments");
    for (auto it = args.begin(); it != args.end(); ++it) {
        if (it.key() != "view" && it.key() != "project_revision" && std::ranges::find(keys, it.key()) == keys.end())
            throw ForgeError(ErrorKind::Recipe, "Unknown project query argument: " + it.key());
    }
}

std::uint32_t number(const json& args, std::string_view key, unsigned maximum = 65535) {
    const auto& value = args.at(key);
    if (!value.is_number_integer() || value < 0 || value.get<std::uint64_t>() > maximum)
        throw ForgeError(ErrorKind::Recipe, "Invalid project query argument: " + std::string(key));
    return value.get<std::uint32_t>();
}

}

std::shared_ptr<const render::RenderModel> projectAppearance(
    const cache::Cache& cache, const DefinitionDraft& definition, const graphics::NpcModelOverrides& overrides) {
    const assets::model::ModelStore models(cache);
    std::optional<assets::model::Model> mesh;
    if (const auto* npc = std::get_if<eld::npc::NpcDefinition>(&definition))
        mesh = graphics::NpcAppearanceBuilder{}.build(*npc,models,false,overrides);
    else if (const auto* object = std::get_if<location::LocationDefinition>(&definition))
        mesh = graphics::LocationAppearanceBuilder::buildPreview(*object, models);
    else if (const auto* item = std::get_if<eld::item::ItemDefinition>(&definition))
        mesh = graphics::ItemAppearanceBuilder{}.buildInventory(*item, models);
    else
        throw ForgeError(ErrorKind::Target, "Live definition capture supports NPCs, locations and inventory items");
    if (!mesh) throw ForgeError(ErrorKind::Target, "Definition has no available preview model");
    const assets::image::TextureStore images(cache);
    graphics::TextureLibrary textures(images);
    return graphics::ModelBuilder(textures).build(*mesh);
}

json inspectProjectAssets(const cache::Cache& cache, const json& request) {
    const AssetInspection inspector(cache);
    const auto& args = request.at("arguments");
    const auto& query = request.at("query");
    if (query == "assets") {
        checkFields(args, {"family", "ids", "fields"});
        const auto family = args.at("family").get<std::string>();
        const auto& ids = args.at("ids");
        const auto fields = args.value("fields",json::array());
        if (!ids.is_array() || ids.empty() || ids.size() > 64 || !fields.is_array() || fields.size() > 32 ||
            !std::ranges::all_of(fields,[](const json& field){ return field.is_string(); }))
            throw ForgeError(ErrorKind::Recipe,"Supply 1 to 64 IDs and at most 32 top-level fields");
        json items = json::array();
        for (const auto& id : ids) {
            if (!id.is_number_integer() || id < 0 || id > 65535)
                throw ForgeError(ErrorKind::Recipe,"Expected native asset ID from 0 to 65535");
            auto asset = inspector.inspect(family,id.get<std::uint16_t>());
            if (!fields.empty()) {
                json subset = json::object();
                for (const auto& item : fields) {
                    const auto field = item.get<std::string>();
                    if (asset.contains(field)) subset[field] = std::move(asset[field]);
                }
                asset = std::move(subset);
            }
            items.push_back({{"id",id},{"asset",std::move(asset)}});
        }
        return {{"family",family},{"items",std::move(items)}};
    }
    if (query == "asset") {
        checkFields(args, {"family", "id", "limit", "offset", "glyph", "track", "dump"});
        const auto family = args.at("family").get<std::string>();
        const auto id = static_cast<std::uint16_t>(number(args,"id"));
        if (!args.contains("offset") && !args.contains("limit") && !args.contains("glyph") &&
            !args.contains("track") && !args.contains("dump"))
            return inspector.inspect(family,id);
        AssetPage page;
        if (args.contains("offset")) page.offset = number(args,"offset",UINT32_MAX);
        if (args.contains("limit")) page.limit = number(args,"limit",250);
        if (args.contains("glyph")) page.glyph = number(args,"glyph",255);
        if (args.contains("track")) page.track = number(args,"track");
        if (args.contains("dump")) {
            if (family != "widget" || !args.at("dump").is_boolean())
                throw ForgeError(ErrorKind::Recipe,"Expected dump=true or dump=false for a widget");
            page.dump = args.at("dump").get<bool>();
        }
        return inspector.inspect(family,id,page);
    }

    const bool usages = query == "uses";
    if (usages) checkFields(args, {"family", "id", "search_family", "first", "last", "limit"});
    else if (query == "list") checkFields(args, {"family", "first", "last", "limit", "name"});
    else throw ForgeError(ErrorKind::Recipe, "Unknown project inspection query");

    AssetQuery scope;
    scope.family = args.at(usages ? "search_family" : "family").get<std::string>();
    if (args.contains("first")) scope.first = number(args, "first");
    if (args.contains("last")) scope.last = number(args, "last");
    else if (usages) scope.last = static_cast<std::uint16_t>(std::min(65535u, scope.first + 1023u));
    if (args.contains("limit")) scope.limit = number(args, "limit", 250);
    if (!usages) {
        scope.name = args.value("name", "");
        return inspector.list(scope);
    }

    auto result = inspector.usages(args.at("family").get<std::string>(), number(args, "id"), scope);
    // Even a complete page covers just one family and a bounded ID interval.
    result["coverage"] = "partial";
    result["scope"] = {{"family",scope.family}, {"first",scope.first}, {"last",scope.last}, {"limit",scope.limit}};
    return result;
}

}
