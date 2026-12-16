#include "WorldCommands.h"

#include <charconv>
#include <fstream>
#include <iostream>
#include <limits>

#include <nlohmann/json.hpp>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "definition/floor/FloorStore.h"
#include "graphics/image/PngWriter.h"
#include "graphics/model/ModelLibrary.h"
#include "graphics/region/RegionBuilder.h"
#include "graphics/texture/TextureLibrary.h"
#include "math/Mat4.h"
#include "render/backend/software/SoftwareRenderer.h"
#include "world/WorldSession.h"
#include "world/procedural/ProceduralTerrain.h"

namespace {

using namespace eld;
using namespace eld::forge;
using assets::region::RegionId;
using nlohmann::json;

unsigned number(std::string_view word, unsigned maximum)
{
    unsigned result = 0;
    const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), result);
    if (error != std::errc{} || end != word.data() + word.size() || result > maximum) {
        throw ForgeError(ErrorKind::Recipe, "Invalid world inspection coordinate or ID");
    }
    return result;
}

void writeBytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes)
{
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    output.close();
    if (!output) throw ForgeError(ErrorKind::Operation, "Unable to export " + path.string());
}

json inspect(const WorldSession& session)
{
    json regions = json::array();
    for (const auto id : session.target().regions) {
        if (!session.terrainSnapshot(id)) {
            regions.push_back({{"id", id}, {"exists", false}});
            continue;
        }
        const auto region = session.sourceRegion(id);
        json spawns = json::array();
        for (std::size_t i = 0; i < region.locations.size(); ++i) {
            const auto& spawn = region.locations[i];
            const auto identity = session.placementAt(id, i)->id;
            spawns.push_back({{"id", static_cast<std::uint64_t>(identity)}, {"definition", spawn.definitionId},
                {"x", (id >> 8) * 64 + spawn.position.x}, {"y", (id & 255) * 64 + spawn.position.y},
                {"source_plane", spawn.level}, {"shape", spawn.shape}, {"rotation", spawn.rotation}});
        }
        regions.push_back({{"id", id}, {"exists", true}, {"source_tiles", region.tiles.size()}, {"placements", spawns}});
    }
    std::vector<RegionId> dirty;
    for (const auto& draft : session.drafts()) dirty.push_back(draft.region.id);
    const auto preview = session.preview();
    auto dependent = preview.loadedRegionIds();
    std::ranges::sort(dependent);
    json selections = json::object();
    for (const auto& [name, count] : session.selectionCounts()) {
        selections[name] = {{"samples", count.samples}, {"placements", count.placements}};
    }
    return {{"regions", std::move(regions)}, {"dirty", dirty}, {"preview_regions", dependent}, {"selections", selections},
            {"groups", session.groups().size()}};
}

graphics::RgbaImage frame(const cache::Cache& cache, const floor::FloorStore& floors,
                          const world::World& world, RegionId centre, std::size_t plane)
{
    const auto* central = world.region(centre);
    if (!central) throw ForgeError(ErrorKind::Target, "Preview region is missing");
    assets::image::TextureStore textureStore(cache);
    graphics::TextureLibrary textures(textureStore);
    assets::model::ModelStore modelStore(cache);
    graphics::ModelLibrary models(modelStore, textures);
    graphics::RegionBuilder builder(floors, modelStore, textures, models);
    render::RenderScene scene;
    const auto origin = central->origin();
    const world::TerrainOrigin focus{origin.x + 32, origin.y + 32};
    auto ids = world.loadedRegionIds();
    std::ranges::sort(ids);
    for (auto id : ids) {
        auto region = builder.build(*world.region(id), focus, {.plane = plane});
        if (region.terrain) scene.objects.push_back(std::move(region.terrain->object));
        for (auto& object : region.scenery.objects) scene.objects.push_back(std::move(object));
    }
    auto& camera = scene.camera;
    camera.viewportWidth = 640;
    camera.viewportHeight = 480;
    camera.verticalFov = .96f;
    camera.nearPlane = .5f;
    camera.farPlane = 512;
    camera.rotation = {.69f, .57f, 0};
    const auto rotation = math::Mat4::rotationX(camera.rotation.x) * math::Mat4::rotationY(camera.rotation.y);
    const auto forward = rotation.transformPoint({0, 0, 1});
    const math::Vec3 centrePoint{0, central->plane(plane).terrain().corner({32, 32}).height, 0};
    camera.position = centrePoint - forward * 85.f;
    const auto rendered = render::SoftwareRenderer{}.render(scene, {23, 26, 34, 255});
    const auto& color = rendered.color();
    graphics::RgbaImage result{color.width(), color.height(), {}};
    result.pixels.reserve(std::size_t(color.width()) * color.height());
    for (const auto& pixel : std::span(color.data(), std::size_t(color.width()) * color.height())) {
        result.pixels.push_back({pixel.red, pixel.green, pixel.blue, pixel.alpha});
    }
    return result;
}

}

int runWorldCommands(const std::filesystem::path& path, std::string_view action,
                     eld::forge::CommandSequence sequence, std::span<char*> arguments)
{
    std::vector<std::string_view> positional;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string_view argument(arguments[i]);
        if (argument == "--append") {
            if (++i == arguments.size()) throw ForgeError(ErrorKind::Recipe, "--append needs a recipe");
            sequence.append(CommandReader{}.load(arguments[i]));
        } else {
            positional.push_back(argument);
        }
    }
    const auto requireCount = [&](std::size_t count) {
        if (positional.size() != count) throw ForgeError(ErrorKind::Recipe, "Wrong number of world arguments");
    };
    if (action == "canonicalize") {
        requireCount(1);
        CommandWriter{}.save(positional[0], sequence);
        return 0;
    }
    const cache::Cache cache(path);
    assets::region::RegionStore store(cache);
    if (action == "list") {
        requireCount(0);
        std::cout << json{{"regions", store.listIds()}}.dump(2) << '\n';
        return 0;
    }
    const location::LocationStore definitions(cache);
    floor::FloorStore floors(cache);
    WorldSession session(cache, store, definitions);
    CommandExecutor{}.execute(session, sequence, &floors);

    json result;
    if (action == "inspect" || action == "execute") {
        requireCount(0);
        result = inspect(session);
    } else if (action == "sample") {
        requireCount(3);
        const int x = number(positional[0], 16383), y = number(positional[1], 16383);
        const int plane = number(positional[2], 3);
        const auto id = *world::World::regionId({x / 64, y / 64});
        const auto source = session.terrainSnapshot(id);
        if (!source) throw ForgeError(ErrorKind::Target, "World sample is in a missing region");
        const auto preview = session.preview();
        const auto* region = preview.region(id);
        if (!region) throw ForgeError(ErrorKind::Target, "World sample is outside the preview");
        const auto& material = source->tile(plane, {x % 64, y % 64});
        const auto& tile = region->tile({x, y, plane});
        const auto corners = region->cornerHeights({x, y, plane});
        result = {{"region", id}, {"source_plane", plane}, {"scene_plane", tile.scenePlane},
                  {"native_height", material.height}, {"raw_underlay", material.underlay},
                  {"raw_overlay", material.overlay}, {"shape", material.shape}, {"rotation", material.rotation},
                  {"flags", material.flags}, {"corner_heights", {corners.southwest, corners.southeast,
                      corners.northeast, corners.northwest}}, {"blocked", region->collision.blocked({x, y, tile.scenePlane})}};
    } else if (action == "validate") {
        requireCount(0);
        const auto validation = session.validate();
        result = {{"valid", validation.valid()}, {"errors", json::array()}};
        for (const auto& error : validation.errors) result["errors"].push_back(error.message);
        if (!validation.valid()) {
            std::cout << result.dump(2) << '\n';
            return 2;
        }
    } else if (action == "commit") {
        requireCount(0);
        const auto published = session.commit(store);
        result = {{"published", published}, {"associations", json::array()}};
        const auto index = store.index();
        for (const auto id : published) {
            const auto& entry = *index.find(id);
            result["associations"].push_back({{"id", id}, {"terrain_file", entry.terrainFileId},
                                              {"location_file", entry.locationFileId}});
        }
    } else if (action == "export") {
        requireCount(3);
        const auto id = static_cast<RegionId>(number(positional[0], 65535));
        const auto payloads = session.exportRegion(id);
        writeBytes(positional[1], payloads.terrain);
        writeBytes(positional[2], payloads.locations);
        result = {{"id", id}, {"terrain_bytes", payloads.terrain.size()}, {"location_bytes", payloads.locations.size()}};
    } else if (action == "heightmap") {
        requireCount(7);
        const WorldArea area{int(number(positional[0],16383)),int(number(positional[1],16383)),
            int(number(positional[2],16384)),int(number(positional[3],16384)),int(number(positional[4],3))};
        const auto zero = int(number(positional[5],1020));
        std::map<RegionId,std::shared_ptr<const assets::region::Region>> snapshots;
        const auto image = exportHeightmap(area,zero,[&](const auto point) {
            const auto id = *world::World::regionId({point.x/64,point.y/64});
            auto& region = snapshots[id];
            if (!region) region = session.terrainSnapshot(id);
            if (!region) throw ForgeError(ErrorKind::Target,"Heightmap intersects missing region "+std::to_string(id));
            return -region->tile(point.sourcePlane,{point.x%64,point.y%64}).height/8;
        });
        graphics::PngWriter{}.write(positional[6],image);
        result = {{"png",positional[6]},{"width",image.width},{"height",image.height},
            {"origin_southwest",{area.x,area.y}},{"source_plane",area.plane},
            {"row_zero","north"},{"zero_ticks",zero},{"ticks_per_tile",16}};
    } else if (action == "preview") {
        requireCount(3);
        const auto id = static_cast<RegionId>(number(positional[0], 65535));
        const auto plane = number(positional[1], 3);
        graphics::PngWriter{}.write(positional[2], frame(cache, floors, session.preview(), id, plane));
        result = {{"id", id}, {"source_plane", plane}, {"png", positional[2]}};
    } else {
        throw ForgeError(ErrorKind::Recipe, "Unknown world Forge action");
    }
    std::cout << result.dump(2) << '\n';
    return 0;
}
