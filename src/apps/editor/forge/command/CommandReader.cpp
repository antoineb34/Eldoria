#include "../../../../diagnostics/Profile.h"

#include "command/CommandReader.h"
#include "command/CommandCatalogue.h"
#include "command/RecipeJson.h"
#include "command/StagedInput.h"
#include "animation/FrameRecipe.h"
#include "definition/DefinitionFields.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <set>
#include <string>

#include <nlohmann/json.hpp>
#include "session/Validation.h"
#include "world/WorldRecipe.h"

namespace eld::forge {
namespace {

using recipe::array;
using recipe::bad;
using recipe::Json;
using recipe::keys;
using recipe::number;
using assets::image::SpriteArchive;
using graphics::Rgba;
constexpr std::size_t MaxRecipeBytes = 32 * 1024 * 1024;
constexpr std::size_t MaxCommands = 4096;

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

void readImport(auto& target, const Json& value, std::initializer_list<std::string_view> formats) {
    if (value.contains("file") == value.contains("input"))
        bad("Provide exactly one import file or staged input");
    if (value.contains("file")) {
        target.file = text(value.at("file"));
        return;
    }
    auto staged = StagedInput::read(value.at("input"));
    if (std::ranges::find(formats, staged.format) == formats.end())
        bad("Staged input format does not match the import target");
    target.input = std::make_shared<const StagedInput>(std::move(staged));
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
        keys(value, {"type", "file", "input", "destination"});
        ImportedImage imported;
        readImport(imported,value,{"png","jpeg","webp"});
        if (value.contains("destination")) imported.destination = destination(value.at("destination"));
        return imported;
    }
    bad("Unknown image target");
}

SelectionShape shape(const Json& value, const std::string& type) {
    CommandCatalogue::validateProperties("image", type, value);
    if (type == "select_all") {
        return EntireImage{};
    }
    if (type == "select_rectangle" || type == "select_ellipse") {
        const auto bounds = rectangle(value.at("bounds"));
        return type == "select_rectangle" ? SelectionShape{bounds} : SelectionShape{Ellipse{bounds}};
    }
    if (type == "select_polygon") {
        const auto& points = value.at("points");
        if (!points.is_array() || points.size() > 4096) bad("Invalid polygon vertex array");
        Polygon polygon;
        for (const auto& vertex : points) polygon.points.push_back(point(vertex));
        return polygon;
    }
    if (type == "select_colour" || type == "select_range") {
        const auto rgba = colour(value.at("colour"));
        if (type == "select_colour") {
            if (value.contains("tolerance")) bad("Exact colour selection does not take tolerance");
            return MatchingColour{rgba};
        }
        return ColourRange{rgba, number<std::uint8_t>(value.at("tolerance"))};
    }
    if (type == "select_connected") {
        return ConnectedRegion{point(value.at("seed")), number<std::uint8_t>(value.at("tolerance"))};
    }
    if (type == "select_mask") {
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
    CommandCatalogue::validateProperties("image", type, value);
    const auto selection = [&] { return value.contains("selection") ? text(value.at("selection")) : "all"; };
    if (type == "fill") {
        return Fill{selection(), colour(value.at("colour"))};
    }
    if (type == "pencil" || type == "erase") {
        const auto& points = value.at("points");
        if (!points.is_array() || points.empty() || points.size() > MaxStrokePoints)
            bad("A stroke requires 1 to 4096 points");
        const auto radius = value.contains("radius") ? number<std::uint8_t>(value.at("radius")) : std::uint8_t{0};
        if (radius > MaxStrokeRadius) bad("Stroke radius must be in the range 0 to 31");
        std::vector<Point> path;
        path.reserve(points.size());
        for (const auto& sample : points) path.push_back(point(sample));
        if (type == "erase") return EraseStroke{selection(), std::move(path), radius};
        return PencilStroke{selection(), std::move(path), colour(value.at("colour")), radius};
    }
    if (type == "connected_fill") {
        return ConnectedFill{selection(), point(value.at("seed")), colour(value.at("colour")),
                             value.contains("tolerance") ? number<std::uint8_t>(value.at("tolerance")) : std::uint8_t{0}};
    }
    if (type == "replace_colour") {
        return ReplaceColour{selection(), colour(value.at("from")), colour(value.at("to")),
                             value.contains("tolerance") ? number<std::uint8_t>(value.at("tolerance")) : std::uint8_t{0}};
    }
    if (type == "hue_shift") {
        return HueShift{selection(), real(value.at("degrees"))};
    }
    if (type == "saturation" || type == "brightness" || type == "contrast") {
        const auto adjustment = real(value.at("amount"));
        if (type == "saturation") return Saturation{selection(), adjustment};
        if (type == "brightness") return Brightness{selection(), adjustment};
        return Contrast{selection(), adjustment};
    }
    if (type == "crop") {
        return Crop{rectangle(value.at("bounds"))};
    }
    if (type == "resize") {
        const auto name = value.value("filter", std::string("nearest"));
        if (name != "nearest" && name != "bilinear") bad("Unknown resize filter");
        return Resize{number<std::uint32_t>(value.at("width")), number<std::uint32_t>(value.at("height")),
                      name == "nearest" ? ResizeFilter::Nearest : ResizeFilter::Bilinear};
    }
    if (type == "rotate") {
        return Rotate{number<int>(value.at("quarter_turns"))};
    }
    if (type == "flip_horizontal" || type == "flip_vertical" || type == "duplicate_frame") {
        if (type == "flip_horizontal") return FlipHorizontal{};
        if (type == "flip_vertical") return FlipVertical{};
        return DuplicateFrame{};
    }
    if (type == "blit" || type == "replace_image") {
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
        return ApplyMask{text(value.at("selection"))};
    }
    if (type == "select_frame") {
        SelectSpriteFrame op{number<std::uint16_t>(value.at("frame"))};
        if (value.contains("frame_count")) {
            const auto count = number<std::uint32_t>(value.at("frame_count"));
            if (count == 0 || count > 65536) bad("Invalid sprite frame count");
            op.frameCount = count;
        }
        return op;
    }
    if (type == "reorder_frames") {
        const auto& order = value.at("order");
        if (!order.is_array() || order.size() > 65536) bad("Invalid frame permutation");
        ReorderFrames result;
        for (const auto& i : order) result.order.push_back(number<std::uint16_t>(i));
        return result;
    }
    bad("Unknown image command: " + type);
}

ModelTarget modelTarget(const Json& value, const std::string& type) {
    if (type == "model") {
        keys(value, {"type", "id"});
        return StoredModel{number<assets::model::ModelId>(value.at("id"))};
    }
    if (type == "new_model") {
        keys(value, {"type", "source_native"});
        if (value.contains("source_native"))
            return NewModel::fromNativeHex(value.at("source_native").get_ref<const std::string&>());
        return NewModel{};
    }
    if (type=="fit_model") {
        keys(value,{"type","source","reference"});
        return FittedModel{number<assets::model::ModelId>(value.at("source")),
                           number<assets::model::ModelId>(value.at("reference"))};
    }
    keys(value, {"type", "file", "input", "replace"});
    ImportedModel imported;
    readImport(imported,value,{"obj","glb"});
    if (value.contains("replace")) {
        imported.replace = number<assets::model::ModelId>(value.at("replace"));
    }
    return imported;
}

float real32(const Json& value) {
    const auto result = real(value);
    if (std::abs(result) > std::numeric_limits<float>::max()) {
        bad("Model coordinate is outside its finite range");
    }
    return static_cast<float>(result);
}

math::Vec2 vec2(const Json& value) {
    array(value, 2);
    return {real32(value[0]), real32(value[1])};
}

math::Vec3 vec3(const Json& value) {
    array(value, 3);
    return {real32(value[0]), real32(value[1]), real32(value[2])};
}

NamedGeometry reference(const Json& value) {
    if (value.is_string()) {
        return text(value);
    }
    return number<GeometryId>(value);
}

std::vector<GeometryId> geometryIds(const Json& value) {
    if (!value.is_array() || value.size() > 65535) {
        bad("Invalid geometry ID list");
    }
    std::vector<GeometryId> ids;
    for (const auto& id : value) {
        ids.push_back(number<GeometryId>(id));
    }
    return ids;
}

ElementKind element(const Json& value) {
    const auto kind = text(value);
    if (kind == "vertex") return ElementKind::Vertex;
    if (kind == "edge") return ElementKind::Edge;
    if (kind == "face") return ElementKind::Face;
    bad("Geometry element must be vertex, edge or face");
}

PrimitiveKind primitive(const Json& value) {
    const auto type = text(value);
    if (type == "cube") return PrimitiveKind::Cube;
    if (type == "plane") return PrimitiveKind::Plane;
    if (type == "sphere") return PrimitiveKind::Sphere;
    if (type == "cylinder") return PrimitiveKind::Cylinder;
    if (type == "cone") return PrimitiveKind::Cone;
    if (type == "torus") return PrimitiveKind::Torus;
    bad("Unknown model primitive");
}

DeformKind deformation(const Json& value) {
    const auto type = text(value);
    if (type == "bend") return DeformKind::Bend;
    if (type == "twist") return DeformKind::Twist;
    if (type == "taper") return DeformKind::Taper;
    if (type == "inflate") return DeformKind::Inflate;
    if (type == "smooth") return DeformKind::Smooth;
    bad("Unknown model deformation");
}

std::uint8_t axis(const Json& value) {
    const auto ordinal = number<std::uint8_t>(value);
    if (ordinal > 2) bad("Model axis must be 0, 1 or 2");
    return ordinal;
}

GeometryQuery geometryQuery(const Json& value) {
    const auto type = text(value.at("type"));
    if (type == "all") {
        keys(value, {"type"});
        return AllGeometry{};
    }
    if (type == "ids") {
        keys(value, {"type", "ids"});
        return GeometryIds{geometryIds(value.at("ids"))};
    }
    if (type == "connected") {
        keys(value, {"type", "seed"});
        return ConnectedGeometry{number<GeometryId>(value.at("seed"))};
    }
    if (type == "material") {
        keys(value, {"type", "material"});
        return GeometryMaterial{reference(value.at("material"))};
    }
    if (type == "bounds") {
        keys(value, {"type", "min", "max"});
        return GeometryBounds{vec3(value.at("min")), vec3(value.at("max"))};
    }
    bad("Unknown model selection query");
}

math::Vec4 animationVector(const Json& value) {
    array(value, 4);
    return {real32(value[0]), real32(value[1]), real32(value[2]), real32(value[3])};
}

graphics::model::Transform bindTransform(const Json& value) {
    keys(value, {"position", "rotation", "scale"});
    return {.position = vec3(value.at("position")), .rotation = animationVector(value.at("rotation")),
            .scale = vec3(value.at("scale"))};
}

graphics::model::TrackProperty trackProperty(const Json& value) {
    using graphics::model::TrackProperty;
    const auto name = text(value);
    if (name == "translation") return TrackProperty::Translation;
    if (name == "rotation") return TrackProperty::Rotation;
    if (name == "scale") return TrackProperty::Scale;
    bad("Unsupported animation track property");
}

graphics::model::Interpolation interpolation(const Json& value) {
    using graphics::model::Interpolation;
    const auto name = text(value);
    if (name == "step") return Interpolation::Step;
    if (name == "linear") return Interpolation::Linear;
    if (name == "cubic") return Interpolation::Cubic;
    bad("Unsupported animation interpolation");
}

TrackTarget trackTarget(const Json& value) {
    keys(value, {"clip", "node", "property"});
    return {reference(value.at("clip")), reference(value.at("node")), trackProperty(value.at("property"))};
}

graphics::model::Keyframe keyframe(const Json& value) {
    keys(value, {"time", "value", "in_tangent", "out_tangent"});
    return {.time = real(value.at("time")), .value = animationVector(value.at("value")),
        .inTangent = value.contains("in_tangent") ? animationVector(value.at("in_tangent")) : math::Vec4{0, 0, 0, 0},
        .outTangent = value.contains("out_tangent") ? animationVector(value.at("out_tangent")) : math::Vec4{0, 0, 0, 0}};
}

AnimationCommand animationCommand(const Json& value, std::string_view type) {
    CommandCatalogue::validateProperties("model", value.at("type").get_ref<const std::string&>(), value);
    const auto name = [&] { return text(value.at("name")); };
    const auto skeleton = [&] { return reference(value.at("skeleton")); };
    const auto joint = [&] { return reference(value.at("joint")); };
    const auto clip = [&] { return reference(value.at("clip")); };
    const auto target = [&] { return trackTarget(value.at("track")); };
    const auto parent = [&]() -> std::optional<NamedGeometry> {
        return value.contains("parent") && !value.at("parent").is_null()
            ? std::optional{reference(value.at("parent"))} : std::nullopt;
    };
    if (type == "create_skeleton") {
        return CreateSkeleton{name()};
    }
    if (type == "add_joint") {
        return AddJoint{skeleton(), name(), parent(),
            value.contains("bind") ? bindTransform(value.at("bind")) : graphics::model::Transform{}};
    }
    if (type == "remove_joint") {
        return RemoveJoint{skeleton(), joint()};
    }
    if (type == "reparent_joint") {
        return ReparentJoint{skeleton(), joint(), parent()};
    }
    if (type == "set_bind_transform") {
        return SetBindTransform{skeleton(), joint(), bindTransform(value.at("bind"))};
    }
    if (type == "bind_skin") {
        return BindSkin{reference(value.at("node")), skeleton()};
    }
    if (type == "assign_weights") {
        AssignWeights command{reference(value.at("node")), reference(value.at("vertices")), {}};
        const auto& weights = value.at("weights");
        if (!weights.is_array() || weights.size() > 4) bad("A vertex accepts up to four skin weights");
        for (const auto& weight : weights) {
            keys(weight, {"joint", "weight"});
            command.weights.push_back({reference(weight.at("joint")), real(weight.at("weight"))});
        }
        return command;
    }
    if (type == "create_clip") {
        return CreateClip{name()};
    }
    if (type == "duplicate_clip") {
        return DuplicateClip{clip(), name()};
    }
    if (type == "set_duration") {
        const auto& seconds = value.at("seconds");
        return SetClipDuration{clip(), seconds.is_null() ? std::nullopt : std::optional{real(seconds)}};
    }
    if (type == "add_track" || type == "set_interpolation") {
        const auto mode = interpolation(value.at("interpolation"));
        return type == "add_track" ? AnimationCommand{AddTrack{target(), mode}}
                                   : AnimationCommand{SetInterpolation{target(), mode}};
    }
    if (type == "remove_track") {
        return RemoveTrack{target()};
    }
    if (type == "add_keyframe" || type == "set_keyframe_value") {
        const auto key = keyframe(value.at("key"));
        return type == "add_keyframe" ? AnimationCommand{AddKeyframe{target(), key}}
                                      : AnimationCommand{SetKeyframeValue{target(), key}};
    }
    if (type == "remove_keyframe") {
        return RemoveKeyframe{target(), real(value.at("seconds"))};
    }
    if (type == "move_keyframe") {
        return MoveKeyframe{target(), real(value.at("from")), real(value.at("to"))};
    }
    bad("Unknown generic animation command: " + std::string(type));
}

ModelCommand modelCommand(const Json& value) {
    const auto type = text(value.at("type"));
    if (type.starts_with("animation_")) {
        return animationCommand(value, std::string_view(type).substr(10));
    }
    CommandCatalogue::validateProperties("model", type, value);
    const auto selectionName = [&] { return text(value.at("selection")); };
    if (type == "organic") {
        AddOrganic command;
        command.name = text(value.at("name"));
        const auto kind = text(value.at("kind"));
        if (kind == "tree") command.kind = OrganicKind::Tree;
        else if (kind == "rock") command.kind = OrganicKind::Rock;
        else if (kind == "crown") command.kind = OrganicKind::Crown;
        else if (kind == "sweep") command.kind = OrganicKind::Sweep;
        else bad("Expected organic kind tree, rock, crown or sweep");
        if (value.contains("seed")) command.seed = number<std::uint32_t>(value.at("seed"));
        if (value.contains("sides")) command.sides = number<std::uint16_t>(value.at("sides"));
        if (value.contains("variation")) command.variation = real32(value.at("variation"));
        if (value.contains("base")) command.base = vec3(value.at("base"));
        if (value.contains("sink")) command.sink = number<std::uint16_t>(value.at("sink"));
        if (value.contains("size")) command.size = vec3(value.at("size"));
        if (value.contains("color")) command.color = vec3(value.at("color"));
        if (value.contains("leaves")) command.leaves = vec3(value.at("leaves"));
        if (value.contains("count")) {
            if (command.kind != OrganicKind::Tree && command.kind != OrganicKind::Rock)
                bad("Only trees and rock clusters use count");
            command.count = number<std::uint16_t>(value.at("count"));
        }
        if (value.contains("sections")) {
            const auto& sections = value.at("sections");
            if (kind != "sweep" || !sections.is_array() || sections.size() < 2 || sections.size() > 64)
                bad("Only sweeps use sections, with 2..64 [x,y,z,radiusU,radiusV] entries");
            for (const auto& row : sections) {
                array(row, 5);
                command.sections.push_back({{real32(row[0]),real32(row[1]),real32(row[2])},
                                            real32(row[3]),real32(row[4])});
            }
        }
        if (kind == "sweep" && (command.sections.empty() || command.size))
            bad("Sweeps require sections instead of size");
        return command;
    }
    if (type == "primitive") {
        AddPrimitive command{primitive(value.at("kind")), text(value.at("name"))};
        if (value.contains("size")) command.size = vec3(value.at("size"));
        if (value.contains("segments")) command.segments = number<std::uint16_t>(value.at("segments"));
        if (value.contains("rings")) command.rings = number<std::uint16_t>(value.at("rings"));
        command.faceUp = value.value("face_up", false);
        return command;
    }
    if (type == "select_geometry") {
        return SelectGeometry{text(value.at("save_as")), reference(value.at("mesh")),
            element(value.at("element")), geometryQuery(value.at("query"))};
    }
    if (type == "translate") {
        return TransformGeometry{selectionName(), TranslateGeometry{vec3(value.at("offset"))}};
    }
    if (type == "rotate" || type == "scale") {
        const auto pivot = value.contains("pivot") ? vec3(value.at("pivot")) : math::Vec3{};
        if (type == "rotate") {
                return TransformGeometry{selectionName(), RotateGeometry{vec3(value.at("degrees")), pivot}};
        }
        return TransformGeometry{selectionName(), ScaleGeometry{vec3(value.at("factors")), pivot}};
    }
    if (type == "mirror") {
        return TransformGeometry{selectionName(), MirrorGeometry{axis(value.at("axis")),
            value.contains("pivot") ? real32(value.at("pivot")) : 0}};
    }
    if (type == "align") {
        return TransformGeometry{selectionName(), AlignGeometry{axis(value.at("axis")), real32(value.at("position"))}};
    }
    if (type == "set_node_transform") {
        return SetNodeTransform{number<GeometryId>(value.at("node")), vec3(value.at("position")),
            vec3(value.at("degrees")), vec3(value.at("scale"))};
    }
    if (type == "extrude") {
        return ExtrudeFaces{selectionName(), vec3(value.at("offset"))};
    }
    if (type == "inset") {
        return InsetFaces{selectionName(), real32(value.at("fraction"))};
    }
    if (type == "subdivide" || type == "triangulate" || type == "delete_faces" ||
        type == "flip_normals" || type == "recalculate_normals") {
        const auto name = selectionName();
        if (type == "subdivide") return SubdivideFaces{name};
        if (type == "triangulate") return TriangulateFaces{name};
        if (type == "delete_faces") return DeleteFaces{name};
        if (type == "flip_normals") return FlipFaceNormals{name};
        return RecalculateFaceNormals{name};
    }
    if (type == "fill_face") {
        return FillFace{reference(value.at("mesh")), geometryIds(value.at("loop"))};
    }
    if (type == "bridge_loops") {
        return BridgeLoops{reference(value.at("mesh")), geometryIds(value.at("first")), geometryIds(value.at("second"))};
    }
    if (type == "split_edges") {
        return SplitEdges{selectionName(), value.contains("fraction") ? real32(value.at("fraction")) : 0.5f};
    }
    if (type == "dissolve_edge") {
        return DissolveEdge{selectionName()};
    }
    if (type == "weld_vertices") {
        return WeldVertices{selectionName(), number<GeometryId>(value.at("survivor")),
            value.contains("max_distance") ? real32(value.at("max_distance")) : 0};
    }
    if (type == "collapse_edge") {
        return CollapseEdge{selectionName(), number<GeometryId>(value.at("survivor"))};
    }
    if (type == "bevel_faces") {
        return BevelFaces{selectionName(), real32(value.at("inset")), real32(value.at("depth"))};
    }
    if (type == "loop_cut") {
        return LoopCut{selectionName()};
    }
    if (type == "boolean") {
        const auto operation = text(value.at("kind"));
        BooleanKind kind;
        if (operation == "union") kind = BooleanKind::Union;
        else if (operation == "difference") kind = BooleanKind::Difference;
        else if (operation == "intersection") kind = BooleanKind::Intersection;
        else bad("Unknown Boolean operation");
        return BooleanModel{kind, reference(value.at("first")), reference(value.at("second")), text(value.at("name")),
            value.value("keep_inputs", false)};
    }
    if (type == "create_material") {
        return CreateModelMaterial{text(value.at("name")), vec3(value.at("color")),
            value.contains("opacity") ? real(value.at("opacity")) : 1};
    }
    if (type == "assign_material") {
        return AssignModelMaterial{selectionName(), reference(value.at("material"))};
    }
    if (type == "recolor") {
        return RecolorFaces{selectionName(), vec3(value.at("color"))};
    }
    if (type == "retexture") {
        const auto& texture=value.at("texture");
        return RetextureFaces{selectionName(),texture.is_null()?std::nullopt:
            std::optional<assets::image::TextureId>{number<assets::image::TextureId>(texture)},
            value.value("prepare_native",false), value.value("fit_missing_uvs",false)};
    }
    if (type == "duplicate_mesh") {
        return DuplicateModelMesh{reference(value.at("mesh")), text(value.at("name"))};
    }
    if (type == "merge_meshes") {
        return MergeModelMeshes{reference(value.at("destination")), reference(value.at("source"))};
    }
    if (type == "separate_faces") {
        return SeparateModelFaces{selectionName(), text(value.at("name"))};
    }
    if (type == "project_uv") {
        return ProjectFaceUvs{selectionName(), axis(value.at("axis")), real32(value.at("units_per_tile")), value.value("fit_u", false)};
    }
    if (type == "unwrap_uv") {
        return UnwrapFaceUvs{selectionName(), value.contains("padding") ? real32(value.at("padding")) : 0.05f};
    }
    if (type == "transform_uv") {
        return TransformFaceUvs{selectionName(), vec2(value.at("offset")), vec2(value.at("scale")), real32(value.at("degrees"))};
    }
    if (type == "deform") {
        return DeformGeometry{selectionName(), deformation(value.at("kind")), real32(value.at("amount")),
            value.contains("axis") ? axis(value.at("axis")) : std::uint8_t{1}};
    }
    if (type == "decimate") {
        return DecimateMesh{reference(value.at("mesh")), number<std::uint32_t>(value.at("maximum_faces"))};
    }
    bad("Unknown model command: " + type);
}


}

CommandSequence CommandReader::read(std::string_view json) const {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::RecipeParse, json.size());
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
        const auto assetType = text(recipeTarget.at("type"));
        const bool isModel = assetType == "model" || assetType == "new_model" || assetType == "import_model" || assetType == "fit_model";
        const bool isDefinition = assetType == "definition" || assetType == "new_definition" ||
                                  assetType == "duplicate_definition";
        const auto readDefinitionTarget = [&] {
            keys(recipeTarget, {"type", "family", "id", "source_id"});
            DefinitionTarget result{definitionFamily(text(recipeTarget.at("family"))), {}, {}};
            if (assetType == "definition") result.id = number<std::uint16_t>(recipeTarget.at("id"));
            else if (recipeTarget.contains("id")) bad("A new definition cannot specify a destination ID");
            if (assetType == "duplicate_definition") result.copyFrom = number<std::uint16_t>(recipeTarget.at("source_id"));
            else if (recipeTarget.contains("source_id")) bad("Only a duplicate definition can specify a source ID");
            return result;
        };
        const bool isWorld = assetType == "world";
        const bool isFrameSet = assetType == "frame_set";
        CommandSequence result;
        if (isWorld) {
            result.target = world_recipe::readTarget(recipeTarget);
        } else if (isDefinition) {
            result.target = readDefinitionTarget();
        } else if (isModel) {
            result.target = modelTarget(recipeTarget, assetType);
        } else if (isFrameSet) {
            result.target = frame_recipe::readTarget(recipeTarget);
        } else {
            result.target = target(recipeTarget);
        }
        return readCommands(std::move(result.target),value.at("commands"));
    } catch (const ForgeError& error) {
        if (error.kind() == ErrorKind::Recipe) throw;
        bad(error.what());
    } catch (const Json::exception& error) {
        bad(error.what());
    }
}

CommandSequence CommandReader::readCommands(CommandTarget target, const Json& commands) const {
    try {
        const bool isWorld = std::holds_alternative<WorldTarget>(target);
        const bool isModel = std::holds_alternative<ModelTarget>(target);
        const bool isFrameSet = std::holds_alternative<animation::FrameTarget>(target);
        const bool isDefinition = std::holds_alternative<DefinitionTarget>(target);
        CommandSequence result{std::move(target),{}};
        if (!commands.is_array() || commands.size() > MaxCommands) bad("Invalid recipe command count");
        for (const auto& entry : commands) {
            if (isWorld) {
                result.commands.emplace_back(world_recipe::readCommand(entry));
                continue;
            }
            if (isDefinition) {
                CommandCatalogue::validateProperties("definition", text(entry.at("type")), entry);
                if (text(entry.at("type")) != "definition.set" || !entry.at("fields").is_object()) {
                    bad("Expected a definition.set command with a fields object");
                }
                try {
                    auto edit = parseDefinitionFields(std::get<DefinitionTarget>(result.target).family, entry.at("fields"));
                    result.commands.emplace_back(std::move(edit));
                } catch (const ForgeError& error) {
                    bad("Command " + std::to_string(result.commands.size() + 1) + ": " + error.what());
                }
                continue;
            }
            if (isModel) {
                result.commands.emplace_back(modelCommand(entry));
                continue;
            }
            const auto type = text(entry.at("type"));
            if (isFrameSet) {
                result.commands.emplace_back(frame_recipe::readCommand(entry, type));
            } else if (type.starts_with("select_") && type != "select_frame") {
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

DefinitionCommand CommandReader::readDefinitionEdit(DefinitionFamily family, std::string_view fields) const {
    return parseDefinitionFieldText(family, fields);
}

CommandSequence CommandReader::load(const std::filesystem::path& file) const {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::RecipeRead);
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || size > static_cast<std::streamoff>(MaxRecipeBytes)) bad("Cannot read recipe: " + file.string());
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!input.seekg(0) || !input.read(bytes.data(), size)) bad("Cannot read complete recipe");
    auto sequence = read(bytes);
    resolveImports(sequence, file.parent_path());
    return sequence;
}

void CommandReader::resolveImports(CommandSequence& sequence, const std::filesystem::path& directory) {
    // An explicitly named import is relative to the recipe. Recipes have no include directive.
    const auto resolve = [&](auto* imported) {
        if (imported && !imported->file.empty() && imported->file.is_relative()) {
            imported->file = std::filesystem::absolute(directory / imported->file).lexically_normal();
        }
    };
    if (auto* model = std::get_if<ModelTarget>(&sequence.target)) {
        resolve(std::get_if<ImportedModel>(model));
    } else if (auto* image = std::get_if<ImageTarget>(&sequence.target)) {
        resolve(std::get_if<ImportedImage>(image));
    } else if (std::holds_alternative<WorldTarget>(sequence.target)) {
        for (auto& command : sequence.commands) {
            if (auto* world = std::get_if<WorldCommand>(&command)) {
                if (auto* import = std::get_if<ImportRegion>(world)) {
                    for (auto* path : {&import->terrain, &import->locations}) {
                        if (!path->empty() && path->is_relative()) {
                            *path = std::filesystem::absolute(directory / *path).lexically_normal();
                        }
                    }
                }
            }
        }
    }
}

}
