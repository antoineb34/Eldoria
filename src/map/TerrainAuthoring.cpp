#include "TerrainAuthoring.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <tuple>

#include "map/TerrainEncoder.h"

namespace eld::runtime::map {
namespace {

using eld::region::RegionData;
using eld::region::TileFlag;
using eld::world::TerrainLayerPosition;
using eld::world::TilePosition;
using eld::world::World;

constexpr int RegionSize = World::RegionSize;
constexpr int MapSize = RegionSize * 256;
constexpr int PlaneCount = eld::region::RegionData::LevelCount;
constexpr int TicksPerTile = 16;
constexpr int NativeUnitsPerTick = 8;
constexpr auto Solid = eld::region::tileFlagMask(TileFlag::Solid);
constexpr std::array<std::pair<int, int>, 8> Adjacent{{
    {-1, -1}, {-1, 0}, {-1, 1}, {0, -1}, {0, 1}, {1, -1}, {1, 0}, {1, 1}
}};

using RegionId = std::uint16_t;
using Sample = std::pair<int, int>;
using PositionKey = std::tuple<int, int, int>;

PositionKey key(TerrainLayerPosition position)
{
    return {position.x, position.y, position.sourcePlane};
}

std::optional<RegionId> owner(int x, int y)
{
    if (x < 0 || y < 0 || x >= MapSize || y >= MapSize) return std::nullopt;
    return World::regionId({x / RegionSize, y / RegionSize});
}

std::size_t nativeIndex(TerrainLayerPosition p)
{
    return RegionData::tileIndex(p.sourcePlane, {p.x % RegionSize, p.y % RegionSize});
}

TerrainCellFields fields(const RegionData::Tile& tile)
{
    return {tile.underlay, tile.overlay, tile.shape,
            static_cast<eld::world::QuarterTurn>(tile.rotation), tile.flags};
}

int ticks(const RegionData::Tile& tile)
{
    return -tile.height / NativeUnitsPerTick;
}

struct InvalidEdit : std::invalid_argument {
    InvalidEdit(TerrainLayerPosition position, const char* message)
        : std::invalid_argument(message), position(position) {}
    TerrainLayerPosition position;
};

struct Affected {
    TerrainDependencies dependencies;
    std::set<RegionId> meshes;
    std::set<PositionKey> cells;
};

struct Draft {
    std::map<RegionId, RegionData> data;
    Affected affected;
};

struct CommittedRegion {
    RegionData data;
    std::vector<std::uint8_t> bytes;
};

bool isHeightBrush(TerrainBrushOperation operation)
{
    return operation != TerrainBrushOperation::Paint && operation != TerrainBrushOperation::SetSolid;
}

double weightAt(TerrainFalloff falloff, double distance, double radius)
{
    const double t = 1 - distance / radius;
    switch (falloff) {
    case TerrainFalloff::Constant: return 1;
    case TerrainFalloff::Linear: return t;
    case TerrainFalloff::Smooth: return t * t * (3 - 2 * t);
    }
    throw std::invalid_argument("Unknown terrain falloff");
}

std::map<Sample, double> brushSamples(const TerrainStroke& stroke, const eld::region::RegionStore& maps)
{
    const auto& brush = stroke.brush;
    if (stroke.sourcePlane < 0 || stroke.sourcePlane >= PlaneCount ||
        !std::isfinite(brush.radius) || brush.radius <= 0 || brush.radius > MapSize ||
        !std::isfinite(brush.strength) || brush.strength < 0) {
        throw std::invalid_argument("Invalid terrain source layer, radius or strength");
    }
    if ((brush.operation == TerrainBrushOperation::Flatten || brush.operation == TerrainBrushOperation::Smooth) &&
        brush.strength > 1) {
        throw std::invalid_argument("Smoothing and flatten strength must be between zero and one");
    }
    if (brush.operation == TerrainBrushOperation::Flatten && !brush.flattenTicks) {
        throw std::invalid_argument("Flatten requires a captured target height");
    }
    std::map<Sample, double> samples;
    const bool heightBrush = isHeightBrush(brush.operation);
    if (heightBrush && brush.strength == 0) return samples;
    const double offset = heightBrush ? 0 : .5;
    for (const auto& dab : stroke.dabs) {
        if (!std::isfinite(dab.x) || !std::isfinite(dab.y) ||
            dab.x < 0 || dab.x >= MapSize || dab.y < 0 || dab.y >= MapSize) {
            throw std::invalid_argument("Terrain dab is outside the native map");
        }
        const int west = std::max(0, static_cast<int>(std::ceil(dab.x - brush.radius - offset)));
        const int east = std::min(MapSize - 1, static_cast<int>(std::floor(dab.x + brush.radius - offset)));
        const int south = std::max(0, static_cast<int>(std::ceil(dab.y - brush.radius - offset)));
        const int north = std::min(MapSize - 1, static_cast<int>(std::floor(dab.y + brush.radius - offset)));
        for (int x = west; x <= east; ++x) {
            for (int y = south; y <= north; ++y) {
                const double distance = std::hypot(x + offset - dab.x, y + offset - dab.y);
                if (distance > brush.radius) continue;
                const double weight = heightBrush ? weightAt(brush.falloff, distance, brush.radius) : 1;
                if (weight == 0) continue;
                if (!maps.contains(*owner(x, y))) {
                    throw InvalidEdit({x, y, stroke.sourcePlane}, "Brush touches an unindexed terrain region");
                }
                samples[{x, y}] += weight;
            }
        }
    }
    return samples;
}

TerrainCellFields paint(TerrainCellFields result, const TerrainPaint& paint)
{
    if (paint.underlay) result.underlay = *paint.underlay;
    if (paint.overlay) result.overlay = *paint.overlay;
    if (paint.overlay && !result.overlay) {
        result.shape = 0;
        result.turn = eld::world::QuarterTurn::Zero;
    } else {
        if (paint.shape) result.shape = *paint.shape;
        if (paint.turn) result.turn = *paint.turn;
    }
    return result;
}

float grade(const eld::world::TerrainCornerHeights& corners)
{
    const auto [sw, se, ne, nw] = corners;
    return std::max({std::abs(sw - se), std::abs(se - ne), std::abs(ne - nw), std::abs(nw - sw)});
}

std::optional<int> supportLayer(const eld::world::Terrain& terrain, TilePosition p)
{
    const TerrainLayerPosition levelOne{p.x, p.y, 1};
    const bool bridge = terrain.contains(levelOne) && terrain.tile(levelOne).flags.bridge;
    const int source = p.plane + (bridge ? 1 : 0);
    const TerrainLayerPosition layer{p.x, p.y, source};
    if (!terrain.contains(layer)) return std::nullopt;
    const auto& tile = terrain.tile(layer);
    if (tile.scenePlane != p.plane) return std::nullopt;
    if (source > 0 && !tile.surface.underlay &&
        (!tile.surface.overlay || tile.surface.shape != 1)) return std::nullopt;
    return source;
}

class NativeTerrainAuthoring final : public TerrainAuthoring {
public:
    NativeTerrainAuthoring(const eld::region::RegionStore& maps, const eld::location::LocationLoader& definitions,
                           const eld::cache::Cache& cache)
        : maps_(maps), definitions_(definitions), nativeMaps_(cache.open(eld::cache::IndexId::Maps)),
          nativeIndex_(eld::map::readMapIndex(cache)) {}

    const RegionData& terrain(RegionId region) const override
    {
        if (const auto it = edited_.find(region); it != edited_.end()) return it->second->data;
        return maps_.read(region);
    }

    TerrainPreview preview(const TerrainStroke& stroke, const World& world, const SpawnSource& spawns,
                           std::span<const TilePosition> protectedTiles) const override
    {
        TerrainPreview result;
        result.generation = stroke.generation;
        try {
            result.edit = evaluate(stroke, spawns);
            const auto draft = prepare(result.edit, world);
            result.dependencies = draft.affected.dependencies;
            buildUpdate(draft, world, spawns, protectedTiles, &result);
        } catch (const InvalidEdit& error) {
            result.findings.push_back({TerrainFinding::Kind::Error, error.position, error.what()});
        } catch (const std::invalid_argument& error) {
            result.findings.push_back({TerrainFinding::Kind::Error, {0, 0, stroke.sourcePlane}, error.what()});
        } catch (const std::runtime_error& error) {
            result.findings.push_back({TerrainFinding::Kind::Error, {0, 0, stroke.sourcePlane}, error.what()});
        }
        return result;
    }

    void apply(const TerrainEdit& edit, const World& world, const SpawnSource& spawns,
               std::span<const TilePosition> protectedTiles, const Publish& publish) override
    {
        if (edit.empty()) return;
        auto draft = prepare(edit, world);
        auto update = buildUpdate(draft, world, spawns, protectedTiles);
        auto next = edited_;
        for (auto& [region, data] : draft.data) {
            if (data.tiles == maps_.read(region).tiles) {
                next.erase(region);
            } else {
                const auto* entry = nativeIndex_.find(region);
                if (!entry) {
                    throw std::runtime_error("Unknown native map region " + std::to_string(region));
                }
                const auto original = nativeMaps_.get(entry->terrainFileId).getBytes();
                auto bytes = eld::map::TerrainEncoder{}.encode(original, data);
                next[region] = std::make_shared<CommittedRegion>(CommittedRegion{std::move(data), std::move(bytes)});
            }
        }
        publish(std::move(update));
        edited_.swap(next);
    }

    NativeTerrainPayloads nativePayloads() const override
    {
        NativeTerrainPayloads payloads;
        for (const auto& [id, region] : edited_) payloads.emplace(id, region->bytes);
        return payloads;
    }

private:
    const RegionData::Tile& tile(TerrainLayerPosition position) const
    {
        const auto region = owner(position.x, position.y);
        if (!region || !maps_.contains(*region) || position.sourcePlane < 0 || position.sourcePlane >= PlaneCount) {
            throw InvalidEdit(position, "Native terrain sample is unavailable");
        }
        return terrain(*region).tiles[nativeIndex(position)];
    }

    TerrainEdit evaluate(const TerrainStroke& stroke, const SpawnSource& spawns) const
    {
        const auto& brush = stroke.brush;
        const auto operation = brush.operation;
        const int plane = stroke.sourcePlane;
        TerrainEdit edit;
        std::map<RegionId, std::set<std::size_t>> upperAnchors;
        const auto occupied = [&](TerrainLayerPosition corner) {
            for (int dx : {-1, 0}) {
                for (int dy : {-1, 0}) {
                    const TerrainLayerPosition cell{corner.x + dx, corner.y + dy, corner.sourcePlane};
                    const auto id = owner(cell.x, cell.y);
                    if (!id || !maps_.contains(*id)) continue;
                    const auto& ground = tile(cell);
                    if (ground.underlay || ground.overlay || ground.flags) return true;
                    auto [anchors, inserted] = upperAnchors.try_emplace(*id);
                    if (inserted) {
                        const auto& records = spawns ? spawns(*id) : maps_.read(*id).locations;
                        for (const auto& spawn : records) {
                            if (spawn.level > 0) anchors->second.insert(RegionData::tileIndex(spawn.level, spawn.position));
                        }
                    }
                    if (anchors->second.contains(nativeIndex(cell))) return true;
                }
            }
            return false;
        };

        for (const auto& [point, weight] : brushSamples(stroke, maps_)) {
            const auto [x, y] = point;
            const TerrainLayerPosition position{x, y, plane};
            const auto& before = tile(position);
            if (!isHeightBrush(operation)) {
                const auto old = fields(before);
                auto next = old;
                if (operation == TerrainBrushOperation::Paint) {
                    next = paint(old, brush.paint);
                } else if (brush.solid) {
                    next.settings |= Solid;
                } else {
                    next.settings &= ~Solid;
                }
                if (next != old) edit.cells.push_back({position, old, next});
                continue;
            }

            const int old = ticks(before);
            const double amount = weight * brush.strength;
            double next = old;
            switch (operation) {
            case TerrainBrushOperation::Raise: next += amount * TicksPerTile; break;
            case TerrainBrushOperation::Lower: next -= amount * TicksPerTile; break;
            case TerrainBrushOperation::Flatten:
                next = std::lerp(static_cast<double>(old), static_cast<double>(*brush.flattenTicks), std::min(1.0, amount));
                break;
            case TerrainBrushOperation::Smooth: {
                if (amount == 0) break;
                // Read every neighbor from the committed snapshot.
                int sum = old * 4;
                for (const auto [dx, dy] : Adjacent) {
                    sum += ticks(tile({x + dx, y + dy, plane})) * (dx && dy ? 1 : 2);
                }
                next = std::lerp(static_cast<double>(old), sum / 16.0, std::min(1.0, amount));
                break;
            }
            default: throw InvalidEdit(position, "Unknown terrain operation");
            }
            constexpr int MaxTicks = PlaneCount * 255;
            if (!std::isfinite(next) || next <= -.5 || next >= MaxTicks + .5) {
                throw InvalidEdit(position, "Elevation exceeds the native height range");
            }
            const int value = static_cast<int>(std::lround(next));
            const int delta = value - old;
            if (!delta) continue;
            edit.corners.push_back({position, old, value});
            for (int source = plane + 1; source < PlaneCount; ++source) {
                const TerrainLayerPosition upper{x, y, source};
                if (occupied(upper)) break;
                const int height = ticks(tile(upper));
                edit.corners.push_back({upper, height, height + delta});
            }
        }
        return edit;
    }

    Draft prepare(const TerrainEdit& edit, const World& world) const
    {
        Draft draft;
        std::set<PositionKey> heightChanges;
        std::set<PositionKey> affectedHeights;
        std::set<PositionKey> cellChanges;
        auto& affected = draft.affected;
        const auto mutableTile = [&](TerrainLayerPosition p) -> RegionData::Tile& {
            const auto id = *owner(p.x, p.y);
            auto found = draft.data.find(id);
            if (found == draft.data.end()) found = draft.data.emplace(id, terrain(id)).first;
            affected.dependencies.nativeRegions.insert(id);
            return found->second.tiles[nativeIndex(p)];
        };
        const auto markCell = [&](int x, int y, int plane) {
            if (const auto id = owner(x, y); id && maps_.contains(*id)) {
                affected.cells.emplace(x, y, plane);
                if (world.loaded(*id)) affected.meshes.insert(*id);
            }
        };
        const auto markRender = [&](int west, int south, int east, int north) {
            for (int rx = std::max(0, west) / RegionSize; rx <= std::min(MapSize - 1, east) / RegionSize; ++rx) {
                for (int ry = std::max(0, south) / RegionSize; ry <= std::min(MapSize - 1, north) / RegionSize; ++ry) {
                    const auto id = *World::regionId({rx, ry});
                    if (maps_.contains(id)) {
                        affected.dependencies.renderNeighbors.insert(id);
                        if (world.loaded(id)) affected.dependencies.loadedRegions.insert(id);
                    }
                }
            }
        };
        for (const auto& change : edit.corners) {
            const auto p = change.position;
            if (ticks(tile(p)) != change.beforeTicks || !heightChanges.insert(key(p)).second ||
                change.beforeTicks == change.afterTicks) {
                throw InvalidEdit(p, "Invalid or stale terrain corner change");
            }
            if (change.afterTicks < 0 || change.afterTicks > PlaneCount * 255) {
                throw InvalidEdit(p, "Elevation exceeds the native height range");
            }
            mutableTile(p).height = -change.afterTicks * NativeUnitsPerTick;
            affectedHeights.insert(key(p));
            if (p.sourcePlane + 1 < PlaneCount) affectedHeights.emplace(p.x, p.y, p.sourcePlane + 1);
            for (int dx : {-1, 0}) {
                for (int dy : {-1, 0}) markCell(p.x + dx, p.y + dy, p.sourcePlane);
            }
            markRender(p.x - 2, p.y - 2, p.x + 1, p.y + 1);
        }
        for (const auto& change : edit.cells) {
            const auto p = change.position;
            if (fields(tile(p)) != change.before || !cellChanges.insert(key(p)).second || change.before == change.after) {
                throw InvalidEdit(p, "Invalid or stale terrain cell change");
            }
            const auto& f = change.after;
            const bool overlayChanged = f.overlay != change.before.overlay || f.shape != change.before.shape ||
                                        f.turn != change.before.turn;
            if (f.underlay > 174 || f.shape >= 12 || eld::world::quarterTurns(f.turn) >= 4 ||
                f.settings > 32 || ((f.settings ^ change.before.settings) & ~Solid) ||
                (overlayChanged && !f.overlay && (f.shape || f.turn != eld::world::QuarterTurn::Zero))) {
                throw InvalidEdit(p, "Terrain fields exceed native ranges or change protected settings");
            }
            auto& dest = mutableTile(p);
            dest.underlay = f.underlay;
            dest.overlay = f.overlay;
            dest.shape = f.shape;
            dest.rotation = eld::world::quarterTurns(f.turn);
            dest.flags = f.settings;
            markCell(p.x, p.y, p.sourcePlane);
            if (f.underlay != change.before.underlay) markRender(p.x - 5, p.y - 5, p.x + 4, p.y + 4);
        }
        for (const auto [x, y, plane] : affectedHeights) {
            const TerrainLayerPosition p{x, y, plane};
            const auto& data = draft.data.at(*owner(x, y));
            const auto next = data.tiles[nativeIndex(p)].height;
            const auto old = tile(p).height;
            const int lowerNext = plane ? data.tiles[nativeIndex({x, y, plane - 1})].height : 0;
            const int lowerOld = plane ? tile({x, y, plane - 1}).height : 0;
            if (lowerNext - next != lowerOld - old && !eld::map::TerrainEncoder::explicitStep(next, lowerNext)) {
                throw InvalidEdit(p, "Native height offset is unrepresentable on this layer");
            }
        }
        affected.dependencies.loadedRegions.insert(affected.meshes.begin(), affected.meshes.end());
        return draft;
    }

    AuthoringRegionUpdate buildUpdate(const Draft& draft, const World& world, const SpawnSource& spawns,
                                      std::span<const TilePosition> protectedTiles, TerrainPreview* preview = nullptr) const
    {
        const TerrainSource source = [&](RegionId id) -> const RegionData& {
            const auto found = draft.data.find(id);
            return found == draft.data.end() ? terrain(id) : found->second;
        };
        AuthoringRegionUpdate update;
        update.terrain = draft.affected.dependencies.loadedRegions;
        // An anchor can lie outside the currently streamed view.
        // A preview needs geometry/collision from the stroke itself. The
        // publisher also prepares render-only neighbors of changed samples.
        auto required = preview ? draft.affected.meshes : update.terrain;
        for (const auto p : protectedTiles) {
            if (const auto id = owner(p.x, p.y); id && maps_.contains(*id) && !world.loaded(*id)) {
                for (int dx : {0, 1}) {
                    for (int dy : {0, 1}) {
                        const auto cornerOwner = owner(p.x + dx, p.y + dy);
                        if (cornerOwner && draft.data.contains(*cornerOwner)) required.insert(*id);
                    }
                }
            }
        }
        update.regions.reserve(required.size());
        std::map<RegionId, const eld::world::Region*> rebuilt;
        for (const auto id : required) {
            auto& after = update.regions.emplace_back(builder_.build(id, maps_, definitions_, spawns, nullptr, source));
            rebuilt.emplace(id, &after);
            const auto* before = world.region(id);
            if (!before || !draft.affected.meshes.contains(id)) continue;
            const auto& records = spawns ? spawns(id) : maps_.read(id).locations;
            for (std::size_t i = 0; i < after.locations.size(); ++i) {
                const auto& location = after.locations[i];
                if (i >= before->locations.size() || before->locations[i].groundHeights != location.groundHeights) {
                    update.scenery.insert(id);
                    if (preview && i < before->locations.size()) {
                        preview->support.push_back({{location.tile.x, location.tile.y, records[i].level}, location.tile,
                                                    before->locations[i].position.y, location.position.y});
                    }
                }
            }
        }
        for (const auto p : protectedTiles) {
            const auto id = owner(p.x, p.y);
            if (!id || !rebuilt.contains(*id)) continue;
            const auto& region = *rebuilt.at(*id);
            const auto sourcePlane = supportLayer(region.terrain, p);
            if (!sourcePlane || region.collision.blocked(p)) {
                throw InvalidEdit({p.x, p.y, sourcePlane.value_or(p.plane)}, "Edit would block or remove a protected footing");
            }
            const TerrainLayerPosition position{p.x, p.y, *sourcePlane};
            if (const auto* old = world.terrainAt(p)) {
                const auto oldPlane = supportLayer(*old, p);
                if (oldPlane && *oldPlane != *sourcePlane) {
                    throw InvalidEdit(position, "Edit would change the source layer of a protected footing");
                }
                if (oldPlane && preview) {
                    const auto before = old->heightAt(position, {.5f, .5f});
                    const auto after = region.terrain.heightAt(position, {.5f, .5f});
                    if (after != before) preview->support.push_back({position, p, before, after});
                }
            }
        }
        if (preview) describeCollision(draft.affected, rebuilt, world, *preview);
        std::erase_if(update.regions, [&](const auto& region) { return !world.loaded(region.id); });
        return update;
    }

    static void describeCollision(const Affected& affected,
                                  const std::map<RegionId, const eld::world::Region*>& rebuilt,
                                  const World& world, TerrainPreview& preview)
    {
        std::set<PositionKey> reportedBlocked;
        std::set<PositionKey> reportedEdges;
        const auto regionAt = [&](int x, int y) {
            const auto id = owner(x, y);
            if (!id) return static_cast<const eld::world::Region*>(nullptr);
            const auto found = rebuilt.find(*id);
            return found == rebuilt.end() ? world.region(*id) : found->second;
        };
        for (const auto [x, y, plane] : affected.cells) {
            const auto* region = regionAt(x, y);
            if (!region) continue;
            const TerrainLayerPosition source{x, y, plane};
            const auto effective = region->terrain.tile(source).scenePlane;
            const TilePosition p{x, y, effective};
            const int rise = static_cast<int>(grade(region->terrain.cornerHeights(source)) * TicksPerTile);
            const bool blocked = region->collision.blocked(p);
            if (blocked && reportedBlocked.emplace(x, y, effective).second) preview.blocked.push_back(p);
            if (rise > TicksPerTile / 2) {
                preview.steep.push_back({source, rise});
                if (const auto* original = world.terrainAt(p);
                    !blocked && original && grade(original->cornerHeights(source)) <= .5f) {
                    preview.findings.push_back({TerrainFinding::Kind::Warning, source,
                                               "Grade exceeds half a tile; native collision remains walkable"});
                }
            }
            // The bridge deck and the bed can resolve to the same movement plane.
            if (!reportedEdges.emplace(x, y, effective).second) continue;
            for (const auto [dx, dy] : Adjacent) {
                const TilePosition next{x + dx, y + dy, effective};
                const auto* neighbor = regionAt(next.x, next.y);
                if (region->collision.blocksOwnEdge(p, dx, dy) ||
                    (neighbor && neighbor->collision.blocksOwnEdge(next, -dx, -dy))) {
                    preview.blockedEdges.push_back({p, next});
                }
            }
        }
    }

    const eld::region::RegionStore& maps_;
    const eld::location::LocationLoader& definitions_;
    eld::cache::Store nativeMaps_;
    eld::map::MapIndexData nativeIndex_;
    RegionBuilder builder_;
    std::map<RegionId, std::shared_ptr<const CommittedRegion>> edited_;
};

} // namespace

std::unique_ptr<TerrainAuthoring> makeTerrainAuthoring(const eld::region::RegionStore& maps,
                                                       const eld::location::LocationLoader& definitions,
                                                       const eld::cache::Cache& cache)
{
    return std::make_unique<NativeTerrainAuthoring>(maps, definitions, cache);
}

} // namespace eld::runtime::map
