#include "inspection/SceneAudit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <limits>
#include <nlohmann/json.hpp>

#include "graphics/region/location/LocationBuilder.h"
#include "inspection/WorldInspection.h"
#include "session/Validation.h"
#include "world/collision/CollisionBuilder.h"

namespace eld::forge {
namespace {
using Json = nlohmann::json;
using Cell = std::array<int,3>;

int option(const Json& args, const char* key, int fallback, int min, int max) {
    if (!args.contains(key)) return fallback;
    const auto& v = args.at(key);
    if (!v.is_number_integer() || v < min || v > max)
        throw ForgeError(ErrorKind::Recipe, std::string("Invalid audit field ") + key);
    return v.get<int>();
}

Json describe(const world::Location& placement) {
    return {{"definition",placement.id},{"anchor",{placement.tile.x,placement.tile.y,placement.sourcePlane}},
            {"shape",placement.shape},{"rotation",placement.rotation},{"ordinal",placement.ordinal}};
}
}

Json auditScene(const WorldInspection& map, const cache::Cache& assets, const Json& args) {
    const int plane = option(args,"plane",0,0,3);
    const int limit = option(args,"limit",40,1,250);
    const int offset = option(args,"offset",0,0,10000000);
    const float tolerance = option(args,"tolerance_ticks",2,0,255) / 16.0f;
    const bool contact = args.value("contact",true);
    const auto& scene = map.world();
    std::map<Cell,const world::Location*> occupants;
    auto findings = Json::array();
    Json counts = Json::object();
    int seen = 0;
    auto note = [&](const char* type, Json data) {
        counts[type] = counts.value(type,0) + 1;
        if (seen++ < offset || findings.size() >= static_cast<std::size_t>(limit)) return;
        data["kind"] = type;
        findings.push_back(std::move(data));
    };
    std::size_t placements = 0, sampled = 0, outside = 0, visits = 0, vertices = 0;
    const assets::image::TextureStore images(assets);
    graphics::TextureLibrary textures(images);
    const assets::model::ModelStore store(assets);
    graphics::ModelLibrary library(store,textures);
    std::size_t missingModels = 0;
    auto regions = scene.loadedRegionIds();
    std::ranges::sort(regions);
    for (const auto id : regions) {
        const auto& region = *scene.region(id);
        const auto& locations = region.locations();
        for (const auto& loc : locations) {
            if (loc.tile.plane != plane) continue;
            ++placements;
            if (!loc.definition) note("unresolved",describe(loc));
            // Walls share anchors with ground objects and have directional
            // clipping. Only compare occupied scenery cells, not wall edges.
            world::CollisionBuilder::visit(loc,[&](world::TilePosition tile) {
                if (++visits > 1048576) throw ForgeError(ErrorKind::Operation,"Too many occupied cells for one audit");
                const auto [it,unique] = occupants.emplace(Cell{tile.x,tile.y,plane},&loc);
                if (!unique) note("overlap",{{"tile",{tile.x,tile.y,plane}},
                    {"first",describe(*it->second)},{"second",describe(loc)}});
            },[](world::TilePosition,int,int){});
        }
        if (!contact) continue;
        // Use the very same native variants, contour deformation and transforms
        // as the world renderer. Sample surface height at each rendered vertex.
        const auto built = graphics::LocationBuilder{}.build(region,plane,store,library);
        missingModels += built.missingModels;
        for (const auto& part : built.objects) {
            const auto& loc = locations[part.locationIndex];
            if ((loc.shape != 10 && loc.shape != 11) || !part.object.model) continue;
            const auto matrix = render::buildModelMatrix(part.object.transform);
            const auto origin = region.origin();
            float lowest = std::numeric_limits<float>::infinity(), highest = -lowest;
            std::size_t count = 0, buried = 0, missing = 0;
            for (const auto& mesh : part.object.model->meshes) {
                for (const auto& vertex : mesh.vertices) {
                    if (++vertices > 12000000) throw ForgeError(ErrorKind::Operation,"Contact audit too large. Retry with contact=false");
                    const auto point = matrix.transformPoint(vertex.position);
                    const float x = origin.x + point.x, y = origin.y - point.z;
                    const int i = static_cast<int>(std::floor(x)), j = static_cast<int>(std::floor(y));
                    const auto key = world::World::regionId(world::World::regionCoordAt({i,j,0}));
                    const auto* land = key ? scene.region(*key) : nullptr;
                    if (!land) { ++missing; continue; }
                    const auto delta = point.y - land->heightAt({i,j,loc.sourcePlane},{x-i,y-j});
                    lowest = std::min(lowest,delta);
                    highest = std::max(highest,delta);
                    buried += delta < -tolerance;
                    ++count;
                }
            }
            outside += missing;
            if (missing) {
                auto data = describe(loc);
                data["outside_vertices"] = missing;
                note("incomplete",std::move(data));
                continue;
            }
            if (!count) continue;
            ++sampled;
            if (lowest > tolerance || highest < -tolerance || buried*2 > count) {
                auto data = describe(loc);
                data["min_clearance_tiles"] = lowest;
                data["max_clearance_tiles"] = highest;
                data["buried_vertex_fraction"] = static_cast<double>(buried)/count;
                data["outside_vertices"] = missing;
                note(lowest > tolerance ? "floating" : "buried",std::move(data));
            }
        }
    }
    return {{"plane",plane},{"regions",regions},{"missing_models",missingModels},{"placements",placements},{"occupied_cells",occupants.size()},
            {"sampled_objects",sampled},{"outside_vertices",outside},{"counts",counts},
            {"findings",std::move(findings)},{"total",seen},
            {"next_offset",seen > offset+limit ? Json(offset+limit) : Json(nullptr)}};
}
}
