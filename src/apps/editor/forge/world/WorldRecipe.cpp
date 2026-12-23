#include "WorldRecipe.h"
#include "command/CommandCatalogue.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <type_traits>

#include <nlohmann/json.hpp>

#include "session/Validation.h"

namespace eld::forge::world_recipe {
namespace {

using Json = nlohmann::json;
using assets::region::RegionId;
using namespace std::string_view_literals;

constexpr std::array SelectionNames{"select_tiles"sv, "select_corners"sv, "select_locations"sv, "select_area"sv, "select_region"sv};
constexpr std::array BrushNames{"raise"sv, "lower"sv, "flatten"sv, "smooth"sv, "noise"sv, "erode"sv, "set_height"sv};
constexpr std::array SurfaceNames{"paint_underlay"sv, "paint_overlay"sv, "clear_surface"sv,
                                  "set_shape"sv, "rotate_surface"sv, "set_flags"sv};
constexpr std::array PlacementNames{"remove"sv, "move"sv, "rotate"sv, "duplicate"sv, "group"sv, "ungroup"sv};
constexpr std::array ContourNames{"path"sv, "river"sv};
constexpr std::array CollisionNames{"keep"sv, "center"sv, "all"sv, "clear"sv};
constexpr std::array FalloffNames{"constant"sv, "linear"sv, "smooth"sv};

[[noreturn]] void bad(const std::string& message)
{
    throw ForgeError(ErrorKind::Recipe, message);
}

void keys(const Json& value, std::initializer_list<std::string_view> allowed)
{
    if (!value.is_object()) bad("Expected an object in a world recipe");
    for (auto it = value.begin(); it != value.end(); ++it) {
        if (std::ranges::find(allowed, it.key()) == allowed.end()) bad("Unknown world recipe property " + it.key());
    }
}

template<class Number>
Number integer(const Json& node)
{
    if (!node.is_number_integer()) bad("Expected an integer in a world recipe");
    if (node.is_number_unsigned()) {
        const auto value = node.get<std::uint64_t>();
        if (value <= std::numeric_limits<Number>::max()) return static_cast<Number>(value);
    } else {
        const auto value = node.get<std::int64_t>();
        if (value >= std::numeric_limits<Number>::min() && value <= std::numeric_limits<Number>::max()) {
            return static_cast<Number>(value);
        }
    }
    bad("World recipe integer is outside its field width");
}

template<class Number>
Number number(const Json& node, const char* name, Number fallback)
{
    return node.contains(name) ? integer<Number>(node.at(name)) : fallback;
}

double real(const Json& node)
{
    if (!node.is_number()) bad("Expected a number in a world recipe");
    const auto value = node.get<double>();
    if (!std::isfinite(value)) bad("Expected a finite world recipe number");
    return value;
}

auto area(const Json& node, int fallbackPlane = 0)
{
    keys(node, {"x", "y", "width", "height", "plane"});
    return WorldArea{integer<int>(node.at("x")), integer<int>(node.at("y")),
                     integer<int>(node.at("width")), integer<int>(node.at("height")),
                     number(node, "plane", fallbackPlane)};
}

Json area(const WorldArea& item)
{
    return {{"x", item.x}, {"y", item.y}, {"width", item.width}, {"height", item.height}, {"plane", item.plane}};
}

auto point(const Json& node)
{
    if (!node.is_array() || node.size() != 3) bad("Expected [x, y, source_plane]");
    return world::TerrainLayerPosition{integer<int>(node.at(0)), integer<int>(node.at(1)), integer<int>(node.at(2))};
}

Json point(world::TerrainLayerPosition item)
{
    return {item.x, item.y, item.sourcePlane};
}

WorldSamples samples(const Json& node)
{
    if (node.contains("selection")) {
        if (node.contains("area") || node.contains("center") || node.contains("plane")) {
            bad("World command must choose one sampling method");
        }
        return node.at("selection").get<std::string>();
    }
    const auto plane = number(node, "plane", 0);
    if (node.contains("area")) {
        if (node.contains("center")) bad("World command must choose an area or a brush center");
        return area(node.at("area"), plane);
    }
    if (node.contains("center")) return WorldArea{.plane = plane};
    bad("World command needs an area, selection or brush center");
}

void writeSamples(Json& node, const WorldSamples& source)
{
    if (const auto* name = std::get_if<std::string>(&source)) node["selection"] = *name;
    else node["area"] = area(std::get<WorldArea>(source));
}

template<class N, std::size_t Size>
std::vector<N> list(const Json& node)
{
    if (!node.is_array() || node.size() > Size) bad("Invalid world recipe list");
    std::vector<N> result;
    result.reserve(node.size());
    for (const auto& entry : node) result.push_back(integer<N>(entry));
    return result;
}

template<class Enum, std::size_t Size>
std::optional<Enum> named(const std::array<std::string_view, Size>& names, std::string_view name)
{
    const auto found = std::ranges::find(names, name);
    if (found == names.end()) return std::nullopt;
    return static_cast<Enum>(found - names.begin());
}

template<class Enum, std::size_t Size>
std::string_view named(const std::array<std::string_view, Size>& names, Enum value)
{
    const auto index = static_cast<std::size_t>(value);
    if (index >= names.size()) bad("Invalid world command operation");
    return names[index];
}

Json bounded(const Json& value, std::string_view field, std::size_t maximum)
{
    const auto found = value.find(field);
    if (found == value.end()) return Json::array();
    if (!found->is_array() || found->size()>maximum) bad("Invalid or oversized world list "+std::string(field));
    return *found;
}

LayoutPoint layoutPoint(const Json& value)
{
    if (!value.is_array() || value.size()!=2) bad("Expected [east, north]");
    return {real(value[0]),real(value[1])};
}

std::array<int,3> triple(const Json& value)
{
    const auto p = point(value);
    return {p.x,p.y,p.sourcePlane};
}

ScatterConstraints scatterConstraints(const Json& value)
{
    keys(value,{"density","minimum","rotations","min_height_ticks","max_height_ticks","max_slope_ticks",
                "underlay","overlay","exclude","line","min_distance","max_distance","cluster_tiles","save_as"});
    ScatterConstraints result;
    if (value.contains("density")) result.density = real(value.at("density"));
    if (value.contains("minimum")) result.minimum = integer<unsigned>(value.at("minimum"));
    if (value.contains("rotations")) result.rotations = list<std::uint8_t,4>(value.at("rotations"));
    if (value.contains("min_height_ticks")) result.minHeightTicks = integer<int>(value.at("min_height_ticks"));
    if (value.contains("max_height_ticks")) result.maxHeightTicks = integer<int>(value.at("max_height_ticks"));
    if (value.contains("max_slope_ticks")) result.maxSlopeTicks = integer<int>(value.at("max_slope_ticks"));
    if (value.contains("underlay")) result.underlay = integer<std::uint16_t>(value.at("underlay"));
    if (value.contains("overlay")) result.overlay = integer<std::uint16_t>(value.at("overlay"));
    for (const auto& zone : bounded(value,"exclude",64)) result.exclude.push_back(area(zone));
    for (const auto& p : bounded(value,"line",64)) result.line.push_back(layoutPoint(p));
    if (value.contains("min_distance")) result.minDistance = real(value.at("min_distance"));
    if (value.contains("max_distance")) result.maxDistance = real(value.at("max_distance"));
    if (value.contains("cluster_tiles")) result.clusterTiles = integer<unsigned>(value.at("cluster_tiles"));
    result.saveAs = value.value("save_as","");
    return result;
}

Json scatterConstraints(const ScatterConstraints& value)
{
    auto output = Json::object();
    if (value.density) output["density"] = *value.density;
    if (value.minimum) output["minimum"] = *value.minimum;
    if (!value.rotations.empty()) output["rotations"] = value.rotations;
    if (value.minHeightTicks) output["min_height_ticks"] = *value.minHeightTicks;
    if (value.maxHeightTicks) output["max_height_ticks"] = *value.maxHeightTicks;
    if (value.maxSlopeTicks) output["max_slope_ticks"] = *value.maxSlopeTicks;
    if (value.underlay) output["underlay"] = *value.underlay;
    if (value.overlay) output["overlay"] = *value.overlay;
    for (const auto& zone : value.exclude) output["exclude"].push_back(area(zone));
    for (const auto& p : value.line) output["line"].push_back({p.x,p.y});
    if (value.minDistance) output["min_distance"] = value.minDistance;
    if (value.maxDistance) output["max_distance"] = value.maxDistance;
    if (value.clusterTiles) output["cluster_tiles"] = *value.clusterTiles;
    if (!value.saveAs.empty()) output["save_as"] = value.saveAs;
    return output;
}

} // namespace

WorldTarget readTarget(const Json& value)
{
    keys(value, {"type", "regions"});
    return {list<RegionId, 64>(value.at("regions"))};
}

Json writeTarget(const WorldTarget& target)
{
    return {{"type", "world"}, {"regions", target.regions}};
}

WorldCommand readCommand(const Json& value)
{
    const auto type = value.at("type").get<std::string>();
    CommandCatalogue::validateProperties("world", type, value);
    if (const auto kind = named<WorldSelectionKind>(SelectionNames, type)) {
        SelectWorld result{*kind, value.at("save_as").get<std::string>(), {.plane = number(value, "plane", 0)}};
        if (value.contains("ids")) {
            if (*kind != WorldSelectionKind::Locations || value.contains("area") || value.contains("definition") ||
                value.contains("plane") || value.contains("region")) bad("Expected an explicit location selection");
            result.placementIds = list<std::uint64_t, 65535>(value.at("ids"));
            if (result.placementIds.empty()) bad("Location identity selection requires at least one ID");
            return result;
        }
        if (*kind == WorldSelectionKind::Region) result.region = integer<RegionId>(value.at("region"));
        else result.area = area(value.at("area"), result.area.plane);
        if (value.contains("definition")) result.definition = integer<std::uint16_t>(value.at("definition"));
        return result;
    }
    if (type == "terrain_stroke") {
        SculptTerrain result;
        result.sourcePlane = integer<int>(value.at("plane"));

        const auto operation = named<TerrainBrushOperation>(
            BrushNames, value.at("operation").get<std::string>());

        if (!operation ||
            (*operation != TerrainBrushOperation::Raise &&
             *operation != TerrainBrushOperation::Lower &&
             *operation != TerrainBrushOperation::Flatten &&
             *operation != TerrainBrushOperation::Smooth)) {
            bad("Unsupported sculpting operation");
        }

        result.brush.operation = *operation;
        result.brush.radius = real(value.at("radius"));
        result.brush.strength = real(value.at("strength"));
        result.brush.constrainHeight =
            value.value("constrain_height", false);

        const auto falloff = named<TerrainFalloff>(
            FalloffNames, value.at("falloff").get<std::string>());

        if (!falloff) bad("Unknown terrain brush falloff");
        result.brush.falloff = *falloff;

        if (value.contains("height_ticks")) {
            result.brush.flattenTicks =
                integer<int>(value.at("height_ticks"));
        }

        const auto& dabs = value.at("dabs");

        if (!dabs.is_array() || dabs.empty() ||
            dabs.size() > 4096) {
            bad("Terrain stroke requires 1..4096 dabs");
        }

        result.dabs.reserve(dabs.size());

        for (const auto& dab : dabs) {
            const auto p = layoutPoint(dab);
            result.dabs.push_back({p.x, p.y});
        }

        return result;
    }

    if (const auto operation = named<TerrainBrushOperation>(BrushNames, type)) {
        EditElevation result{*operation, samples(value)};
        if (value.contains("strength")) result.strength = real(value.at("strength"));
        if (value.contains("height_ticks")) result.heightTicks = integer<int>(value.at("height_ticks"));
        if (value.contains("height")) {
            if (result.heightTicks) bad("Specify one target elevation");
            const auto ticks = 16 * real(value.at("height"));
            if (ticks < 0 || ticks > 1020) bad("World elevation is outside the native range");
            result.heightTicks = static_cast<int>(std::lround(ticks));
        }
        if (value.contains("center")) {
            const auto& p = value.at("center");
            if (!p.is_array() || p.size() != 2) bad("World brush center must contain two coordinates");
            result.center = TerrainDab{real(p[0]), real(p[1])};
        }
        if (value.contains("radius")) result.radius = real(value.at("radius"));
        if (value.contains("falloff")) {
            const auto falloff = named<TerrainFalloff>(FalloffNames, value.at("falloff").get<std::string>());
            if (!falloff) bad("Unknown terrain brush falloff");
            result.falloff = *falloff;
        }
        result.seed = number(value, "seed", std::uint32_t{0});
        result.iterations = number(value, "iterations", 1);
        result.talusTicks = number(value, "talus_ticks", 2);
        return result;
    }
    if (const auto operation = named<SurfaceOperation>(SurfaceNames, type)) {
        return EditSurface{*operation, samples(value), number(value, "value", 0)};
    }
    if (type == "place") {
        return PlaceLocation{integer<std::uint16_t>(value.at("definition")), point(value.at("anchor")),
                             number(value, "shape", std::uint8_t{10}), number(value, "rotation", std::uint8_t{0})};
    }
    if (const auto operation = named<PlacementOperation>(PlacementNames, type)) {
        EditPlacements result{*operation, value.at("selection").get<std::string>()};
        if (*operation != PlacementOperation::Remove && *operation != PlacementOperation::Ungroup) {
            result.origin = point(value.at("origin"));
        }
        result.destination = value.contains("destination") ? point(value.at("destination")) : result.origin;
        result.turns = number(value, "turns", 0);
        if (*operation == PlacementOperation::Group) result.group = value.at("group").get<std::string>();
        return result;
    }
    if (type == "scatter") {
        ScatterLocations result{area(value.at("area")), list<std::uint16_t, 4096>(value.at("definitions")),
            number(value, "seed", std::uint32_t{0}), number(value, "count", 1u), number(value, "spacing", 1u),
            number(value, "shape", std::uint8_t{10})};
        if (value.contains("constraints")) {
            result.constraints = scatterConstraints(value.at("constraints"));
            if (result.constraints->density && value.contains("count")) bad("Choose scatter count or density");
        }
        return result;
    }
    if (type == "terrain_profile") {
        TerrainProfile result{area(value.at("area"))};
        if (value.contains("base_ticks")) result.baseTicks = integer<int>(value.at("base_ticks"));
        if (value.contains("blend_tiles")) result.blendTiles = real(value.at("blend_tiles"));
        for (const auto& feature : bounded(value,"features",64)) {
            keys(feature,{"center","radii","delta_ticks"});
            const auto radii = layoutPoint(feature.at("radii"));
            result.features.push_back({layoutPoint(feature.at("center")),radii.x,radii.y,integer<int>(feature.at("delta_ticks"))});
        }
        if (const auto noise = value.find("noise"); noise != value.end()) {
            keys(*noise,{"seed","wavelength","amplitude_ticks","octaves"});
            result.noise = TerrainNoise{number(*noise,"seed",0u),number(*noise,"wavelength",16u),
                integer<unsigned>(noise->at("amplitude_ticks")),number(*noise,"octaves",1u)};
        }
        return result;
    }
    if (type == "grade_corridor") {
        GradeCorridor result{area(value.at("area"))};
        for (const auto& p : bounded(value,"line",64)) {
            if (!p.is_array() || p.size()!=3) bad("Grade controls must be [east, north, height_ticks]");
            result.line.push_back({{real(p[0]),real(p[1])},integer<int>(p[2])});
        }
        if (value.contains("half_width")) result.halfWidth = real(value.at("half_width"));
        if (value.contains("shoulder")) result.shoulder = real(value.at("shoulder"));
        if (value.contains("underlay")) result.underlay = integer<std::uint16_t>(value.at("underlay"));
        if (value.contains("overlay")) result.overlay = integer<std::uint16_t>(value.at("overlay"));
        if (value.contains("solid")) result.solid = value.at("solid").get<bool>();
        if (const auto it = value.find("contour"); it != value.end()) {
            keys(*it, {"kind","collision","widths","depth_ticks","smooth","grade","preserve_overlay"});
            if (result.solid) bad("Choose contour.collision instead of solid on fitted corridors");
            if (!result.overlay) bad("A fitted corridor requires an overlay floor ID");
            const auto kind = named<ContourKind>(ContourNames, it->value("kind","path"));
            if (!kind) bad("Contour kind must be path or river");
            const auto policy = named<ContourCollision>(CollisionNames, it->value("collision",
                *kind == ContourKind::River ? "center" : "keep"));
            if (!policy) bad("Contour collision must be keep, center, all or clear");
            auto& fit = result.contour.emplace();
            fit.kind = *kind;
            fit.collision = *policy;
            fit.depthTicks = number(*it,"depth_ticks",0);
            fit.smooth = it->value("smooth",true);
            fit.grade = it->value("grade",true);
            fit.preserveOverlay = it->value("preserve_overlay",true);
            for (const auto& radius : bounded(*it,"widths",64)) fit.widths.push_back(real(radius));
            if (!fit.widths.empty() && fit.widths.size() != result.line.size())
                bad("Contour widths must match the control point count");
        }
        return result;
    }
    if (type == "stamp_heightmap") {
        return StampHeightmap{area(value.at("area")),number(value,"zero_ticks",0),value.at("samples").get<std::string>()};
    }
    if (type == "select_layout_mask") {
        return SelectLayoutMask{area(value.at("area")),value.at("save_as").get<std::string>(),value.at("bits").get<std::string>()};
    }
    if (type == "place_assembly") {
        PlaceAssembly result;
        for (const auto& part : bounded(value,"parts",64)) {
            keys(part,{"definition","offset","shape","rotation"});
            result.parts.push_back({integer<std::uint16_t>(part.at("definition")),triple(part.at("offset")),
                number(part,"shape",std::uint8_t{10}),number(part,"rotation",std::uint8_t{0})});
        }
        for (const auto& anchor : bounded(value,"anchors",4096)) {
            keys(anchor,{"position","turns"});
            result.anchors.push_back({triple(anchor.at("position")),number(anchor,"turns",std::uint8_t{0})});
        }
        for (const auto& p : bounded(value,"line",64)) result.line.push_back(layoutPoint(p));
        if (value.contains("spacing")) result.spacing = real(value.at("spacing"));
        result.plane = number(value,"plane",0);
        result.followPath = value.value("follow_path",false);
        result.rotateFootprints = value.value("rotate_footprints",false);
        result.name = value.value("name","");
        result.saveAs = value.value("save_as","");
        return result;
    }
    if (type == "replace_locations") {
        return ReplaceLocations{value.at("selection").get<std::string>(),integer<std::uint16_t>(value.at("definition"))};
    }
    if (type == "copy_plane") {
        return CopyPlane{integer<RegionId>(value.at("region")), integer<int>(value.at("source")),
                         integer<int>(value.at("destination"))};
    }
    if (type == "create_region") {
        return CreateRegion{integer<RegionId>(value.at("id"))};
    }
    if (type == "copy_region") {
        return CopyRegion{integer<RegionId>(value.at("source")), integer<RegionId>(value.at("id"))};
    }
    if (type == "import_region") {
        const auto id = integer<RegionId>(value.at("id"));
        const auto& terrain = value.at("terrain");
        const auto& locations = value.at("locations");
        if (terrain.is_object() && locations.is_object()) {
            ImportRegion result{id, {}, {}, std::make_shared<const StagedRegion>(
                StagedInput::read(terrain), StagedInput::read(locations))};
            if (!result.selfContained()) bad("Expected staged terrain then locations for this region");
            return result;
        }
        if (!terrain.is_string() || !locations.is_string() ||
            terrain.get_ref<const std::string&>().empty() || locations.get_ref<const std::string&>().empty())
            bad("Region import requires two staged inputs or two file paths");
        return ImportRegion{id, terrain.get<std::string>(), locations.get<std::string>(), {}};
    }
    bad("Unknown world command " + type);
}

Json writeCommand(const WorldCommand& command)
{
    return std::visit([](const auto& item) -> Json {
        using Type = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<Type, SelectWorld>) {
            Json result{{"type", named(SelectionNames, item.kind)}, {"save_as", item.name}};
            if (!item.placementIds.empty()) {
                result["ids"] = item.placementIds;
                return result;
            }
            if (item.kind == WorldSelectionKind::Region) {
                if (!item.region) bad("Region selection requires an ID");
                result["region"] = *item.region;
                result["plane"] = item.area.plane;
            } else {
                result["area"] = area(item.area);
            }
            if (item.definition) result["definition"] = *item.definition;
            return result;
        } else if constexpr (std::is_same_v<Type, SculptTerrain>) {
            Json result{
                {"type", "terrain_stroke"},
                {"plane", item.sourcePlane},
                {"operation", named(BrushNames, item.brush.operation)},
                {"radius", item.brush.radius},
                {"strength", item.brush.strength},
                {"falloff", named(FalloffNames, item.brush.falloff)},
                {"constrain_height", item.brush.constrainHeight},
                {"dabs", Json::array()}
            };

            if (item.brush.flattenTicks) {
                result["height_ticks"] = *item.brush.flattenTicks;
            }

            for (const auto& dab : item.dabs) {
                result["dabs"].push_back({dab.x, dab.y});
            }

            return result;
        } else if constexpr (std::is_same_v<Type, EditElevation>) {
            Json result{{"type", named(BrushNames, item.operation)}, {"strength", item.strength}};
            if (item.center) {
                result["center"] = {item.center->x, item.center->y};
                result["plane"] = std::get<WorldArea>(item.samples).plane;
                result["radius"] = item.radius;
                result["falloff"] = named(FalloffNames, item.falloff);
            } else {
                writeSamples(result, item.samples);
            }
            if (item.heightTicks) result["height_ticks"] = *item.heightTicks;
            if (item.seed) result["seed"] = item.seed;
            if (item.iterations != 1) result["iterations"] = item.iterations;
            if (item.talusTicks != 2) result["talus_ticks"] = item.talusTicks;
            return result;
        } else if constexpr (std::is_same_v<Type, EditSurface>) {
            Json result{{"type", named(SurfaceNames, item.operation)}, {"value", item.value}};
            writeSamples(result, item.samples);
            return result;
        } else if constexpr (std::is_same_v<Type, PlaceLocation>) {
            return {{"type", "place"}, {"definition", item.definition}, {"anchor", point(item.anchor)},
                    {"shape", item.shape}, {"rotation", item.rotation}};
        } else if constexpr (std::is_same_v<Type, EditPlacements>) {
            Json result{{"type", named(PlacementNames, item.operation)}, {"selection", item.selection}};
            if (item.operation != PlacementOperation::Remove && item.operation != PlacementOperation::Ungroup) {
                result["origin"] = point(item.origin);
                result["destination"] = point(item.destination);
                result["turns"] = item.turns;
            }
            if (item.operation == PlacementOperation::Group) result["group"] = item.group;
            return result;
        } else if constexpr (std::is_same_v<Type, ScatterLocations>) {
            Json result{{"type","scatter"},{"area",area(item.area)},{"definitions",item.definitions},
                {"seed",item.seed},{"spacing",item.spacing},{"shape",item.shape}};
            if (!item.constraints || !item.constraints->density) result["count"] = item.count;
            if (item.constraints) result["constraints"] = scatterConstraints(*item.constraints);
            return result;
        } else if constexpr (std::is_same_v<Type, TerrainProfile>) {
            Json result{{"type","terrain_profile"},{"area",area(item.area)}};
            if (item.baseTicks) result["base_ticks"] = *item.baseTicks;
            if (item.blendTiles) result["blend_tiles"] = item.blendTiles;
            for (const auto& f : item.features) result["features"].push_back({
                {"center",{f.center.x,f.center.y}},{"radii",{f.eastRadius,f.northRadius}},{"delta_ticks",f.deltaTicks}});
            if (item.noise) {
                const auto& n = *item.noise;
                result["noise"] = {{"seed",n.seed},{"wavelength",n.wavelength},{"amplitude_ticks",n.amplitudeTicks},{"octaves",n.octaves}};
            }
            return result;
        } else if constexpr (std::is_same_v<Type, GradeCorridor>) {
            Json result{{"type","grade_corridor"},{"area",area(item.area)},{"line",Json::array()},
                        {"half_width",item.halfWidth},{"shoulder",item.shoulder}};
            for (const auto& p : item.line) result["line"].push_back({p.center.x,p.center.y,p.heightTicks});
            if (item.underlay) result["underlay"] = *item.underlay;
            if (item.overlay) result["overlay"] = *item.overlay;
            if (item.solid) result["solid"] = *item.solid;
            if (item.contour) {
                const auto& fit = *item.contour;
                result["contour"] = {{"kind",named(ContourNames,fit.kind)},
                    {"collision",named(CollisionNames,fit.collision)},{"depth_ticks",fit.depthTicks},
                    {"smooth",fit.smooth},{"grade",fit.grade},{"preserve_overlay",fit.preserveOverlay}};
                if (!fit.widths.empty()) result["contour"]["widths"] = fit.widths;
            }
            return result;
        } else if constexpr (std::is_same_v<Type, StampHeightmap>) {
            return {{"type","stamp_heightmap"},{"area",area(item.area)},{"zero_ticks",item.zeroTicks},{"samples",item.samples}};
        } else if constexpr (std::is_same_v<Type, SelectLayoutMask>) {
            return {{"type","select_layout_mask"},{"area",area(item.area)},{"save_as",item.name},{"bits",item.bits}};
        } else if constexpr (std::is_same_v<Type, PlaceAssembly>) {
            Json result{{"type","place_assembly"},{"parts",Json::array()}};
            for (const auto& p : item.parts) result["parts"].push_back({
                {"definition",p.definition},{"offset",p.offset},{"shape",p.shape},{"rotation",p.rotation}});
            for (const auto& anchor : item.anchors) result["anchors"].push_back({{"position",anchor.position},{"turns",anchor.turns}});
            for (const auto& point : item.line) result["line"].push_back({point.x,point.y});
            if (!item.line.empty()) {
                result["spacing"] = item.spacing;
                result["plane"] = item.plane;
                result["follow_path"] = item.followPath;
            }
            if (item.rotateFootprints) result["rotate_footprints"] = true;
            if (!item.name.empty()) result["name"] = item.name;
            if (!item.saveAs.empty()) result["save_as"] = item.saveAs;
            return result;
        } else if constexpr (std::is_same_v<Type, ReplaceLocations>) {
            return {{"type","replace_locations"},{"selection",item.selection},{"definition",item.definition}};
        } else if constexpr (std::is_same_v<Type, CopyPlane>) {
            return {{"type", "copy_plane"}, {"region", item.region}, {"source", item.source}, {"destination", item.destination}};
        } else if constexpr (std::is_same_v<Type, CreateRegion>) {
            return {{"type", "create_region"}, {"id", item.id}};
        } else if constexpr (std::is_same_v<Type, CopyRegion>) {
            return {{"type", "copy_region"}, {"source", item.source}, {"id", item.id}};
        } else {
            if (item.staged) {
                if (!item.selfContained()) bad("Invalid staged region input pair");
                return {{"type", "import_region"}, {"id", item.id}, {"terrain", item.staged->terrain.describe()},
                        {"locations", item.staged->locations.describe()}};
            }
            return {{"type", "import_region"}, {"id", item.id}, {"terrain", item.terrain.generic_string()},
                    {"locations", item.locations.generic_string()}};
        }
    }, command);
}

}
