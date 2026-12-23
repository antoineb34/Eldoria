#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace eld::forge {

struct WorldArea {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int plane = 0;
};

struct LayoutPoint {
    double x = 0;
    double y = 0;
};

struct ElevationFeature {
    LayoutPoint center;
    double eastRadius = 1;
    double northRadius = 1;
    int deltaTicks = 0;
};

struct TerrainNoise {
    std::uint32_t seed = 0;
    unsigned wavelength = 16;
    unsigned amplitudeTicks = 0;
    unsigned octaves = 1;
};

struct TerrainProfile {
    WorldArea area;
    std::optional<int> baseTicks;
    std::vector<ElevationFeature> features;
    std::optional<TerrainNoise> noise;
    double blendTiles = 0;
};

struct GradePoint {
    LayoutPoint center;
    int heightTicks;
};

// Opt in to fitting native overlay triangles along a winding route. An
// omitted contour keeps the original whole-tile grade_corridor semantics.
enum class ContourKind { Path, River };
enum class ContourCollision { Keep, Center, All, Clear };
struct CorridorContour {
    ContourKind kind = ContourKind::Path;
    ContourCollision collision = ContourCollision::Keep;
    std::vector<double> widths; // Half widths in tiles, one per control.
    int depthTicks = 0;
    bool smooth = true;
    bool grade = true;
    bool preserveOverlay = true;
};

struct GradeCorridor {
    WorldArea area;
    std::vector<GradePoint> line;
    double halfWidth = 1;
    double shoulder = 0;
    std::optional<std::uint16_t> underlay;
    std::optional<std::uint16_t> overlay;
    std::optional<bool> solid;
    std::optional<CorridorContour> contour;
};

struct StampHeightmap {
    WorldArea area;
    int zeroTicks = 0;
    // Two hex digits per sample, in north-up row order. '..' leaves a sample unchanged.
    std::string samples;
};

struct SelectLayoutMask {
    WorldArea area;
    std::string name;
    // One bit per tile or southwest corner, in north-up row order.
    std::string bits;
};

struct ScatterConstraints {
    std::optional<double> density;
    std::optional<unsigned> minimum;
    std::vector<std::uint8_t> rotations;
    std::optional<int> minHeightTicks;
    std::optional<int> maxHeightTicks;
    std::optional<int> maxSlopeTicks;
    std::optional<std::uint16_t> underlay;
    std::optional<std::uint16_t> overlay;
    std::vector<WorldArea> exclude;
    std::vector<LayoutPoint> line;
    double minDistance = 0;
    double maxDistance = 0;
    std::optional<unsigned> clusterTiles;
    std::string saveAs;
};

struct AssemblyPart {
    std::uint16_t definition;
    std::array<int,3> offset{};
    std::uint8_t shape = 10;
    std::uint8_t rotation = 0;
};

struct AssemblyAnchor {
    std::array<int,3> position{};
    std::uint8_t turns = 0;
};

struct PlaceAssembly {
    std::vector<AssemblyPart> parts;
    std::vector<AssemblyAnchor> anchors;
    std::vector<LayoutPoint> line;
    int plane = 0;
    double spacing = 1;
    bool followPath = false;
    // Omitted by older recipes, which rotated the anchor tile alone.
    bool rotateFootprints = false;
    std::string name;
    std::string saveAs;
};

struct ReplaceLocations {
    std::string selection;
    std::uint16_t definition;
};

}
