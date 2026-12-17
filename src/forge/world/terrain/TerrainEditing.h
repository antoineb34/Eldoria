#pragma once

#include "world/region/RegionUpdate.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "world/region/RegionLoader.h"
#include "world/World.h"

namespace eld::forge {

using EditGeneration = std::uint64_t;


enum class TerrainBrushOperation { Raise, Lower, Flatten, Smooth, Noise, Erode, SetHeight, Paint, SetSolid };
enum class TerrainFalloff { Constant, Linear, Smooth };

struct TerrainDab {
    double x = 0;
    double y = 0;
    bool operator==(const TerrainDab&) const = default;
};

struct TerrainPaint {
    std::optional<std::uint8_t> underlay;
    std::optional<std::uint8_t> overlay;
    std::optional<std::uint8_t> shape;
    std::optional<eld::world::QuarterTurn> turn;
};

struct TerrainBrush {
    TerrainBrushOperation operation = TerrainBrushOperation::Raise;
    TerrainFalloff falloff = TerrainFalloff::Linear;
    double radius = 2;
    // Elevation in world units per dab, or a 0–1 blend for flatten and smooth.
    double strength = 0.125;
    std::optional<int> flattenTicks;
    TerrainPaint paint;
    bool solid = true;
    std::uint32_t seed = 0;
    int talusTicks = 2;
    bool constrainHeight = false;
};

struct TerrainHeightSample {
    world::TerrainLayerPosition position;
    int ticks;
};

struct TerrainSurfaceSample {
    world::TerrainLayerPosition position;
    TerrainPaint paint;
    std::optional<bool> solid;
};

struct TerrainStroke {
    EditGeneration generation = 0;
    int sourcePlane = 0;
    TerrainBrush brush;
    std::vector<TerrainDab> dabs;
    std::vector<eld::world::TerrainLayerPosition> samples;
    std::vector<TerrainHeightSample> heights;
    std::vector<TerrainSurfaceSample> surfaces;
};

struct TerrainCornerChange {
    eld::world::TerrainLayerPosition position;
    // Ascending world elevation in units of 1/16 tile.
    int beforeTicks = 0;
    int afterTicks = 0;
};

struct TerrainCellFields {
    // Native raw floor IDs. A zero clears the field.
    std::uint8_t underlay = 0;
    std::uint8_t overlay = 0;
    std::uint8_t shape = 0;
    eld::world::QuarterTurn turn = eld::world::QuarterTurn::Zero;
    std::uint8_t settings = 0;
    bool operator==(const TerrainCellFields&) const = default;
};

struct TerrainCellChange {
    eld::world::TerrainLayerPosition position;
    TerrainCellFields before;
    TerrainCellFields after;
};

struct TerrainEdit {
    std::vector<TerrainCornerChange> corners;
    std::vector<TerrainCellChange> cells;

    bool allowNativeFields = false;

    bool empty() const { return corners.empty() && cells.empty(); }
};

struct TerrainDependencies {
    std::set<std::uint16_t> nativeRegions;
    std::set<std::uint16_t> loadedRegions;
    std::set<std::uint16_t> renderNeighbors;
};

struct TerrainFinding {
    enum class Kind { Warning, Error };
    Kind kind;
    eld::world::TerrainLayerPosition position;
    std::string message;
};

struct TerrainSupportChange {
    eld::world::TerrainLayerPosition anchor;
    eld::world::TilePosition movementTile;
    float beforeHeight = 0;
    float afterHeight = 0;
};

struct TerrainBlockedEdge {
    eld::world::TilePosition from;
    eld::world::TilePosition to;
};

struct TerrainGrade {
    eld::world::TerrainLayerPosition position;
    int maxCardinalDeltaTicks = 0;
};

struct TerrainPreview {
    EditGeneration generation = 0;
    TerrainEdit edit;
    std::vector<eld::world::Region> regions;
    TerrainDependencies dependencies;
    std::vector<TerrainFinding> findings;
    std::vector<TerrainSupportChange> support;
    std::vector<eld::world::TilePosition> blocked;
    std::vector<TerrainBlockedEdge> blockedEdges;
    // Steep cells identified by the World grade policy, independent of clipping.
    std::vector<TerrainGrade> steep;
};

using AuthoringRegionUpdate = eld::world::RegionUpdate;

class TerrainEditing {
public:
    using Publish = std::function<void(AuthoringRegionUpdate)>;
    virtual ~TerrainEditing() = default;

    // Committed terrain for normal streaming and scenery-region construction.
    virtual std::shared_ptr<const assets::region::Region> terrain(assets::region::RegionId region) const = 0;

    // Evaluates on the captured generation without modifying the workspace.
    virtual TerrainPreview preview(const TerrainStroke& stroke, const eld::world::World& world,
                                   const eld::world::SpawnSource& spawns,
                                   std::span<const eld::world::TilePosition> protectedTiles) const = 0;

    // The editor compares the candidate generation before calling. Validate all
    // before-values again. Stage all loaded replacements before invoking publish.
    // Commit the native overlay only after publish succeeds.
    virtual void apply(const TerrainEdit& edit, const eld::world::World& world,
                       const eld::world::SpawnSource& spawns, std::span<const eld::world::TilePosition> protectedTiles,
                       const Publish& publish) = 0;

    virtual std::set<assets::region::RegionId> editedRegions() const = 0;
    virtual std::unique_ptr<TerrainEditing> clone(world::TerrainSource base) const = 0;
};

std::unique_ptr<TerrainEditing> makeTerrainEditing(const eld::assets::region::RegionStore& maps,
                                                       const eld::location::LocationStore& definitions,
                                                       eld::world::TerrainSource base = {});

} // namespace eld::forge
