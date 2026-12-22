#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "command/Command.h"
#include "world/WorldSession.h"
#include "world/procedural/Contour.h"
#include "world/procedural/LayoutGeometry.h"
#include "world/procedural/ProceduralTerrain.h"

namespace eld::studio { struct EditorSession; }

namespace eld::elforge {

// Values here are local to the inspector. Resolve offsets and the source plane
// against the current area only when submitting a normal Forge command.
struct WorldContourForm {
    struct Point {
        float offset[2]; // In tiles from the southwest corner.
        int ticks = 30;
        double halfWidth = 1;
        bool operator==(const Point&) const = default;
    };
    std::vector<Point> points;
    int kind = 0;
    int collision = 0;
    int depthTicks = 0;
    double shoulder = 2;
    std::uint16_t overlay = 0;
    std::optional<std::uint16_t> underlay;
    bool grade = false;
    bool smooth = true;
    bool preserve = true;
    bool operator==(const WorldContourForm&) const = default;

    forge::GradeCorridor command(const forge::WorldArea& area) const {
        forge::GradeCorridor route{area};
        route.overlay = overlay;
        route.underlay = underlay;
        route.shoulder = shoulder;
        auto& fit = route.contour.emplace();
        fit.grade = grade;
        fit.kind = static_cast<forge::ContourKind>(kind);
        fit.collision = static_cast<forge::ContourCollision>(collision);
        fit.depthTicks = kind && grade ? depthTicks : 0;
        fit.preserveOverlay = preserve;
        fit.smooth = smooth;
        for (const auto& p : points) {
            if (!(p.offset[0] >= 0 && p.offset[0] < area.width &&
                  p.offset[1] >= 0 && p.offset[1] < area.height))
                throw std::invalid_argument("Contour leaves the area. Move or reset its points.");
            route.line.push_back({{area.x + double(p.offset[0]),area.y + double(p.offset[1])}, p.ticks});
            fit.widths.push_back(p.halfWidth);
        }
        return route;
    }
};

struct WorldProceduralForm {
    bool setBase = false;
    int baseTicks = 30;
    int deltaTicks = 4;
    int radii[2]{4, 4};
    int blend = 0;
    bool noise = false;
    forge::TerrainNoise variation{1, 16, 3, 2};

    forge::TerrainProfile profile(const forge::WorldArea& area) const {
        forge::layoutAreaSize(area);
        forge::TerrainProfile result{area};
        if (setBase) result.baseTicks = baseTicks;
        if (deltaTicks) {
            const forge::LayoutPoint center{area.x + (area.width - 1) * .5,
                                            area.y + (area.height - 1) * .5};
            result.features.push_back({center, double(radii[0]), double(radii[1]), deltaTicks});
        }
        if (noise) result.noise = variation;
        result.blendTiles = blend;
        return result;
    }

    // Shared path for grading, scatter bands and repeated assemblies.
    // Each control is an east/north offset and an absolute elevation in ticks.
    std::vector<std::array<int, 3>> path;
    forge::GradeCorridor grade;

    std::vector<forge::LayoutPoint> line(const forge::WorldArea& area, std::size_t minimum) const {
        forge::layoutAreaSize(area);
        std::vector<forge::LayoutPoint> points;
        for (const auto& p : path) {
            if (p[0] < 0 || p[0] >= area.width || p[1] < 0 || p[1] >= area.height)
                throw std::invalid_argument("Path leaves the current area. Adjust offsets or reset the path.");
            points.push_back({double(area.x + p[0]), double(area.y + p[1])});
        }
        forge::validateLayoutLine(points, minimum);
        return points;
    }

    forge::GradeCorridor corridor(const forge::WorldArea& area) const {
        auto result = grade;
        result.area = area;
        const auto points = line(area, 1);
        for (std::size_t i = 0; i < points.size(); ++i) {
            const int ticks = path[i][2];
            if (ticks < 0 || ticks > 1020)
                throw std::invalid_argument("Path heights must be in 0..1020 ticks.");
            result.line.push_back({points[i], ticks});
        }
        return result;
    }

    forge::ScatterLocations scatterOptions{.seed = 1, .constraints = forge::ScatterConstraints{}};
    bool nearPath = false;

    forge::ScatterLocations scatter(const forge::WorldArea& area) const {
        forge::layoutAreaSize(area);
        if (scatterOptions.definitions.empty() || scatterOptions.definitions.size() > 256)
            throw std::invalid_argument("Scatter needs 1..256 location definitions.");
        auto result = scatterOptions;
        result.area = area;
        if (nearPath) result.constraints->line = line(area, 2);
        return result;
    }

    forge::PlaceAssembly assemblyOptions;
    bool alongPath = false;
    std::uint8_t turns = 0;

    void capture(std::span<const forge::Placement> selected) {
        if (selected.empty() || selected.size() > 64)
            throw std::invalid_argument("Select 1..64 locations to capture.");
        const auto first = forge::WorldSession::anchor(selected.front());
        std::vector<forge::AssemblyPart> parts;
        for (const auto& placement : selected) {
            const auto at = forge::WorldSession::anchor(placement);
            const int x = at.x - first.x, y = at.y - first.y;
            if (x < -256 || x > 256 || y < -256 || y > 256)
                throw std::invalid_argument("Captured parts must be within 256 tiles of the first location.");
            parts.push_back({placement.spawn.definitionId, {x, y, at.sourcePlane - first.sourcePlane},
                             placement.spawn.shape, placement.spawn.rotation});
        }
        assemblyOptions.parts = std::move(parts);
    }

    forge::PlaceAssembly assembly(const forge::WorldArea& area) const {
        forge::layoutAreaSize(area);
        auto result = assemblyOptions;
        if (result.parts.empty() || result.parts.size() > 64)
            throw std::invalid_argument("An assembly needs 1..64 parts.");
        if (result.parts.size() == 1) result.name.clear();
        result.plane = area.plane;
        result.rotateFootprints = true;
        if (alongPath) result.line = line(area, 2);
        else result.anchors.push_back({{area.x, area.y, area.plane}, turns});
        return result;
    }

    int zeroTicks = 0;
    std::uint8_t threshold = 128;
    forge::LayoutMaskChannel channel = forge::LayoutMaskChannel::Alpha;
    bool overlay = false;
    int floor = 0;

    std::vector<forge::Command> raster(const forge::WorldArea& area, const graphics::RgbaImage& image,
                                       bool mask) const {
        forge::layoutAreaSize(area);
        if (image.width != unsigned(area.width) || image.height != unsigned(area.height))
            throw std::invalid_argument("PNG dimensions must match the current area.");
        if (!mask) {
            return {forge::WorldCommand{forge::importHeightmap(image, area.x, area.y, area.plane, zeroTicks)}};
        }
        auto selection = forge::importLayoutMask(image, area.x, area.y, area.plane, threshold,
                                                 "editor_layout_mask", channel);
        if (selection.bits.find('1') == std::string::npos)
            throw std::invalid_argument("No pixels meet the mask threshold.");
        const auto operation = overlay ? forge::SurfaceOperation::PaintOverlay
                                       : forge::SurfaceOperation::PaintUnderlay;
        forge::EditSurface paint{operation, selection.name, floor};
        return {forge::WorldCommand{std::move(selection)}, forge::WorldCommand{std::move(paint)}};
    }
};

class WorldProceduralTools {
public:
    std::vector<forge::Command> render(const forge::WorldArea& area, const forge::WorldSession& session,
                                       const studio::EditorSession& studio, bool enabled);

private:
    WorldProceduralForm form_;
    WorldContourForm contour_;
    struct Preview {
        WorldContourForm settings;
        std::array<int,5> bounds;
        forge::EditGeneration generation;
        forge::ContourPlan plan;
    };
    std::optional<Preview> preview_;
    int dragging_ = -1;
    int operation_ = 0;
    std::uint16_t definition_ = 0;
    forge::AssemblyPart part_{};
    std::array<char, 101> name_{};
    std::array<char, 1024> path_{};
    std::string error_;
};

}
