#include "WorldRecipe.h"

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
    if (const auto kind = named<WorldSelectionKind>(SelectionNames, type)) {
        keys(value, {"type", "area", "region", "plane", "save_as", "definition", "ids"});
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
    if (const auto operation = named<TerrainBrushOperation>(BrushNames, type)) {
        keys(value, {"type", "area", "plane", "selection", "center", "strength", "height", "height_ticks",
                     "radius", "falloff", "seed", "iterations", "talus_ticks"});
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
        keys(value, {"type", "area", "plane", "selection", "value"});
        return EditSurface{*operation, samples(value), number(value, "value", 0)};
    }
    if (type == "place") {
        keys(value, {"type", "definition", "anchor", "shape", "rotation"});
        return PlaceLocation{integer<std::uint16_t>(value.at("definition")), point(value.at("anchor")),
                             number(value, "shape", std::uint8_t{10}), number(value, "rotation", std::uint8_t{0})};
    }
    if (const auto operation = named<PlacementOperation>(PlacementNames, type)) {
        keys(value, {"type", "selection", "origin", "destination", "turns", "group"});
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
        keys(value, {"type", "area", "definitions", "seed", "count", "spacing", "shape"});
        return ScatterLocations{area(value.at("area")), list<std::uint16_t, 4096>(value.at("definitions")),
            number(value, "seed", std::uint32_t{0}), number(value, "count", 1u), number(value, "spacing", 1u),
            number(value, "shape", std::uint8_t{10})};
    }
    if (type == "copy_plane") {
        keys(value, {"type", "region", "source", "destination"});
        return CopyPlane{integer<RegionId>(value.at("region")), integer<int>(value.at("source")),
                         integer<int>(value.at("destination"))};
    }
    if (type == "create_region") {
        keys(value, {"type", "id"});
        return CreateRegion{integer<RegionId>(value.at("id"))};
    }
    if (type == "copy_region") {
        keys(value, {"type", "source", "id"});
        return CopyRegion{integer<RegionId>(value.at("source")), integer<RegionId>(value.at("id"))};
    }
    if (type == "import_region") {
        keys(value, {"type", "id", "terrain", "locations"});
        return ImportRegion{integer<RegionId>(value.at("id")), value.at("terrain").get<std::string>(),
                            value.at("locations").get<std::string>()};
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
            return {{"type", "scatter"}, {"area", area(item.area)}, {"definitions", item.definitions}, {"seed", item.seed},
                    {"count", item.count}, {"spacing", item.spacing}, {"shape", item.shape}};
        } else if constexpr (std::is_same_v<Type, CopyPlane>) {
            return {{"type", "copy_plane"}, {"region", item.region}, {"source", item.source}, {"destination", item.destination}};
        } else if constexpr (std::is_same_v<Type, CreateRegion>) {
            return {{"type", "create_region"}, {"id", item.id}};
        } else if constexpr (std::is_same_v<Type, CopyRegion>) {
            return {{"type", "copy_region"}, {"source", item.source}, {"id", item.id}};
        } else {
            return {{"type", "import_region"}, {"id", item.id}, {"terrain", item.terrain.generic_string()},
                    {"locations", item.locations.generic_string()}};
        }
    }, command);
}

}
