#include "command/CommandReader.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <set>
#include <string>

#include <nlohmann/json.hpp>
#include "session/Validation.h"

namespace eld::forge {
namespace {

using Json = nlohmann::json;
using assets::image::SpriteArchive;
using graphics::Rgba;
constexpr std::size_t MaxRecipeBytes = 32 * 1024 * 1024;
constexpr std::size_t MaxCommands = 4096;

[[noreturn]] void bad(const std::string& message) { throw ForgeError(ErrorKind::Recipe, message); }

void keys(const Json& value, std::initializer_list<std::string_view> allowed) {
    if (!value.is_object()) bad("Expected a JSON object");
    for (auto it = value.begin(); it != value.end(); ++it) {
        if (std::ranges::find(allowed, it.key()) == allowed.end()) bad("Unknown recipe property: " + it.key());
    }
}

template<class T>
T number(const Json& value) {
    if (value.is_number_unsigned()) {
        const auto n = value.get<std::uint64_t>();
        if (n <= static_cast<std::uint64_t>(std::numeric_limits<T>::max())) return static_cast<T>(n);
    } else if (value.is_number_integer()) {
        const auto n = value.get<std::int64_t>();
        if (n >= std::numeric_limits<T>::min() && n <= std::numeric_limits<T>::max()) return static_cast<T>(n);
    }
    bad("Recipe integer is outside its native range");
}

double real(const Json& value) {
    if (!value.is_number()) bad("Expected a numeric adjustment");
    const auto n = value.get<double>();
    if (!std::isfinite(n)) bad("Numeric adjustment must be finite");
    return n;
}

std::string text(const Json& value) {
    auto s = value.get<std::string>();
    if (s.empty() || s.size() > 4096 || s.find('\0') != std::string::npos) bad("Invalid recipe string");
    return s;
}

void array(const Json& value, std::size_t size) {
    if (!value.is_array() || value.size() != size) bad("Recipe array has the wrong length");
}

Point point(const Json& value) {
    array(value, 2);
    return {number<std::uint32_t>(value[0]), number<std::uint32_t>(value[1])};
}

Rectangle rectangle(const Json& value) {
    array(value, 4);
    return {{number<std::uint32_t>(value[0]), number<std::uint32_t>(value[1])},
            number<std::uint32_t>(value[2]), number<std::uint32_t>(value[3])};
}

Rgba colour(const Json& value) {
    array(value, 4);
    return {number<std::uint8_t>(value[0]), number<std::uint8_t>(value[1]),
            number<std::uint8_t>(value[2]), number<std::uint8_t>(value[3])};
}

SpriteArchive category(const Json& value) {
    const auto name = text(value);
    if (name == "media") return SpriteArchive::Media;
    if (name == "title") return SpriteArchive::Title;
    bad("Sprite archive must be media or title");
}

ImageDestination destination(const Json& value) {
    const auto type = text(value.at("type"));
    if (type == "texture") {
        keys(value, {"type"});
        return NewTexture{};
    }
    if (type == "sprite") {
        keys(value, {"type", "archive", "name"});
        return NewSprite{category(value.at("archive")), text(value.at("name"))};
    }
    bad("Unknown native image destination");
}

ImageTarget target(const Json& value) {
    const auto type = text(value.at("type"));
    if (type == "texture") {
        keys(value, {"type", "id"});
        return TextureTarget{number<assets::image::TextureId>(value.at("id"))};
    }
    if (type == "sprite") {
        keys(value, {"type", "archive", "member", "frame"});
        return SpriteTarget{category(value.at("archive")), number<std::uint16_t>(value.at("member")),
                            value.contains("frame") ? number<std::uint16_t>(value.at("frame")) : std::uint16_t{0}};
    }
    if (type == "title") {
        keys(value, {"type"});
        return TitleBackground{};
    }
    if (type == "new") {
        keys(value, {"type", "width", "height", "fill", "destination"});
        return BlankImage{number<std::uint32_t>(value.at("width")), number<std::uint32_t>(value.at("height")),
                          value.contains("fill") ? colour(value.at("fill")) : Rgba{},
                          value.contains("destination") ? destination(value.at("destination")) : ImageDestination{}};
    }
    if (type == "import") {
        keys(value, {"type", "file", "destination"});
        return ImportedImage{text(value.at("file")),
                             value.contains("destination") ? destination(value.at("destination")) : ImageDestination{}};
    }
    bad("Unknown image target");
}

SelectionShape shape(const Json& value, const std::string& type) {
    if (type == "select_all") {
        keys(value, {"type", "save_as"});
        return EntireImage{};
    }
    if (type == "select_rectangle" || type == "select_ellipse") {
        keys(value, {"type", "save_as", "bounds"});
        const auto bounds = rectangle(value.at("bounds"));
        return type == "select_rectangle" ? SelectionShape{bounds} : SelectionShape{Ellipse{bounds}};
    }
    if (type == "select_polygon") {
        keys(value, {"type", "save_as", "points"});
        const auto& points = value.at("points");
        if (!points.is_array() || points.size() > 4096) bad("Invalid polygon vertex array");
        Polygon polygon;
        for (const auto& vertex : points) polygon.points.push_back(point(vertex));
        return polygon;
    }
    if (type == "select_colour" || type == "select_range") {
        keys(value, {"type", "save_as", "colour", "tolerance"});
        const auto rgba = colour(value.at("colour"));
        if (type == "select_colour") {
            if (value.contains("tolerance")) bad("Exact colour selection does not take tolerance");
            return MatchingColour{rgba};
        }
        return ColourRange{rgba, number<std::uint8_t>(value.at("tolerance"))};
    }
    if (type == "select_connected") {
        keys(value, {"type", "save_as", "seed", "tolerance"});
        return ConnectedRegion{point(value.at("seed")), number<std::uint8_t>(value.at("tolerance"))};
    }
    if (type == "select_mask") {
        keys(value, {"type", "save_as", "width", "height", "bits"});
        BitmapMask result{number<std::uint32_t>(value.at("width")), number<std::uint32_t>(value.at("height")), {}};
        const auto& bits = value.at("bits");
        if (!bits.is_string()) bad("Mask bits must be a string");
        const auto& encoded = bits.get_ref<const std::string&>();
        if (std::uint64_t{result.width} * result.height != encoded.size()) bad("Mask size disagrees with dimensions");
        for (char bit : encoded) {
            if (bit != '0' && bit != '1') bad("Mask string must contain only zero and one");
            result.pixels.push_back(bit == '1');
        }
        return result;
    }
    bad("Unknown selection command: " + type);
}

ImageOperation operation(const Json& value, const std::string& type) {
    const auto selection = [&] { return value.contains("selection") ? text(value.at("selection")) : "all"; };
    if (type == "fill") {
        keys(value, {"type", "selection", "colour"});
        return Fill{selection(), colour(value.at("colour"))};
    }
    if (type == "replace_colour") {
        keys(value, {"type", "selection", "from", "to", "tolerance"});
        return ReplaceColour{selection(), colour(value.at("from")), colour(value.at("to")),
                             value.contains("tolerance") ? number<std::uint8_t>(value.at("tolerance")) : std::uint8_t{0}};
    }
    if (type == "hue_shift") {
        keys(value, {"type", "selection", "degrees"});
        return HueShift{selection(), real(value.at("degrees"))};
    }
    if (type == "saturation" || type == "brightness" || type == "contrast") {
        keys(value, {"type", "selection", "amount"});
        const auto adjustment = real(value.at("amount"));
        if (type == "saturation") return Saturation{selection(), adjustment};
        if (type == "brightness") return Brightness{selection(), adjustment};
        return Contrast{selection(), adjustment};
    }
    if (type == "crop") {
        keys(value, {"type", "bounds"});
        return Crop{rectangle(value.at("bounds"))};
    }
    if (type == "resize") {
        keys(value, {"type", "width", "height", "filter"});
        const auto name = value.value("filter", std::string("nearest"));
        if (name != "nearest" && name != "bilinear") bad("Unknown resize filter");
        return Resize{number<std::uint32_t>(value.at("width")), number<std::uint32_t>(value.at("height")),
                      name == "nearest" ? ResizeFilter::Nearest : ResizeFilter::Bilinear};
    }
    if (type == "rotate") {
        keys(value, {"type", "quarter_turns"});
        return Rotate{number<int>(value.at("quarter_turns"))};
    }
    if (type == "flip_horizontal" || type == "flip_vertical" || type == "duplicate_frame") {
        keys(value, {"type"});
        if (type == "flip_horizontal") return FlipHorizontal{};
        if (type == "flip_vertical") return FlipVertical{};
        return DuplicateFrame{};
    }
    if (type == "blit" || type == "replace_image") {
        if (type == "blit") keys(value, {"type", "origin", "width", "height", "pixels"});
        else keys(value, {"type", "width", "height", "pixels"});
        const auto width = number<std::uint32_t>(value.at("width"));
        const auto height = number<std::uint32_t>(value.at("height"));
        const auto& pixels = value.at("pixels");
        if (!pixels.is_array() || std::uint64_t{width} * height != pixels.size()) bad("Invalid blit raster");
        auto image = blankImage(width, height);
        for (std::size_t i = 0; i < pixels.size(); ++i) image.pixels[i] = colour(pixels[i]);
        if (type == "blit") return Blit{std::move(image), point(value.at("origin"))};
        return ReplaceRaster{std::move(image)};
    }
    if (type == "apply_mask") {
        keys(value, {"type", "selection"});
        return ApplyMask{text(value.at("selection"))};
    }
    if (type == "reorder_frames") {
        keys(value, {"type", "order"});
        const auto& order = value.at("order");
        if (!order.is_array() || order.size() > 65536) bad("Invalid frame permutation");
        ReorderFrames result;
        for (const auto& i : order) result.order.push_back(number<std::uint16_t>(i));
        return result;
    }
    bad("Unknown image command: " + type);
}

ModelTarget modelTarget(const Json& value, const std::string& type) {
    if (type == "model.new") {
        keys(value, {"type"});
        return NewModel{};
    }
    if (type == "model.cache") {
        keys(value, {"type", "id"});
        return CachedModel{number<std::uint16_t>(value.at("id"))};
    }
    if (type == "model.import") {
        keys(value, {"type", "file"});
        return ImportedModel{text(value.at("file"))};
    }
    bad("Unknown model target: " + type);
}

math::Vec3 vector3(const Json& value) {
    array(value, 3);
    const auto component = [](const Json& entry) {
        const auto scalar = real(entry);
        if (std::abs(scalar) > std::numeric_limits<float>::max()) bad("Model parameter is outside float range");
        return static_cast<float>(scalar);
    };
    return {component(value[0]), component(value[1]), component(value[2])};
}

ModelElement elementType(const Json& value) {
    const auto type = text(value);
    if (type == "vertex") return ModelElement::Vertex;
    if (type == "edge") return ModelElement::Edge;
    if (type == "face") return ModelElement::Face;
    bad("Unknown model element type");
}

ModelAction modelAction(const Json& value, const std::string& type) {
    namespace c = model_command;
    const auto ref = [&](const char* key) { return text(value.at(key)); };
    const auto vec = [&](const char* key) { return vector3(value.at(key)); };
    const auto optVec = [&](const char* key) { return value.contains(key) ? vec(key) : math::Vec3{}; };
    const auto scalar = [&](const char* key) {
        const double v = real(value.at(key));
        if (std::abs(v) > std::numeric_limits<float>::max()) bad("Model parameter is outside float range");
        return static_cast<float>(v);
    };
    if (type.starts_with("model.primitive.")) {
        keys(value, {"type", "save_as", "size", "position", "segments", "rings", "tube_radius"});
        constexpr std::array names{"cube", "plane", "sphere", "cylinder", "cone", "torus"};
        const auto name = std::string_view(type).substr(std::string_view("model.primitive.").size());
        const auto shape = std::ranges::find(names, name);
        if (shape == names.end()) bad("Unknown model primitive: " + std::string(name));
        CreatePrimitive primitive;
        primitive.shape = static_cast<PrimitiveShape>(shape - names.begin());
        if (value.contains("size")) primitive.size = vec("size");
        if (value.contains("segments")) primitive.segments = number<std::uint16_t>(value.at("segments"));
        if (value.contains("rings")) primitive.rings = number<std::uint16_t>(value.at("rings"));
        if (value.contains("tube_radius")) primitive.tubeRadius = scalar("tube_radius");
        primitive.position = optVec("position");
        return primitive;
    }
    if (type == "model.select.elements") {
        keys(value, {"type", "save_as", "mesh", "element", "ids"});
        c::SelectElements selection{ref("mesh"), elementType(value.at("element")), {}};
        const auto& ids = value.at("ids");
        if (!ids.is_array() || ids.size() > 65536) bad("Invalid model selection ID array");
        for (const auto& id : ids) selection.ids.push_back(number<graphics::ModelElementId>(id));
        return selection;
    }
    if (type == "model.select.bounds") {
        keys(value, {"type", "save_as", "mesh", "element", "minimum", "maximum"});
        return c::SelectByBounds{ref("mesh"), elementType(value.at("element")), vec("minimum"), vec("maximum")};
    }
    if (type == "model.select.material") {
        keys(value, {"type", "save_as", "mesh", "material"});
        return c::SelectByMaterial{ref("mesh"), ref("material")};
    }
    if (type == "model.select.connected") {
        keys(value, {"type", "save_as", "selection"});
        return c::SelectConnected{ref("selection")};
    }
    if (type == "model.transform.translate") {
        keys(value, {"type", "save_as", "target", "displacement"});
        return c::Translate{ref("target"), vec("displacement")};
    }
    if (type == "model.transform.rotate") {
        keys(value, {"type", "save_as", "target", "axis", "pivot", "radians"});
        return c::Rotate{ref("target"), vec("axis"), optVec("pivot"), scalar("radians")};
    }
    if (type == "model.transform.scale") {
        keys(value, {"type", "save_as", "target", "factors", "pivot"});
        return c::Scale{ref("target"), vec("factors"), optVec("pivot")};
    }
    if (type == "model.transform.mirror") {
        keys(value, {"type", "save_as", "target", "normal", "point"});
        return c::Mirror{ref("target"), vec("normal"), optVec("point")};
    }
    if (type == "model.transform.align") {
        keys(value, {"type", "save_as", "target", "axis", "position"});
        return c::Align{ref("target"), number<std::uint8_t>(value.at("axis")), scalar("position")};
    }
    if (type == "model.topology.collapse") {
        keys(value, {"type", "save_as", "selection"});
        return c::Collapse{ref("selection")};
    }
    if (type == "model.topology.weld") {
        keys(value, {"type", "save_as", "selection", "distance"});
        return c::Weld{ref("selection"), scalar("distance")};
    }
    if (type == "model.topology.dissolve") {
        keys(value, {"type", "save_as", "selection"});
        return c::Dissolve{ref("selection")};
    }
    if (type == "model.topology.split") {
        keys(value, {"type", "save_as", "selection"});
        return c::Split{ref("selection")};
    }
    if (type == "model.topology.bridge") {
        keys(value, {"type", "save_as", "first", "second", "offset"});
        return c::Bridge{ref("first"), ref("second"),
            value.contains("offset") ? number<std::uint16_t>(value.at("offset")) : std::uint16_t{0}};
    }
    if (type == "model.topology.loop_cut") {
        keys(value, {"type", "save_as", "selection"});
        return c::LoopCut{ref("selection")};
    }
    if (type == "model.topology.inset") {
        keys(value, {"type", "save_as", "selection", "width"});
        return c::Inset{ref("selection"), scalar("width")};
    }
    if (type == "model.topology.subdivide") {
        keys(value, {"type", "save_as", "selection"});
        return c::Subdivide{ref("selection")};
    }
    if (type == "model.topology.bevel") {
        keys(value, {"type", "save_as", "selection", "width"});
        return c::Bevel{ref("selection"), scalar("width")};
    }
    if (type == "model.topology.fill") {
        keys(value, {"type", "save_as", "selection"});
        return c::Fill{ref("selection")};
    }
    if (type == "model.topology.extrude") {
        keys(value, {"type", "save_as", "selection", "displacement"});
        return c::Extrude{ref("selection"), vec("displacement")};
    }
    if (type == "model.topology.triangulate" || type == "model.topology.delete_faces") {
        keys(value, {"type", "save_as", "selection"});
        if (type == "model.topology.triangulate") return c::Triangulate{ref("selection")};
        return c::DeleteFaces{ref("selection")};
    }
    if (type == "model.mesh.merge") {
        keys(value, {"type", "save_as", "targets"});
        const auto& targets = value.at("targets");
        if (!targets.is_array() || targets.size() > 1024) bad("Invalid mesh merge target array");
        c::MergeMeshes result;
        for (const auto& entry : targets) result.targets.push_back(text(entry));
        return result;
    }
    if (type == "model.mesh.separate") {
        keys(value, {"type", "save_as", "mesh"});
        return c::SeparateMesh{ref("mesh")};
    }
    if (type == "model.mesh.recalculate_normals") {
        keys(value, {"type", "save_as", "selection", "smooth"});
        return c::RecalculateNormals{ref("selection"), value.at("smooth").get<bool>()};
    }
    if (type == "model.mesh.flip_normals") {
        keys(value, {"type", "save_as", "selection"});
        return c::FlipNormals{ref("selection")};
    }
    if (type == "model.mesh.duplicate") {
        keys(value, {"type", "save_as", "mesh"});
        return c::DuplicateMesh{ref("mesh")};
    }
    if (type == "model.material.recolour") {
        keys(value, {"type", "save_as", "selection", "colour"});
        return c::Recolor{ref("selection"), vec("colour")};
    }
    if (type == "model.material.retexture") {
        keys(value, {"type", "save_as", "selection", "texture"});
        return c::Retexture{ref("selection"), number<std::uint16_t>(value.at("texture"))};
    }
    if (type == "model.boolean.union" || type == "model.boolean.difference" || type == "model.boolean.intersection") {
        keys(value, {"type", "save_as", "first", "second"});
        const auto operation = type == "model.boolean.union" ? c::SolidOperation::Union :
            type == "model.boolean.difference" ? c::SolidOperation::Difference : c::SolidOperation::Intersection;
        return c::BooleanSolid{ref("first"), ref("second"), operation};
    }
    if (type == "model.deform.bend" || type == "model.deform.twist" || type == "model.deform.taper") {
        keys(value, {"type", "save_as", "selection", "axis", "pivot", "rate"});
        const auto axis = number<std::uint8_t>(value.at("axis"));
        if (type == "model.deform.bend") return c::Bend{ref("selection"), axis, optVec("pivot"), scalar("rate")};
        if (type == "model.deform.twist") return c::Twist{ref("selection"), axis, optVec("pivot"), scalar("rate")};
        return c::Taper{ref("selection"), axis, optVec("pivot"), scalar("rate")};
    }
    if (type == "model.deform.decimate") {
        keys(value, {"type", "save_as", "selection"});
        return c::Decimate{ref("selection")};
    }
    if (type == "model.deform.inflate") {
        keys(value, {"type", "save_as", "selection", "distance"});
        return c::Inflate{ref("selection"), scalar("distance")};
    }
    if (type == "model.deform.smooth") {
        keys(value, {"type", "save_as", "selection", "amount", "iterations"});
        return c::Smooth{ref("selection"), scalar("amount"),
            value.contains("iterations") ? number<std::uint8_t>(value.at("iterations")) : std::uint8_t{1}};
    }
    if (type == "model.uv.project") {
        keys(value, {"type", "save_as", "selection", "axis", "units_per_tile"});
        return c::ProjectUv{ref("selection"), number<std::uint8_t>(value.at("axis")), scalar("units_per_tile")};
    }
    if (type == "model.uv.unwrap") {
        keys(value, {"type", "save_as", "selection"});
        return c::UnwrapUv{ref("selection")};
    }
    const auto uv = [&](const char* key) {
        array(value.at(key), 2);
        const auto x = real(value.at(key)[0]), y = real(value.at(key)[1]);
        if (std::abs(x) > std::numeric_limits<float>::max() || std::abs(y) > std::numeric_limits<float>::max()) {
            bad("UV parameter is outside float range");
        }
        return math::Vec2{static_cast<float>(x), static_cast<float>(y)};
    };
    if (type == "model.uv.translate") {
        keys(value, {"type", "save_as", "selection", "offset"});
        return c::TranslateUv{ref("selection"), uv("offset")};
    }
    if (type == "model.uv.rotate") {
        keys(value, {"type", "save_as", "selection", "pivot", "radians"});
        return c::RotateUv{ref("selection"), uv("pivot"), scalar("radians")};
    }
    if (type == "model.uv.scale") {
        keys(value, {"type", "save_as", "selection", "factors", "pivot"});
        return c::ScaleUv{ref("selection"), uv("factors"), uv("pivot")};
    }
    if (type == "model.material.create") {
        keys(value, {"type", "save_as", "colour", "opacity"});
        return c::CreateMaterial{vec("colour"), value.contains("opacity") ? scalar("opacity") : 1.0f};
    }
    if (type == "model.material.assign") {
        keys(value, {"type", "save_as", "selection", "material"});
        return c::AssignMaterial{ref("selection"), ref("material")};
    }
    bad("Unknown model command: " + type);
}

}

CommandSequence CommandReader::read(std::string_view json) const {
    if (json.size() > MaxRecipeBytes) bad("Recipe exceeds the input size limit");
    try {
        std::vector<std::set<std::string, std::less<>>> members;
        const auto value = Json::parse(json.begin(), json.end(), [&](int depth, auto event, Json& node) {
            if (depth > 24) bad("Recipe nesting exceeds the limit");
            if (event == Json::parse_event_t::object_start) members.emplace_back();
            if (event == Json::parse_event_t::object_end) members.pop_back();
            if (event == Json::parse_event_t::key && !members.back().insert(node.get<std::string>()).second) {
                bad("Duplicate JSON property");
            }
            return true;
        });
        keys(value, {"format", "version", "target", "commands"});
        if (value.at("format") != "eldoria.forge" || number<unsigned>(value.at("version")) != 1) {
            bad("Unsupported Forge format or version");
        }
        const auto& recipeTarget = value.at("target");
        const auto targetType = text(recipeTarget.at("type"));
        const bool model = targetType.starts_with("model.");
        CommandSequence result{model ? CommandTarget{modelTarget(recipeTarget, targetType)}
                                     : CommandTarget{target(recipeTarget)}, {}};
        const auto& commands = value.at("commands");
        if (!commands.is_array() || commands.size() > MaxCommands) bad("Invalid recipe command count");
        for (const auto& entry : commands) {
            const auto type = text(entry.at("type"));
            if (model) {
                result.commands.emplace_back(ModelCommand{modelAction(entry, type),
                    entry.contains("save_as") ? text(entry.at("save_as")) : std::string{}});
            } else if (type.starts_with("select_")) {
                result.commands.emplace_back(ImageCommand{Selection{text(entry.at("save_as")), shape(entry, type)}});
            } else {
                result.commands.emplace_back(ImageCommand{operation(entry, type)});
            }
        }
        return result;
    } catch (const ForgeError& error) {
        if (error.kind() == ErrorKind::Recipe) throw;
        bad(error.what());
    } catch (const Json::exception& error) {
        bad(error.what());
    }
}

CommandSequence CommandReader::load(const std::filesystem::path& file) const {
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || size > static_cast<std::streamoff>(MaxRecipeBytes)) bad("Cannot read recipe: " + file.string());
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!input.seekg(0) || !input.read(bytes.data(), size)) bad("Cannot read complete recipe");
    auto sequence = read(bytes);
    // An explicitly named import is relative to the recipe. Recipes have no include directive.
    const auto resolve = [&](auto* imported) {
        if (imported && imported->file.is_relative()) {
            imported->file = std::filesystem::absolute(file.parent_path() / imported->file).lexically_normal();
        }
    };
    if (auto* image = std::get_if<ImageTarget>(&sequence.target)) {
        resolve(std::get_if<ImportedImage>(image));
    } else {
        resolve(std::get_if<ImportedModel>(&std::get<ModelTarget>(sequence.target)));
    }
    return sequence;
}

}
