#include "InspectionCommands.h"

#include <iostream>
#include <nlohmann/json.hpp>

#include "QueryArguments.h"
#include "capture/DraftCheckpoint.h"
#include "capture/SceneCapture.h"
#include "command/CommandReader.h"
#include "diagnostics/Telemetry.h"
#include "command/CommandWriter.h"
#include "inspection/AssetInspection.h"
#include "inspection/WorldInspection.h"

namespace {
using namespace eld;
using namespace eld::forge;
using nlohmann::json;

std::uint16_t id(std::string_view text) { return queryNumber<std::uint16_t>(text); }

json queryWorld(const cache::Cache& cache, const CommandSequence& recipe, std::string_view revision,
                std::span<char*> args) {
    if (args.size() < 2) throw ForgeError(ErrorKind::Recipe,"Expected regions, tile, path, placements or measure");
    const WorldInspection world(cache,recipe);
    const std::string_view action(args[1]);
    if (forge::diagnostics::Operation::enabled() && args.size() >= 5 &&
        (action == "tile" || action == "path" || action == "placements" || action == "measure")) {
        json coordinates = json::array();
        for (std::size_t i = 2; i < std::min<std::size_t>(args.size(),9); ++i) {
            auto value = json::parse(args[i],nullptr,false);
            if (value.is_number()) coordinates.push_back(std::move(value));
        }
        forge::diagnostics::Operation::parameters({{"position",std::move(coordinates)}});
    }
    const auto coordinate = [&](std::size_t i) { return queryNumber<int>(args[i],0,16383); };
    const auto plane = [&](std::size_t i) { return queryNumber<int>(args[i],0,3); };
    json result;
    if (action == "regions" && (args.size() == 2 || args.size() == 3)) {
        result = world.regions(args.size() == 3 ? args[2] : "");
    } else if (action == "tile" && (args.size() == 5 || args.size() == 7)) {
        const auto local = args.size() == 7 ?
            world::TileLocalPosition{queryNumber<float>(args[5],0,1),queryNumber<float>(args[6],0,1)} :
            world::TileLocalPosition{.5f,.5f};
        result = world.tile({coordinate(2),coordinate(3),plane(4)},local);
    } else if (action == "path" && args.size() == 8) {
        result = world.path({coordinate(2),coordinate(3),plane(4)},{coordinate(5),coordinate(6),plane(7)});
    } else if (action == "measure" && args.size() == 8) {
        const auto ax = coordinate(2), ay = coordinate(3), bx = coordinate(5), by = coordinate(6);
        const auto start = world.tile({ax,ay,plane(4)},{.5f,.5f});
        const auto end = world.tile({bx,by,plane(7)},{.5f,.5f});
        const auto height = end.at("world_elevation").get<float>()-start.at("world_elevation").get<float>();
        const auto horizontal = std::hypot(double(bx-ax),double(by-ay));
        result = {{"horizontal_tiles",horizontal},{"height_difference",height},{"distance_world_units",std::hypot(horizontal,height)}};
    } else if (action == "placements" && (args.size() == 9 || args.size() == 11)) {
        const WorldArea area{coordinate(2),coordinate(3),queryNumber<int>(args[4],1,16384),
                             queryNumber<int>(args[5],1,16384),plane(6)};
        std::optional<PlacementId> placement;
        std::optional<PlacementGroupId> group;
        if (args.size() == 11) {
            const std::string_view filter(args[9]);
            const auto identity = queryNumber<std::uint64_t>(args[10]);
            if (filter == "--placement") placement = static_cast<PlacementId>(identity);
            else if (filter == "--group") group = static_cast<PlacementGroupId>(identity);
            else throw ForgeError(ErrorKind::Recipe,"Expected --placement or --group");
        }
        result = world.placements(area,queryNumber<std::size_t>(args[7],1,250),
                                  queryNumber<std::size_t>(args[8]),placement,group);
    } else {
        throw ForgeError(ErrorKind::Recipe,"Invalid world-query name or argument count");
    }
    result["revision"] = revision;
    result["coordinates"] = "absolute tile x east, y north; elevation up, in world tiles";
    return result;
}

}

std::optional<int> runInspectionCommands(const std::filesystem::path& path, std::string_view action,
                                         std::span<char*> args) {
    json output;
    const bool assetQuery = action == "list-assets" || action == "asset" || action == "uses";
    std::optional<std::string> revision;
    if (assetQuery) revision = cacheFingerprint(path);
    if (assetQuery && forge::diagnostics::Operation::enabled() && args.size() >= 2) {
        const auto numeric = [&](std::size_t index) {
            auto value = json::parse(args[index],nullptr,false);
            return value.is_number_unsigned() ? value : json(nullptr);
        };
        json parameters{{"family",args[0]},{"id",numeric(1)}};
        if (action == "list-assets" && args.size() >= 4) {
            parameters.update(json{{"first_id",numeric(1)},{"last_id",numeric(2)},{"limit",numeric(3)}});
        }
        if (action == "uses" && args.size() == 6) {
            parameters.update(json{{"search_family",args[2]},{"first_id",numeric(3)},{"last_id",numeric(4)},{"limit",numeric(5)}});
        }
        forge::diagnostics::Operation::parameters(parameters);
    }
    if (action == "families" && args.empty()) {
        output = {{"families",AssetInspection::families()}};
    } else if (action == "list-assets" && (args.size()==4 || args.size()==5)) {
        const cache::Cache cache(path);
        output = AssetInspection(cache).list({args[0],id(args[1]),id(args[2]),
                    queryNumber<std::size_t>(args[3],1,250),args.size()==5 ? args[4] : ""});
    } else if (action == "asset" && args.size()==2) {
        const cache::Cache cache(path);
        output = AssetInspection(cache).inspect(args[0],id(args[1]));
    } else if (action == "uses" && args.size()==6) {
        const cache::Cache cache(path);
        output = AssetInspection(cache).usages(args[0],id(args[1]),{args[2],id(args[3]),id(args[4]),
                       queryNumber<std::size_t>(args[5],1,250),{}});
    } else if (action == "world-query") {
        if (args.empty()) throw ForgeError(ErrorKind::Recipe,"world-query requires a recipe");
        revision = cacheFingerprint(path);
        const auto recipe = CommandReader{}.load(args[0]);
        const auto recipeRevision = recipeFingerprint(recipe);
        output = queryWorld(cache::Cache(path),recipe,*revision+":"+recipeRevision,args);
        if (recipeFingerprint(recipe) != recipeRevision) {
            throw ForgeError(ErrorKind::Conflict,"Recipe input changed during world inspection");
        }
    } else if (action == "checkpoint-query" || action == "checkpoint-asset") {
        if (args.empty() || (action == "checkpoint-asset" && args.size() != 3)) {
            throw ForgeError(ErrorKind::Recipe,"Expected checkpoint-query CHECKPOINT QUERY or checkpoint-asset CHECKPOINT FAMILY ID");
        }
        const auto draft = readDraftCheckpoint(loadDraftCheckpointFile(args[0]));
        inspectDraftCheckpoint(path,draft,[&](const cache::Cache& cache, const CommandSequence& recipe,
                                              std::string_view candidate) {
            if (action == "checkpoint-query") output = queryWorld(cache,recipe,candidate,args);
            else {
                output = AssetInspection(cache).inspect(args[1],id(args[2]));
                output["source_revision"] = candidate;
            }
        });
    } else if (action == "families" || action == "list-assets" || action == "asset" || action == "uses") {
        throw ForgeError(ErrorKind::Recipe,"Wrong argument count for asset inspection");
    } else return std::nullopt;
    if (revision) {
        if (cacheFingerprint(path) != *revision) throw ForgeError(ErrorKind::Conflict,"Source cache changed during asset inspection");
        output["source_revision"] = *revision;
    }
    std::cout << output.dump(2,' ',false,json::error_handler_t::replace) << '\n';
    return 0;
}
