#include "world/procedural/ProceduralPlacement.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

#include "world/location/LocationLoader.h"
#include "world/collision/CollisionBuilder.h"
#include "world/procedural/LayoutGeometry.h"
#include "world/procedural/ProceduralTerrain.h"

namespace eld::forge {
namespace {

using world::TerrainLayerPosition;
using world::TilePosition;
using Definition = std::shared_ptr<const location::LocationDefinition>;

constexpr unsigned PlacementLimit = 4096;

auto key(TilePosition p) { return std::tuple{p.x,p.y,p.plane}; }

auto edgeKey(TilePosition a, TilePosition b) {
    const auto first = key(a), second = key(b);
    return first < second ? std::pair{first,second} : std::pair{second,first};
}

std::uint32_t randomNext(std::uint32_t& seed) {
    seed = seed*1664525u+1013904223u;
    auto mixed = seed ^ (seed >> 16);
    mixed *= 0x7feb352du;
    mixed ^= mixed >> 15;
    return mixed;
}

bool includes(const WorldArea& area, int x, int y, int plane) {
    return plane == area.plane && x>=area.x && y>=area.y &&
        x<area.x+area.width && y<area.y+area.height;
}

int appearanceShape(int shape) {
    if (shape==11) return 10;
    if (shape>=5 && shape<=8) return 4;
    return shape;
}

Definition requireDefinition(const location::LocationStore& store, std::uint16_t id, std::uint8_t shape) {
    const auto definition = store.find(id);
    if (!definition) throw ForgeError(ErrorKind::Target,"Missing location definition "+std::to_string(id));
    const int appearance = appearanceShape(shape);
    if (!definition->width || !definition->length ||
        !std::ranges::any_of(definition->models, [&](auto model) { return model.type.value_or(10)==appearance; })) {
        throw ForgeError(ErrorKind::Target,"Location "+std::to_string(id)+" has no supported model or footprint for shape "+
                         std::to_string(shape));
    }
    return definition;
}

float maxGrade(const world::TerrainCornerHeights& h) {
    return std::max({std::abs(h.southwest-h.southeast),std::abs(h.southeast-h.northeast),
                     std::abs(h.northeast-h.northwest),std::abs(h.northwest-h.southwest)});
}

class Footprints {
public:
    Footprints(const WorldSession& session, const world::World& world, std::span<const TilePosition> protectedTiles)
        : session_(session), world_(world), protected_(protectedTiles) {
        for (const auto id : world.loadedRegionIds()) {
            for (const auto& loc : world.region(id)->locations()) {
                reserve(loc.tile,loc.footprintWidth,loc.footprintLength);
            }
        }
    }

    std::optional<TilePosition> free(const Placement& candidate, const Definition& definition,
                              const WorldArea* area = nullptr, const ScatterConstraints* constraints = nullptr) const {
        const auto point = WorldSession::anchor(candidate);
        const auto* region = world_.region(candidate.region);
        if (!region || !declared(candidate.region)) return std::nullopt;
        const auto effectivePlane = region->tile(point).scenePlane;
        const auto [width,length] = world::LocationLoader::footprint(candidate.spawn,definition);
        for (int x=point.x; x<point.x+width; ++x) {
            for (int y=point.y; y<point.y+length; ++y) {
                const TilePosition tile{x,y,effectivePlane};
                const auto* current = world_.regionAt(tile);
                if (!current || !declared(current->id) ||
                    (area && !includes(*area,x,y,point.sourcePlane)) ||
                    occupied_.contains(key(tile)) || current->collision.blocked(tile) ||
                    std::ranges::find(protected_,tile) != protected_.end()) return std::nullopt;
                const TerrainLayerPosition source{x,y,point.sourcePlane};
                const auto& layer = current->tile(source);
                if (layer.scenePlane != effectivePlane ||
                    (source.sourcePlane > 0 && !layer.surface.underlay &&
                      (!layer.surface.overlay || layer.surface.overlayShape() != 1))) return std::nullopt;
                if (constraints) {
                    const auto ticks = static_cast<int>(std::lround(current->heightAt(source,{.5f,.5f})*16));
                    if ((constraints->minHeightTicks && ticks < *constraints->minHeightTicks) ||
                        (constraints->maxHeightTicks && ticks > *constraints->maxHeightTicks) ||
                        (constraints->maxSlopeTicks && maxGrade(current->cornerHeights(source))*16 > *constraints->maxSlopeTicks) ||
                        (constraints->underlay && layer.surface.underlay != constraints->underlay) ||
                        (constraints->overlay && layer.surface.overlay != constraints->overlay) ||
                        std::ranges::any_of(constraints->exclude,[&](const auto& zone) { return includes(zone,x,y,source.sourcePlane); })) {
                        return std::nullopt;
                    }
                }
            }
        }
        const auto anchor = TilePosition{point.x,point.y,effectivePlane};
        if (candidate.spawn.shape <= 3 && definition->solid && !definition->hollow) {
            const auto loc = world::LocationLoader{}.loadClipping(candidate.spawn,definition,region->origin(),effectivePlane);
            bool conflict = false;
            world::CollisionBuilder::visit(loc, [](auto) {}, [&](auto tile,int dx,int dy) {
                const TilePosition edge{tile.x+dx,tile.y+dy,tile.plane};
                const auto* adjacent = world_.regionAt(edge);
                conflict |= !adjacent || !declared(adjacent->id) || !world_.canMove(tile,edge)
                    || occupied_.contains(key(edge)) || blockedEdges_.contains(edgeKey(tile,edge))
                    || std::ranges::find(protected_,edge) != protected_.end();
            });
            if (conflict) return std::nullopt;
        }
        return anchor;
    }

    void reserve(const Placement& placement, const Definition& definition, TilePosition anchor) {
        const auto [width,length] = world::LocationLoader::footprint(placement.spawn,definition);
        reserve(anchor,width,length);
        if (placement.spawn.shape<=3 && definition->solid && !definition->hollow) {
            const auto loc = world::LocationLoader{}.loadClipping(placement.spawn,definition,
                world_.region(placement.region)->origin(),anchor.plane);
            world::CollisionBuilder::visit(loc,[](auto){},[&](auto tile,int dx,int dy) {
                blockedEdges_.insert(edgeKey(tile,{tile.x+dx,tile.y+dy,tile.plane}));
            });
        }
    }

    bool nearOccupied(const Placement& placement, const Definition& definition, TilePosition tile, unsigned spacing) const {
        const auto [width,length] = world::LocationLoader::footprint(placement.spawn,definition);
        // Spacing is Chebyshev distance to the closest occupied tile.
        const auto radius = int(spacing)-1;
        for (int x=tile.x-radius; x<tile.x+width+radius; ++x) {
            auto found = occupied_.lower_bound({x,tile.y-radius,0});
            while (found!=occupied_.end() && std::get<0>(*found)==x && std::get<1>(*found)<tile.y+length+radius) {
                if (std::get<2>(*found)==tile.plane) return true;
                ++found;
            }
        }
        return false;
    }

private:
    bool declared(std::uint16_t id) const {
        return std::ranges::find(session_.target().regions,id) != session_.target().regions.end();
    }

    void reserve(TilePosition p, int width,int length) {
        for (int dx=0; dx<width; ++dx) for (int dy=0; dy<length; ++dy) {
            occupied_.insert({p.x+dx,p.y+dy,p.plane});
        }
    }

    const WorldSession& session_;
    const world::World& world_;
    std::span<const TilePosition> protected_;
    using Coordinate = std::tuple<int,int,int>;
    std::set<Coordinate> occupied_;
    std::set<std::pair<Coordinate,Coordinate>> blockedEdges_;
};

Placement newPlacement(const WorldSession& session, std::uint64_t& next, std::uint16_t definition,
                       std::uint8_t shape, std::uint8_t rotation, TerrainLayerPosition at) {
    if (shape>63 || rotation>3 || next==std::numeric_limits<std::uint64_t>::max()) {
        throw ForgeError(ErrorKind::Operation,"Invalid native shape, rotation or exhausted placement identities");
    }
    auto placement = session.create(definition,shape,at);
    placement.id = PlacementId{next};
    placement.spawn.rotation = rotation;
    return placement;
}

std::vector<AssemblyAnchor> assemblyAnchors(const PlaceAssembly& item) {
    if (item.anchors.empty()==item.line.empty() || item.anchors.size()>PlacementLimit) {
        throw ForgeError(ErrorKind::Recipe,"Assembly needs either anchors or a path, with at most 4096 instances");
    }
    if (item.line.empty()) return item.anchors;
    validateLayoutLine(item.line,2);
    if (!(item.spacing>=1 && item.spacing<=256) || item.plane<0 || item.plane>3) {
        throw ForgeError(ErrorKind::Recipe,"Path assemblies need spacing in 1..256 tiles and a source plane in 0..3");
    }
    std::vector<AssemblyAnchor> result;
    double distance = 0;
    for (std::size_t i=1; i<item.line.size(); ++i) {
        const auto start = item.line[i-1], end = item.line[i];
        const auto dx = end.x-start.x, dy = end.y-start.y;
        const auto length = std::hypot(dx,dy);
        const unsigned turns = !item.followPath ? 0 :
            std::abs(dx)>=std::abs(dy) ? (dx>=0 ? 0 : 2) : (dy>=0 ? 3 : 1);
        while (distance < length || (i+1==item.line.size() && distance<=length)) {
            if (result.size()==PlacementLimit) throw ForgeError(ErrorKind::Operation,"Path assembly exceeds 4096 anchors");
            const auto fraction = distance/length;
            result.push_back({{static_cast<int>(std::floor(start.x+dx*fraction)),
                               static_cast<int>(std::floor(start.y+dy*fraction)),item.plane},
                               static_cast<std::uint8_t>(turns)});
            distance += item.spacing;
        }
        distance -= length;
    }
    return result;
}

}

PlacementEdit planScatter(const ScatterLocations& item, const WorldSession& session, const world::World& world,
                          const location::LocationStore& store, std::span<const TilePosition> protectedTiles) {
    const auto& rules = *item.constraints;
    const auto tiles = layoutAreaSize(item.area);
    if (item.definitions.empty() || item.definitions.size()>256 || item.spacing<1 || item.spacing>64 ||
        item.shape>63 || item.count>PlacementLimit || rules.exclude.size()>64 ||
        (rules.density && !(*rules.density>0 && *rules.density<=100)) ||
        (rules.clusterTiles && (*rules.clusterTiles<2 || *rules.clusterTiles>256)) ||
        (rules.minHeightTicks && (*rules.minHeightTicks<0 || *rules.minHeightTicks>1020)) ||
        (rules.maxHeightTicks && (*rules.maxHeightTicks<rules.minHeightTicks.value_or(0) || *rules.maxHeightTicks>1020)) ||
        (rules.maxSlopeTicks && (*rules.maxSlopeTicks<0 || *rules.maxSlopeTicks>255)) ||
        rules.rotations.size()>4 || std::ranges::any_of(rules.rotations, [](auto turn) { return turn>3; }) ||
        rules.saveAs.size()>128) {
        throw ForgeError(ErrorKind::Recipe,"Invalid scatter density, height, slope, rotation, spacing or selection options");
    }
    const auto count = rules.density ? static_cast<unsigned>(std::lround(tiles * *rules.density/100.)) : item.count;
    const auto minimum = rules.minimum.value_or(count);
    if (!count || count>PlacementLimit || minimum>count) {
        throw ForgeError(ErrorKind::Recipe,"Scatter requires a positive target of at most 4096 placements and minimum <= target");
    }
    if (!rules.line.empty()) {
        validateLayoutLine(rules.line,2);
        if (!(rules.minDistance>=0 && rules.maxDistance>=rules.minDistance && rules.maxDistance<=64)) {
            throw ForgeError(ErrorKind::Recipe,"Scatter path distances must be ordered in 0..64 tiles");
        }
    }
    for (const auto& zone : rules.exclude) layoutAreaSize(zone);
    std::vector<Definition> definitions;
    for (const auto id : item.definitions) definitions.push_back(requireDefinition(store,id,item.shape));
    std::vector<std::size_t> order(tiles);
    std::iota(order.begin(),order.end(),0);
    auto random = item.seed;
    for (std::size_t i=order.size(); i>1; --i) std::swap(order[i-1],order[randomNext(random)%i]);
    const auto points = [&](std::size_t index) {
        return TerrainLayerPosition{item.area.x+static_cast<int>(index%item.area.width),
                                     item.area.y+static_cast<int>(index/item.area.width),item.area.plane};
    };
    if (rules.clusterTiles) {
        // Rank a seeded shortlist by smooth world-space density. The initial
        // shuffle breaks ties and still distributes points inside a cluster.
        std::vector<unsigned> density(tiles);
        for (std::size_t i=0; i<tiles; ++i) {
            const auto p = points(i);
            density[i] = static_cast<unsigned>(layoutNoise(p.x,p.y,*rules.clusterTiles,item.seed)*8);
        }
        std::stable_sort(order.begin(),order.end(),[&](auto a,auto b) { return density[a]>density[b]; });
    }

    Footprints footprints(session,world,protectedTiles);
    PlacementEdit edit;
    auto next = session.nextId();
    std::size_t scanned = 0;
    for (auto i : order) {
        ++scanned;
        const auto p = points(i);
        if (!rules.line.empty()) {
            const auto distance = projectLayoutLine(rules.line,{p.x+.5,p.y+.5}).distance;
            if (distance<rules.minDistance || distance>rules.maxDistance) continue;
        }
        const auto variant = randomNext(random)%definitions.size();
        const auto turn = rules.rotations.empty() ? std::uint8_t{0} :
            rules.rotations[randomNext(random)%rules.rotations.size()];
        const auto placement = newPlacement(session,next,item.definitions[variant],item.shape,turn,p);
        const auto tile = footprints.free(placement,definitions[variant],&item.area,&rules);
        if (!tile || footprints.nearOccupied(placement,definitions[variant],*tile,item.spacing)) continue;
        footprints.reserve(placement,definitions[variant],*tile);
        edit.placements.push_back({std::nullopt,placement});
        ++next;
        if (edit.placements.size()==count) break;
    }
    if (edit.placements.size()<minimum) {
        throw ForgeError(ErrorKind::Operation,"Scatter placed "+std::to_string(edit.placements.size())+
                         " of minimum "+std::to_string(minimum)+" after checking "+std::to_string(scanned)+
                         " anchors; review footprint, collision, surface, grade and spacing constraints");
    }
    return edit;
}

PlacementEdit planAssembly(const PlaceAssembly& item, const WorldSession& session, const world::World& world,
                           const location::LocationStore& store, std::span<const TilePosition> protectedTiles) {
    const auto anchors = assemblyAnchors(item);
    if (item.parts.empty() || item.parts.size()>64 || anchors.size()>PlacementLimit/item.parts.size() ||
        item.name.size()>100 || item.saveAs.size()>128 || (!item.name.empty() && item.parts.size()<2)) {
        throw ForgeError(ErrorKind::Recipe,"Assembly needs 1..64 parts and at most 4096 placements; named groups need two parts");
    }
    std::vector<Definition> definitions;
    for (const auto& part : item.parts) {
        if (part.rotation>3 || part.shape>63 || part.offset[0] < -256 || part.offset[0] > 256 ||
            part.offset[1] < -256 || part.offset[1] > 256 || part.offset[2] < -3 || part.offset[2] > 3) {
            throw ForgeError(ErrorKind::Recipe,"Assembly part exceeds offset, plane, shape or rotation limits");
        }
        definitions.push_back(requireDefinition(store,part.definition,part.shape));
    }
    PlacementEdit edit;
    Footprints footprints(session,world,protectedTiles);
    auto next = session.nextId();
    auto nextGroup = session.nextGroupId();
    for (std::size_t i=0; i<anchors.size(); ++i) {
        const auto& anchor = anchors[i];
        const auto [x,y,plane] = anchor.position;
        if (x<0 || y<0 || x>=16384 || y>=16384 || plane<0 || plane>3 || anchor.turns>3) {
            throw ForgeError(ErrorKind::Selection,"Assembly anchor is outside the native grid or quarter-turn range");
        }
        std::vector<PlacementId> members;
        for (std::size_t j=0; j<item.parts.size(); ++j) {
            const auto& part = item.parts[j];
            const auto footprint = item.rotateFootprints
                ? world::LocationLoader::footprint({.shape=part.shape,.rotation=part.rotation},definitions[j])
                : std::pair{1,1};
            const auto [east,north] = rotateLayoutOffset(part.offset[0],part.offset[1],anchor.turns,footprint);
            const auto placement = newPlacement(session,next,part.definition,part.shape,
                (part.rotation+anchor.turns)%4,{x+east,y+north,plane+part.offset[2]});
            const auto tile = footprints.free(placement,definitions[j]);
            if (!tile) {
                throw ForgeError(ErrorKind::Operation,"Assembly part "+std::to_string(j+1)+" at "+
                    std::to_string(x+east)+","+std::to_string(y+north)+
                    " intersects collision, a protected tile, an existing footprint or an undeclared region");
            }
            footprints.reserve(placement,definitions[j],*tile);
            members.push_back(placement.id);
            edit.placements.push_back({std::nullopt,placement});
            ++next;
        }
        if (!item.name.empty()) {
            if (nextGroup==std::numeric_limits<std::uint64_t>::max()) throw ForgeError(ErrorKind::Operation,"No group IDs remain");
            const auto name = anchors.size()==1 ? item.name : item.name+" "+std::to_string(i+1);
            auto group = session.makeGroup(name,{x,y,plane},std::move(members));
            group.id = PlacementGroupId{nextGroup++};
            edit.groups.push_back({std::nullopt,std::move(group)});
        }
    }
    return edit;
}

PlacementEdit replaceLocations(std::span<const PlacementId> ids, std::uint16_t id, const WorldSession& session,
                               const location::LocationStore& store) {
    if (ids.empty()) throw ForgeError(ErrorKind::Selection,"Replacement requires selected locations");
    PlacementEdit result;
    for (auto placementId : ids) {
        const auto before = session.find(placementId);
        if (!before) throw ForgeError(ErrorKind::Selection,"A selected location has been removed");
        const auto previous = store.find(before->spawn.definitionId);
        const auto replacement = requireDefinition(store,id,before->spawn.shape);
        if (!previous || previous->solid!=replacement->solid || previous->hollow!=replacement->hollow ||
            previous->impenetrable!=replacement->impenetrable ||
            world::LocationLoader::footprint(before->spawn,previous)!=world::LocationLoader::footprint(before->spawn,replacement)) {
            throw ForgeError(ErrorKind::Operation,"Replacement would change footprint or clipping; remove then place explicitly");
        }
        auto after = *before;
        after.spawn.definitionId = id;
        result.placements.push_back({before,after});
    }
    return result;
}

}
