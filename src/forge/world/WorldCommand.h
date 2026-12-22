#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "command/StagedInput.h"
#include "region/Region.h"
#include "world/terrain/TerrainEditing.h"
#include "world/procedural/ProceduralCommands.h"

namespace eld::forge {

using WorldSamples = std::variant<WorldArea, std::string>;

enum class WorldSelectionKind { Tiles, Corners, Locations, Area, Region };
struct SelectWorld {
    WorldSelectionKind kind;
    std::string name;
    WorldArea area;
    std::optional<assets::region::RegionId> region;
    std::optional<std::uint16_t> definition;
    std::vector<std::uint64_t> placementIds;
};

struct EditElevation {
    TerrainBrushOperation operation;
    WorldSamples samples;
    double strength = 1;
    std::optional<int> heightTicks;
    std::optional<TerrainDab> center;
    double radius = 1;
    TerrainFalloff falloff = TerrainFalloff::Linear;
    std::uint32_t seed = 0;
    int iterations = 1;
    int talusTicks = 2;
};

struct SculptTerrain {
    int sourcePlane = 0;
    TerrainBrush brush;
    std::vector<TerrainDab> dabs;
};

enum class SurfaceOperation { PaintUnderlay, PaintOverlay, ClearSurface, SetShape, RotateSurface, SetFlags };
struct EditSurface {
    SurfaceOperation operation;
    WorldSamples samples;
    int value = 0;
};

struct PlaceLocation {
    std::uint16_t definition;
    world::TerrainLayerPosition anchor;
    std::uint8_t shape = 10;
    std::uint8_t rotation = 0;
};

enum class PlacementOperation { Remove, Move, Rotate, Duplicate, Group, Ungroup };
struct EditPlacements {
    PlacementOperation operation;
    std::string selection;
    world::TerrainLayerPosition origin;
    world::TerrainLayerPosition destination;
    int turns = 0;
    std::string group;
};

struct ScatterLocations {
    WorldArea area;
    std::vector<std::uint16_t> definitions;
    std::uint32_t seed = 0;
    unsigned count = 1;
    unsigned spacing = 1;
    std::uint8_t shape = 10;
    std::optional<ScatterConstraints> constraints;
};

struct CopyPlane {
    assets::region::RegionId region;
    int source;
    int destination;
};

struct CreateRegion { assets::region::RegionId id; };
struct CopyRegion { assets::region::RegionId source, id; };
struct StagedRegion {
    StagedInput terrain;
    StagedInput locations;
};

struct ImportRegion {
    assets::region::RegionId id;
    // Standalone file recipes use both paths. Live commands carry both
    // immutable inputs together and never fall back to a path.
    std::filesystem::path terrain;
    std::filesystem::path locations;
    std::shared_ptr<const StagedRegion> staged;

    bool selfContained() const {
        return staged && terrain.empty() && locations.empty() &&
               staged->terrain.format == "terrain" && staged->locations.format == "locations";
    }
};

using WorldCommand = std::variant<SelectWorld, EditElevation, EditSurface, PlaceLocation, EditPlacements,
                                  ScatterLocations, CopyPlane, CreateRegion, CopyRegion, ImportRegion, TerrainProfile,
                                  GradeCorridor, StampHeightmap, SelectLayoutMask, PlaceAssembly, ReplaceLocations, SculptTerrain>;

}
