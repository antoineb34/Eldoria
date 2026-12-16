#include "command/CommandReader.h"
#include "definition/DefinitionFields.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <set>
#include <string>

#include <nlohmann/json.hpp>
#include "session/Validation.h"
#include "world/WorldRecipe.h"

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
    if (type == "model") {
        keys(value, {"type", "id"});
        return StoredModel{number<assets::model::ModelId>(value.at("id"))};
    }
    if (type == "new_model") {
        keys(value, {"type"});
        return NewModel{};
    }
    keys(value, {"type", "file", "replace"});
    ImportedModel imported{text(value.at("file")), std::nullopt};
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
        keys(value, {"type", "name"});
        return CreateSkeleton{name()};
    }
    if (type == "add_joint") {
        keys(value, {"type", "skeleton", "name", "parent", "bind"});
        return AddJoint{skeleton(), name(), parent(),
            value.contains("bind") ? bindTransform(value.at("bind")) : graphics::model::Transform{}};
    }
    if (type == "remove_joint") {
        keys(value, {"type", "skeleton", "joint"});
        return RemoveJoint{skeleton(), joint()};
    }
    if (type == "reparent_joint") {
        keys(value, {"type", "skeleton", "joint", "parent"});
        return ReparentJoint{skeleton(), joint(), parent()};
    }
    if (type == "set_bind_transform") {
        keys(value, {"type", "skeleton", "joint", "bind"});
        return SetBindTransform{skeleton(), joint(), bindTransform(value.at("bind"))};
    }
    if (type == "bind_skin") {
        keys(value, {"type", "node", "skeleton"});
        return BindSkin{reference(value.at("node")), skeleton()};
    }
    if (type == "assign_weights") {
        keys(value, {"type", "node", "vertices", "weights"});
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
        keys(value, {"type", "name"});
        return CreateClip{name()};
    }
    if (type == "duplicate_clip") {
        keys(value, {"type", "clip", "name"});
        return DuplicateClip{clip(), name()};
    }
    if (type == "set_duration") {
        keys(value, {"type", "clip", "seconds"});
        const auto& seconds = value.at("seconds");
        return SetClipDuration{clip(), seconds.is_null() ? std::nullopt : std::optional{real(seconds)}};
    }
    if (type == "add_track" || type == "set_interpolation") {
        keys(value, {"type", "track", "interpolation"});
        const auto mode = interpolation(value.at("interpolation"));
        return type == "add_track" ? AnimationCommand{AddTrack{target(), mode}}
                                   : AnimationCommand{SetInterpolation{target(), mode}};
    }
    if (type == "remove_track") {
        keys(value, {"type", "track"});
        return RemoveTrack{target()};
    }
    if (type == "add_keyframe" || type == "set_keyframe_value") {
        keys(value, {"type", "track", "key"});
        const auto key = keyframe(value.at("key"));
        return type == "add_keyframe" ? AnimationCommand{AddKeyframe{target(), key}}
                                      : AnimationCommand{SetKeyframeValue{target(), key}};
    }
    if (type == "remove_keyframe") {
        keys(value, {"type", "track", "seconds"});
        return RemoveKeyframe{target(), real(value.at("seconds"))};
    }
    if (type == "move_keyframe") {
        keys(value, {"type", "track", "from", "to"});
        return MoveKeyframe{target(), real(value.at("from")), real(value.at("to"))};
    }
    bad("Unknown generic animation command: " + std::string(type));
}

ModelCommand modelCommand(const Json& value) {
    const auto type = text(value.at("type"));
    if (type.starts_with("animation_")) {
        return animationCommand(value, std::string_view(type).substr(10));
    }
    const auto selectionName = [&] { return text(value.at("selection")); };
    if (type == "primitive") {
        keys(value, {"type", "kind", "name", "size", "segments", "rings"});
        AddPrimitive command{primitive(value.at("kind")), text(value.at("name"))};
        if (value.contains("size")) command.size = vec3(value.at("size"));
        if (value.contains("segments")) command.segments = number<std::uint16_t>(value.at("segments"));
        if (value.contains("rings")) command.rings = number<std::uint16_t>(value.at("rings"));
        return command;
    }
    if (type == "select_geometry") {
        keys(value, {"type", "save_as", "mesh", "element", "query"});
        return SelectGeometry{text(value.at("save_as")), reference(value.at("mesh")),
            element(value.at("element")), geometryQuery(value.at("query"))};
    }
    if (type == "translate") {
        keys(value, {"type", "selection", "offset"});
        return TransformGeometry{selectionName(), TranslateGeometry{vec3(value.at("offset"))}};
    }
    if (type == "rotate" || type == "scale") {
        const auto pivot = value.contains("pivot") ? vec3(value.at("pivot")) : math::Vec3{};
        if (type == "rotate") {
            keys(value, {"type", "selection", "degrees", "pivot"});
            return TransformGeometry{selectionName(), RotateGeometry{vec3(value.at("degrees")), pivot}};
        }
        keys(value, {"type", "selection", "factors", "pivot"});
        return TransformGeometry{selectionName(), ScaleGeometry{vec3(value.at("factors")), pivot}};
    }
    if (type == "mirror") {
        keys(value, {"type", "selection", "axis", "pivot"});
        return TransformGeometry{selectionName(), MirrorGeometry{axis(value.at("axis")),
            value.contains("pivot") ? real32(value.at("pivot")) : 0}};
    }
    if (type == "align") {
        keys(value, {"type", "selection", "axis", "position"});
        return TransformGeometry{selectionName(), AlignGeometry{axis(value.at("axis")), real32(value.at("position"))}};
    }
    if (type == "set_node_transform") {
        keys(value, {"type", "node", "position", "degrees", "scale"});
        return SetNodeTransform{number<GeometryId>(value.at("node")), vec3(value.at("position")),
            vec3(value.at("degrees")), vec3(value.at("scale"))};
    }
    if (type == "extrude") {
        keys(value, {"type", "selection", "offset"});
        return ExtrudeFaces{selectionName(), vec3(value.at("offset"))};
    }
    if (type == "inset") {
        keys(value, {"type", "selection", "fraction"});
        return InsetFaces{selectionName(), real32(value.at("fraction"))};
    }
    if (type == "subdivide" || type == "triangulate" || type == "delete_faces" ||
        type == "flip_normals" || type == "recalculate_normals") {
        keys(value, {"type", "selection"});
        const auto name = selectionName();
        if (type == "subdivide") return SubdivideFaces{name};
        if (type == "triangulate") return TriangulateFaces{name};
        if (type == "delete_faces") return DeleteFaces{name};
        if (type == "flip_normals") return FlipFaceNormals{name};
        return RecalculateFaceNormals{name};
    }
    if (type == "fill_face") {
        keys(value, {"type", "mesh", "loop"});
        return FillFace{reference(value.at("mesh")), geometryIds(value.at("loop"))};
    }
    if (type == "bridge_loops") {
        keys(value, {"type", "mesh", "first", "second"});
        return BridgeLoops{reference(value.at("mesh")), geometryIds(value.at("first")), geometryIds(value.at("second"))};
    }
    if (type == "split_edges") {
        keys(value, {"type", "selection", "fraction"});
        return SplitEdges{selectionName(), value.contains("fraction") ? real32(value.at("fraction")) : 0.5f};
    }
    if (type == "dissolve_edge") {
        keys(value, {"type", "selection"});
        return DissolveEdge{selectionName()};
    }
    if (type == "weld_vertices") {
        keys(value, {"type", "selection", "survivor", "max_distance"});
        return WeldVertices{selectionName(), number<GeometryId>(value.at("survivor")),
            value.contains("max_distance") ? real32(value.at("max_distance")) : 0};
    }
    if (type == "collapse_edge") {
        keys(value, {"type", "selection", "survivor"});
        return CollapseEdge{selectionName(), number<GeometryId>(value.at("survivor"))};
    }
    if (type == "bevel_faces") {
        keys(value, {"type", "selection", "inset", "depth"});
        return BevelFaces{selectionName(), real32(value.at("inset")), real32(value.at("depth"))};
    }
    if (type == "loop_cut") {
        keys(value, {"type", "selection"});
        return LoopCut{selectionName()};
    }
    if (type == "boolean") {
        keys(value, {"type", "kind", "first", "second", "name", "keep_inputs"});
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
        keys(value, {"type", "name", "color", "opacity"});
        return CreateModelMaterial{text(value.at("name")), vec3(value.at("color")),
            value.contains("opacity") ? real(value.at("opacity")) : 1};
    }
    if (type == "assign_material") {
        keys(value, {"type", "selection", "material"});
        return AssignModelMaterial{selectionName(), reference(value.at("material"))};
    }
    if (type == "recolor") {
        keys(value, {"type", "selection", "color"});
        return RecolorFaces{selectionName(), vec3(value.at("color"))};
    }
    if (type == "retexture") {
        keys(value, {"type", "selection", "texture"});
        return RetextureFaces{selectionName(), number<assets::image::TextureId>(value.at("texture"))};
    }
    if (type == "duplicate_mesh") {
        keys(value, {"type", "mesh", "name"});
        return DuplicateModelMesh{reference(value.at("mesh")), text(value.at("name"))};
    }
    if (type == "merge_meshes") {
        keys(value, {"type", "destination", "source"});
        return MergeModelMeshes{reference(value.at("destination")), reference(value.at("source"))};
    }
    if (type == "separate_faces") {
        keys(value, {"type", "selection", "name"});
        return SeparateModelFaces{selectionName(), text(value.at("name"))};
    }
    if (type == "project_uv") {
        keys(value, {"type", "selection", "axis", "units_per_tile"});
        return ProjectFaceUvs{selectionName(), axis(value.at("axis")), real32(value.at("units_per_tile"))};
    }
    if (type == "unwrap_uv") {
        keys(value, {"type", "selection", "padding"});
        return UnwrapFaceUvs{selectionName(), value.contains("padding") ? real32(value.at("padding")) : 0.05f};
    }
    if (type == "transform_uv") {
        keys(value, {"type", "selection", "offset", "scale", "degrees"});
        return TransformFaceUvs{selectionName(), vec2(value.at("offset")), vec2(value.at("scale")), real32(value.at("degrees"))};
    }
    if (type == "deform") {
        keys(value, {"type", "selection", "kind", "amount", "axis"});
        return DeformGeometry{selectionName(), deformation(value.at("kind")), real32(value.at("amount")),
            value.contains("axis") ? axis(value.at("axis")) : std::uint8_t{1}};
    }
    if (type == "decimate") {
        keys(value, {"type", "mesh", "maximum_faces"});
        return DecimateMesh{reference(value.at("mesh")), number<std::uint32_t>(value.at("maximum_faces"))};
    }
    bad("Unknown model command: " + type);
}

animation::FrameTarget frameTarget(const Json& value) {
    keys(value, {"type", "id"});
    animation::FrameTarget target;
    if (value.contains("id")) {
        target.fileId = number<std::uint16_t>(value.at("id"));
    }
    return target;
}

assets::animation::TransformType frameTransformType(const Json& value) {
    const auto type = number<std::uint8_t>(value);
    if (type > static_cast<std::uint8_t>(assets::animation::TransformType::Alpha)) {
        bad("Frame transform type must be between 0 and 5");
    }
    return static_cast<assets::animation::TransformType>(type);
}

std::vector<std::uint8_t> frameGroups(const Json& value) {
    if (!value.is_array() || value.size() > 255) {
        bad("A native animation slot may target at most 255 groups");
    }
    std::vector<std::uint8_t> groups;
    for (const auto& group : value) {
        groups.push_back(number<std::uint8_t>(group));
    }
    return groups;
}

animation::FrameCommand frameCommand(const Json& value, const std::string& type) {
    using namespace animation;
    const auto slot = [&] { return number<std::uint16_t>(value.at("slot")); };
    const auto id = [&] { return number<std::uint16_t>(value.at("id")); };
    const auto source = [&] { return number<std::uint16_t>(value.at("source")); };
    const auto delay = [&] { return number<std::uint8_t>(value.at("delay")); };
    if (type == "insert_slot") {
        keys(value, {"type", "slot", "transform_type", "groups"});
        return InsertSlot{slot(), {frameTransformType(value.at("transform_type")), frameGroups(value.at("groups"))}};
    }
    if (type == "remove_slot") {
        keys(value, {"type", "slot"});
        return RemoveSlot{slot()};
    }
    if (type == "set_transform_type") {
        keys(value, {"type", "slot", "transform_type"});
        return SetTransformType{slot(), frameTransformType(value.at("transform_type"))};
    }
    if (type == "assign_groups") {
        keys(value, {"type", "slot", "groups"});
        return AssignGroups{slot(), frameGroups(value.at("groups"))};
    }
    if (type == "create_frame") {
        keys(value, {"type", "id", "delay"});
        return CreateFrame{id(), delay()};
    }
    if (type == "duplicate_frame") {
        keys(value, {"type", "source", "id"});
        return animation::DuplicateFrame{source(), id()};
    }
    if (type == "delete_frame") {
        keys(value, {"type", "id"});
        return DeleteFrame{id()};
    }
    if (type == "set_delay") {
        keys(value, {"type", "id", "delay"});
        return SetDelay{id(), delay()};
    }
    if (type == "copy_transforms") {
        keys(value, {"type", "source", "target"});
        return CopyTransforms{source(), number<std::uint16_t>(value.at("target"))};
    }
    if (type == "set_transform") {
        keys(value, {"type", "id", "slot", "components"});
        const auto& components = value.at("components");
        array(components, 3);
        return SetTransform{id(), {slot(), number<int>(components[0]), number<int>(components[1]), number<int>(components[2])}};
    }
    if (type == "remove_transform") {
        keys(value, {"type", "id", "slot"});
        return RemoveTransform{id(), slot()};
    }
    bad("Unknown native animation command: " + type);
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
        const auto assetType = text(recipeTarget.at("type"));
        const bool isModel = assetType == "model" || assetType == "new_model" || assetType == "import_model";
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
            result.target = frameTarget(recipeTarget);
        } else {
            result.target = target(recipeTarget);
        }
        const auto& commands = value.at("commands");
        if (!commands.is_array() || commands.size() > MaxCommands) bad("Invalid recipe command count");
        for (const auto& entry : commands) {
            if (isWorld) {
                result.commands.emplace_back(world_recipe::readCommand(entry));
                continue;
            }
            if (isDefinition) {
                keys(entry, {"type", "fields"});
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
                result.commands.emplace_back(frameCommand(entry, type));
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

DefinitionCommand CommandReader::readDefinitionEdit(DefinitionFamily family, std::string_view fields) const {
    return parseDefinitionFieldText(family, fields);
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
    if (auto* model = std::get_if<ModelTarget>(&sequence.target)) {
        resolve(std::get_if<ImportedModel>(model));
    } else if (auto* image = std::get_if<ImageTarget>(&sequence.target)) {
        resolve(std::get_if<ImportedImage>(image));
    } else if (std::holds_alternative<WorldTarget>(sequence.target)) {
        for (auto& command : sequence.commands) {
            if (auto* world = std::get_if<WorldCommand>(&command)) {
                if (auto* import = std::get_if<ImportRegion>(world)) {
                    for (auto* path : {&import->terrain, &import->locations}) {
                        if (path->is_relative()) {
                            *path = std::filesystem::absolute(file.parent_path() / *path).lexically_normal();
                        }
                    }
                }
            }
        }
    }
    return sequence;
}

}
