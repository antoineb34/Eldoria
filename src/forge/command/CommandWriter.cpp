#include "command/CommandWriter.h"
#include "command/StagedInput.h"
#include "animation/FrameRecipe.h"
#include "definition/DefinitionFields.h"

#include <fstream>
#include <type_traits>
#include <nlohmann/json.hpp>

#include "session/Validation.h"
#include "world/WorldRecipe.h"

namespace eld::forge {
namespace {

using Json = nlohmann::json;
using assets::image::SpriteArchive;

Json rgba(graphics::Rgba p) { return {p.red, p.green, p.blue, p.alpha}; }
Json point(Point p) { return {p.x, p.y}; }
Json bounds(Rectangle r) { return {r.origin.x, r.origin.y, r.width, r.height}; }

std::string_view archiveName(SpriteArchive category) {
    if (category == SpriteArchive::Title) return "title";
    if (category == SpriteArchive::Media) return "media";
    throw ForgeError(ErrorKind::Recipe, "Invalid sprite archive");
}

Json destination(const ImageDestination& target) {
    if (std::holds_alternative<NewTexture>(target)) return {{"type", "texture"}};
    if (const auto* sprite = std::get_if<NewSprite>(&target)) {
        return {{"type", "sprite"}, {"archive", archiveName(sprite->archive)}, {"name", sprite->name}};
    }
    return nullptr;
}

Json importTarget(std::string_view type, const auto& source) {
    if (source.input) {
        if (!source.file.empty()) throw ForgeError(ErrorKind::Recipe, "A staged import cannot name a file");
        return {{"type", type}, {"input", source.input->describe()}};
    }
    if (source.file.empty()) throw ForgeError(ErrorKind::Recipe, "Missing import file or staged input");
    return {{"type", type}, {"file", source.file.generic_string()}};
}

Json target(const ImageTarget& image) {
    return std::visit([](const auto& value) -> Json {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, TextureTarget>) {
            return {{"type", "texture"}, {"id", value.id}};
        } else if constexpr (std::is_same_v<T, SpriteTarget>) {
            return {{"type", "sprite"}, {"archive", archiveName(value.archive)}, {"member", value.member}, {"frame", value.frame}};
        } else if constexpr (std::is_same_v<T, TitleBackground>) {
            return {{"type", "title"}};
        } else {
            Json result;
            if constexpr (std::is_same_v<T, BlankImage>) {
                result = {{"type", "new"}, {"width", value.width}, {"height", value.height}, {"fill", rgba(value.fill)}};
            } else {
                result = importTarget("import", value);
            }
            if (const auto publish = destination(value.destination); !publish.is_null()) result["destination"] = publish;
            return result;
        }
    }, image);
}

Json selection(const Selection& select) {
    auto result = std::visit([](const auto& shape) -> Json {
        using T = std::decay_t<decltype(shape)>;
        if constexpr (std::is_same_v<T, EntireImage>) {
            return {{"type", "select_all"}};
        } else if constexpr (std::is_same_v<T, Rectangle>) {
            return {{"type", "select_rectangle"}, {"bounds", bounds(shape)}};
        } else if constexpr (std::is_same_v<T, Ellipse>) {
            return {{"type", "select_ellipse"}, {"bounds", bounds(shape.bounds)}};
        } else if constexpr (std::is_same_v<T, Polygon>) {
            Json points = Json::array();
            for (auto vertex : shape.points) points.push_back(point(vertex));
            return {{"type", "select_polygon"}, {"points", std::move(points)}};
        } else if constexpr (std::is_same_v<T, MatchingColour>) {
            return {{"type", "select_colour"}, {"colour", rgba(shape.colour)}};
        } else if constexpr (std::is_same_v<T, ColourRange>) {
            return {{"type", "select_range"}, {"colour", rgba(shape.colour)}, {"tolerance", shape.tolerance}};
        } else if constexpr (std::is_same_v<T, ConnectedRegion>) {
            return {{"type", "select_connected"}, {"seed", point(shape.seed)}, {"tolerance", shape.tolerance}};
        } else {
            std::string bits;
            bits.reserve(shape.pixels.size());
            for (auto bit : shape.pixels) {
                if (bit > 1) throw ForgeError(ErrorKind::Recipe, "Cannot write invalid mask bits");
                bits.push_back(bit ? '1' : '0');
            }
            return {{"type", "select_mask"}, {"width", shape.width}, {"height", shape.height}, {"bits", std::move(bits)}};
        }
    }, select.shape);
    result["save_as"] = select.name;
    return result;
}

Json operation(const ImageOperation& command) {
    return std::visit([](const auto& op) -> Json {
        using T = std::decay_t<decltype(op)>;
        if constexpr (std::is_same_v<T, Fill>) {
            return {{"type", "fill"}, {"selection", op.selection}, {"colour", rgba(op.colour)}};
        } else if constexpr (std::is_same_v<T, PencilStroke> || std::is_same_v<T, EraseStroke>) {
            Json points = Json::array();
            for (const auto sample : op.points) points.push_back(point(sample));
            Json result{{"type", std::is_same_v<T, PencilStroke> ? "pencil" : "erase"},
                        {"selection", op.selection}, {"points", std::move(points)}, {"radius", op.radius}};
            if constexpr (std::is_same_v<T, PencilStroke>) result["colour"] = rgba(op.colour);
            return result;
        } else if constexpr (std::is_same_v<T, ConnectedFill>) {
            return {{"type", "connected_fill"}, {"selection", op.selection}, {"seed", point(op.seed)},
                    {"colour", rgba(op.colour)}, {"tolerance", op.tolerance}};
        } else if constexpr (std::is_same_v<T, ReplaceColour>) {
            return {{"type", "replace_colour"}, {"selection", op.selection}, {"from", rgba(op.from)},
                    {"to", rgba(op.to)}, {"tolerance", op.tolerance}};
        } else if constexpr (std::is_same_v<T, HueShift>) {
            return {{"type", "hue_shift"}, {"selection", op.selection}, {"degrees", op.degrees}};
        } else if constexpr (std::is_same_v<T, Saturation> || std::is_same_v<T, Brightness> || std::is_same_v<T, Contrast>) {
            const auto name = std::is_same_v<T, Saturation> ? "saturation" : std::is_same_v<T, Contrast> ? "contrast" : "brightness";
            return {{"type", name}, {"selection", op.selection}, {"amount", op.amount}};
        } else if constexpr (std::is_same_v<T, Crop>) {
            return {{"type", "crop"}, {"bounds", bounds(op.bounds)}};
        } else if constexpr (std::is_same_v<T, Resize>) {
            if (op.filter != ResizeFilter::Nearest && op.filter != ResizeFilter::Bilinear)
                throw ForgeError(ErrorKind::Recipe, "Invalid resize filter");
            return {{"type", "resize"}, {"width", op.width}, {"height", op.height},
                    {"filter", op.filter == ResizeFilter::Nearest ? "nearest" : "bilinear"}};
        } else if constexpr (std::is_same_v<T, Rotate>) {
            return {{"type", "rotate"}, {"quarter_turns", op.quarterTurns}};
        } else if constexpr (std::is_same_v<T, FlipHorizontal>) {
            return {{"type", "flip_horizontal"}};
        } else if constexpr (std::is_same_v<T, FlipVertical>) {
            return {{"type", "flip_vertical"}};
        } else if constexpr (std::is_same_v<T, Blit> || std::is_same_v<T, ReplaceRaster>) {
            Json pixels = Json::array();
            for (auto p : op.source.pixels) pixels.push_back(rgba(p));
            Json image{{"type", "replace_image"}, {"width", op.source.width},
                       {"height", op.source.height}, {"pixels", std::move(pixels)}};
            if constexpr (std::is_same_v<T, Blit>) {
                image["type"] = "blit";
                image["origin"] = point(op.origin);
            }
            return image;
        } else if constexpr (std::is_same_v<T, ApplyMask>) {
            return {{"type", "apply_mask"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, DuplicateFrame>) {
            return {{"type", "duplicate_frame"}};
        } else if constexpr (std::is_same_v<T, SelectSpriteFrame>) {
            Json result{{"type", "select_frame"}, {"frame", op.frame}};
            if (op.frameCount) result["frame_count"] = *op.frameCount;
            return result;
        } else {
            return {{"type", "reorder_frames"}, {"order", op.order}};
        }
    }, command);
}

Json modelTarget(const ModelTarget& model) {
    if (const auto* stored = std::get_if<StoredModel>(&model)) {
        return {{"type", "model"}, {"id", stored->id}};
    }
    if (const auto* imported = std::get_if<ImportedModel>(&model)) {
        Json result = importTarget("import_model", *imported);
        if (imported->replace) {
            result["replace"] = *imported->replace;
        }
        return result;
    }
    if (const auto* fit=std::get_if<FittedModel>(&model))
        return {{"type","fit_model"},{"source",fit->source},{"reference",fit->reference}};
    const auto& copy = std::get<NewModel>(model);
    if (copy.sourceNative)
        return {{"type", "new_model"}, {"source_native", nativeModelHex(*copy.sourceNative)}};
    return {{"type", "new_model"}};
}

Json vector(math::Vec3 value) { return {value.x, value.y, value.z}; }
Json vector(math::Vec2 value) { return {value.x, value.y}; }

Json geometry(const NamedGeometry& value) {
    return std::visit([](const auto& identifier) -> Json { return identifier; }, value);
}

std::string_view primitiveName(PrimitiveKind kind) {
    switch (kind) {
    case PrimitiveKind::Cube: return "cube";
    case PrimitiveKind::Plane: return "plane";
    case PrimitiveKind::Sphere: return "sphere";
    case PrimitiveKind::Cylinder: return "cylinder";
    case PrimitiveKind::Cone: return "cone";
    case PrimitiveKind::Torus: return "torus";
    }
    throw ForgeError(ErrorKind::Recipe, "Unknown model primitive");
}

std::string_view elementName(ElementKind kind) {
    switch (kind) {
    case ElementKind::Vertex: return "vertex";
    case ElementKind::Edge: return "edge";
    case ElementKind::Face: return "face";
    }
    throw ForgeError(ErrorKind::Recipe, "Unknown model element kind");
}

std::string_view deformName(DeformKind kind) {
    switch (kind) {
    case DeformKind::Bend: return "bend";
    case DeformKind::Twist: return "twist";
    case DeformKind::Taper: return "taper";
    case DeformKind::Inflate: return "inflate";
    case DeformKind::Smooth: return "smooth";
    }
    throw ForgeError(ErrorKind::Recipe, "Unknown model deformation");
}

Json geometryQuery(const GeometryQuery& query) {
    return std::visit([](const auto& value) -> Json {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, AllGeometry>) {
            return {{"type", "all"}};
        } else if constexpr (std::is_same_v<T, GeometryIds>) {
            return {{"type", "ids"}, {"ids", value.ids}};
        } else if constexpr (std::is_same_v<T, ConnectedGeometry>) {
            return {{"type", "connected"}, {"seed", value.seed}};
        } else if constexpr (std::is_same_v<T, GeometryMaterial>) {
            return {{"type", "material"}, {"material", geometry(value.material)}};
        } else {
            return {{"type", "bounds"}, {"min", vector(value.minimum)}, {"max", vector(value.maximum)}};
        }
    }, query);
}

Json transform(const GeometryTransform& command) {
    return std::visit([](const auto& value) -> Json {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, TranslateGeometry>) {
            return {{"type", "translate"}, {"offset", vector(value.offset)}};
        } else if constexpr (std::is_same_v<T, RotateGeometry>) {
            return {{"type", "rotate"}, {"degrees", vector(value.degrees)}, {"pivot", vector(value.pivot)}};
        } else if constexpr (std::is_same_v<T, ScaleGeometry>) {
            return {{"type", "scale"}, {"factors", vector(value.factors)}, {"pivot", vector(value.pivot)}};
        } else if constexpr (std::is_same_v<T, MirrorGeometry>) {
            return {{"type", "mirror"}, {"axis", value.axis}, {"pivot", value.pivot}};
        } else {
            return {{"type", "align"}, {"axis", value.axis}, {"position", value.position}};
        }
    }, command);
}

Json animationVector(math::Vec4 v) {
    return {v.x, v.y, v.z, v.w};
}

Json bindTransform(const graphics::model::Transform& value) {
    if (value.affine) throw ForgeError(ErrorKind::Recipe, "Animation bind commands require a TRS transform");
    return {{"position", vector(value.position)}, {"rotation", animationVector(value.rotation)}, {"scale", vector(value.scale)}};
}

std::string_view interpolation(graphics::model::Interpolation value) {
    using graphics::model::Interpolation;
    switch (value) {
    case Interpolation::Step: return "step";
    case Interpolation::Linear: return "linear";
    case Interpolation::Cubic: return "cubic";
    }
    throw ForgeError(ErrorKind::Recipe, "Unsupported animation interpolation");
}

Json trackTarget(const TrackTarget& target) {
    using graphics::model::TrackProperty;
    std::string_view property;
    switch (target.property) {
    case TrackProperty::Translation: property = "translation"; break;
    case TrackProperty::Rotation: property = "rotation"; break;
    case TrackProperty::Scale: property = "scale"; break;
    default: throw ForgeError(ErrorKind::Recipe, "Unsupported track property");
    }
    return {{"clip", geometry(target.clip)}, {"node", geometry(target.node)}, {"property", property}};
}

Json animationKey(const graphics::model::Keyframe& key) {
    return {{"time", key.time}, {"value", animationVector(key.value)},
        {"in_tangent", animationVector(key.inTangent)}, {"out_tangent", animationVector(key.outTangent)}};
}

Json animationCommand(const AnimationCommand& command) {
    return std::visit([](const auto& value) -> Json {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, CreateSkeleton>) {
            return {{"type", "animation_create_skeleton"}, {"name", value.name}};
        } else if constexpr (std::is_same_v<T, AddJoint>) {
            return {{"type", "animation_add_joint"}, {"skeleton", geometry(value.skeleton)}, {"name", value.name},
                {"parent", value.parent ? geometry(*value.parent) : Json()},
                {"bind", bindTransform(value.bind)}};
        } else if constexpr (std::is_same_v<T, RemoveJoint>) {
            return {{"type", "animation_remove_joint"}, {"skeleton", geometry(value.skeleton)}, {"joint", geometry(value.joint)}};
        } else if constexpr (std::is_same_v<T, ReparentJoint>) {
            return {{"type", "animation_reparent_joint"}, {"skeleton", geometry(value.skeleton)}, {"joint", geometry(value.joint)},
                {"parent", value.parent ? geometry(*value.parent) : Json()}};
        } else if constexpr (std::is_same_v<T, SetBindTransform>) {
            return {{"type", "animation_set_bind_transform"}, {"skeleton", geometry(value.skeleton)},
                {"joint", geometry(value.joint)}, {"bind", bindTransform(value.bind)}};
        } else if constexpr (std::is_same_v<T, BindSkin>) {
            return {{"type", "animation_bind_skin"}, {"node", geometry(value.node)}, {"skeleton", geometry(value.skeleton)}};
        } else if constexpr (std::is_same_v<T, AssignWeights>) {
            Json weights = Json::array();
            for (const auto& item : value.weights) weights.push_back({{"joint", geometry(item.joint)}, {"weight", item.weight}});
            return {{"type", "animation_assign_weights"}, {"node", geometry(value.node)},
                {"vertices", geometry(value.vertexOrSelection)}, {"weights", std::move(weights)}};
        } else if constexpr (std::is_same_v<T, CreateClip>) {
            return {{"type", "animation_create_clip"}, {"name", value.name}};
        } else if constexpr (std::is_same_v<T, DuplicateClip>) {
            return {{"type", "animation_duplicate_clip"}, {"clip", geometry(value.clip)}, {"name", value.name}};
        } else if constexpr (std::is_same_v<T, SetClipDuration>) {
            return {{"type", "animation_set_duration"}, {"clip", geometry(value.clip)},
                {"seconds", value.seconds ? Json(*value.seconds) : Json()}};
        } else if constexpr (std::is_same_v<T, AddTrack> || std::is_same_v<T, SetInterpolation>) {
            return {{"type", std::is_same_v<T, AddTrack> ? "animation_add_track" : "animation_set_interpolation"},
                {"track", trackTarget(value.target)}, {"interpolation", interpolation(value.interpolation)}};
        } else if constexpr (std::is_same_v<T, RemoveTrack>) {
            return {{"type", "animation_remove_track"}, {"track", trackTarget(value.target)}};
        } else if constexpr (std::is_same_v<T, AddKeyframe> || std::is_same_v<T, SetKeyframeValue>) {
            return {{"type", std::is_same_v<T, AddKeyframe> ? "animation_add_keyframe" : "animation_set_keyframe_value"},
                {"track", trackTarget(value.target)}, {"key", animationKey(value.key)}};
        } else if constexpr (std::is_same_v<T, RemoveKeyframe>) {
            return {{"type", "animation_remove_keyframe"}, {"track", trackTarget(value.target)}, {"seconds", value.seconds}};
        } else {
            return {{"type", "animation_move_keyframe"}, {"track", trackTarget(value.target)},
                {"from", value.fromSeconds}, {"to", value.toSeconds}};
        }
    }, command);
}

Json modelCommand(const ModelCommand& command) {
    return std::visit([](const auto& value) -> Json {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, AddPrimitive>) {
            Json result{{"type", "primitive"}, {"kind", primitiveName(value.kind)}, {"name", value.name},
                {"size", vector(value.size)}, {"segments", value.segments}, {"rings", value.rings}};
            if (value.faceUp) result["face_up"] = true;
            return result;
        } else if constexpr (std::is_same_v<T, AddOrganic>) {
            const auto kind = value.kind == OrganicKind::Tree ? "tree" : value.kind == OrganicKind::Rock ? "rock" :
                              value.kind == OrganicKind::Crown ? "crown" : "sweep";
            Json result{{"type","organic"},{"kind",kind},{"name",value.name},{"seed",value.seed},
                        {"sides",value.sides},{"variation",value.variation},{"base",vector(value.base)},{"sink",value.sink}};
            if (value.kind == OrganicKind::Tree || value.kind == OrganicKind::Rock) result["count"] = value.count;
            if (value.size) result["size"] = vector(*value.size);
            if (value.color) result["color"] = vector(*value.color);
            if (value.leaves) result["leaves"] = vector(*value.leaves);
            for (const auto& section : value.sections) {
                const auto& p = section.center;
                result["sections"].push_back({p.x,p.y,p.z,section.radiusU,section.radiusV});
            }
            return result;
        } else if constexpr (std::is_same_v<T, SelectGeometry>) {
            return {{"type", "select_geometry"}, {"save_as", value.name}, {"mesh", geometry(value.mesh)},
                {"element", elementName(value.kind)}, {"query", geometryQuery(value.query)}};
        } else if constexpr (std::is_same_v<T, TransformGeometry>) {
            auto result = transform(value.transform);
            result["selection"] = value.selection;
            return result;
        } else if constexpr (std::is_same_v<T, SetNodeTransform>) {
            return {{"type", "set_node_transform"}, {"node", value.node}, {"position", vector(value.position)},
                {"degrees", vector(value.degrees)}, {"scale", vector(value.scale)}};
        } else if constexpr (std::is_same_v<T, ExtrudeFaces>) {
            return {{"type", "extrude"}, {"selection", value.selection}, {"offset", vector(value.offset)}};
        } else if constexpr (std::is_same_v<T, InsetFaces>) {
            return {{"type", "inset"}, {"selection", value.selection}, {"fraction", value.fraction}};
        } else if constexpr (std::is_same_v<T, SubdivideFaces>) {
            return {{"type", "subdivide"}, {"selection", value.selection}};
        } else if constexpr (std::is_same_v<T, TriangulateFaces>) {
            return {{"type", "triangulate"}, {"selection", value.selection}};
        } else if constexpr (std::is_same_v<T, DeleteFaces>) {
            return {{"type", "delete_faces"}, {"selection", value.selection}};
        } else if constexpr (std::is_same_v<T, FillFace>) {
            return {{"type", "fill_face"}, {"mesh", geometry(value.mesh)}, {"loop", value.loop}};
        } else if constexpr (std::is_same_v<T, BridgeLoops>) {
            return {{"type", "bridge_loops"}, {"mesh", geometry(value.mesh)}, {"first", value.first}, {"second", value.second}};
        } else if constexpr (std::is_same_v<T, SplitEdges>) {
            return {{"type", "split_edges"}, {"selection", value.selection}, {"fraction", value.fraction}};
        } else if constexpr (std::is_same_v<T, DissolveEdge>) {
            return {{"type", "dissolve_edge"}, {"selection", value.selection}};
        } else if constexpr (std::is_same_v<T, WeldVertices>) {
            return {{"type", "weld_vertices"}, {"selection", value.selection}, {"survivor", value.survivor},
                {"max_distance", value.maxDistance}};
        } else if constexpr (std::is_same_v<T, CollapseEdge>) {
            return {{"type", "collapse_edge"}, {"selection", value.selection}, {"survivor", value.survivor}};
        } else if constexpr (std::is_same_v<T, BevelFaces>) {
            return {{"type", "bevel_faces"}, {"selection", value.selection}, {"inset", value.inset}, {"depth", value.depth}};
        } else if constexpr (std::is_same_v<T, LoopCut>) {
            return {{"type", "loop_cut"}, {"selection", value.selection}};
        } else if constexpr (std::is_same_v<T, BooleanModel>) {
            const auto kind = value.kind == BooleanKind::Union ? "union" :
                value.kind == BooleanKind::Difference ? "difference" : "intersection";
            return {{"type", "boolean"}, {"kind", kind}, {"first", geometry(value.first)},
                {"second", geometry(value.second)}, {"name", value.name}, {"keep_inputs", value.keepInputs}};
        } else if constexpr (std::is_same_v<T, CreateModelMaterial>) {
            return {{"type", "create_material"}, {"name", value.name}, {"color", vector(value.color)}, {"opacity", value.opacity}};
        } else if constexpr (std::is_same_v<T, AssignModelMaterial>) {
            return {{"type", "assign_material"}, {"selection", value.selection}, {"material", geometry(value.material)}};
        } else if constexpr (std::is_same_v<T, RecolorFaces>) {
            return {{"type", "recolor"}, {"selection", value.selection}, {"color", vector(value.color)}};
        } else if constexpr (std::is_same_v<T, RetextureFaces>) {
            Json result={{"type","retexture"},{"selection",value.selection},
                {"texture",value.texture?Json(*value.texture):Json(nullptr)}};
            if (value.prepareNative) result["prepare_native"]=true;
            if (value.fitMissingUvs) result["fit_missing_uvs"]=true;
            return result;
        } else if constexpr (std::is_same_v<T, FlipFaceNormals>) {
            return {{"type", "flip_normals"}, {"selection", value.selection}};
        } else if constexpr (std::is_same_v<T, RecalculateFaceNormals>) {
            return {{"type", "recalculate_normals"}, {"selection", value.selection}};
        } else if constexpr (std::is_same_v<T, DuplicateModelMesh>) {
            return {{"type", "duplicate_mesh"}, {"mesh", geometry(value.mesh)}, {"name", value.name}};
        } else if constexpr (std::is_same_v<T, MergeModelMeshes>) {
            return {{"type", "merge_meshes"}, {"destination", geometry(value.destination)}, {"source", geometry(value.source)}};
        } else if constexpr (std::is_same_v<T, SeparateModelFaces>) {
            return {{"type", "separate_faces"}, {"selection", value.selection}, {"name", value.name}};
        } else if constexpr (std::is_same_v<T, ProjectFaceUvs>) {
            Json result{{"type", "project_uv"}, {"selection", value.selection}, {"axis", value.axis},
                {"units_per_tile", value.unitsPerTile}};
            if (value.fitU) result["fit_u"] = true;
            return result;
        } else if constexpr (std::is_same_v<T, UnwrapFaceUvs>) {
            return {{"type", "unwrap_uv"}, {"selection", value.selection}, {"padding", value.padding}};
        } else if constexpr (std::is_same_v<T, TransformFaceUvs>) {
            return {{"type", "transform_uv"}, {"selection", value.selection}, {"offset", vector(value.offset)},
                {"scale", vector(value.scale)}, {"degrees", value.degrees}};
        } else if constexpr (std::is_same_v<T, DeformGeometry>) {
            return {{"type", "deform"}, {"selection", value.selection}, {"kind", deformName(value.kind)},
                {"amount", value.amount}, {"axis", value.axis}};
        } else if constexpr (std::is_same_v<T, AnimationCommand>) {
            return animationCommand(value);
        } else {
            return {{"type", "decimate"}, {"mesh", geometry(value.mesh)}, {"maximum_faces", value.maximumFaces}};
        }
    }, command);
}

Json commandArray(const CommandSequence& sequence) {
    Json commands = Json::array();
    const auto* modelSubject = std::get_if<ModelTarget>(&sequence.target);
    const auto* frameSubject = std::get_if<animation::FrameTarget>(&sequence.target);
    const auto* definition = std::get_if<DefinitionTarget>(&sequence.target);
    const auto* world = std::get_if<WorldTarget>(&sequence.target);
    for (const auto& command : sequence.commands) {
        if (world) {
            const auto* edit = std::get_if<WorldCommand>(&command);
            if (!edit) throw ForgeError(ErrorKind::Recipe, "World recipe contains a command for another asset family");
            commands.push_back(world_recipe::writeCommand(*edit));
        } else if (definition) {
            const auto* edit = std::get_if<DefinitionCommand>(&command);
            if (!edit) throw ForgeError(ErrorKind::Recipe, "Definition recipe contains a command for another asset family");
            if (edit->values.index() != static_cast<std::size_t>(definition->family)) {
                throw ForgeError(ErrorKind::Recipe, "Definition recipe contains an edit for another definition family");
            }
            commands.push_back({{"type", "definition.set"}, {"fields", definitionFields(*edit)}});
        } else if (modelSubject) {
            const auto* model = std::get_if<ModelCommand>(&command);
            if (!model) throw ForgeError(ErrorKind::Recipe, "Model recipe contains a command for another asset family");
            commands.push_back(modelCommand(*model));
        } else if (frameSubject) {
            const auto* frame = std::get_if<animation::FrameCommand>(&command);
            if (!frame) throw ForgeError(ErrorKind::Recipe, "Frame recipe contains a command for another asset family");
            commands.push_back(frame_recipe::writeCommand(*frame));
        } else {
            const auto* image = std::get_if<ImageCommand>(&command);
            if (!image) throw ForgeError(ErrorKind::Recipe, "Image recipe contains a command for another asset family");
            if (const auto* select = std::get_if<Selection>(&image->action)) commands.push_back(selection(*select));
            else commands.push_back(operation(std::get<ImageOperation>(image->action)));
        }
    }
    return commands;
}

}

std::string CommandWriter::writeCommands(const CommandSequence& sequence) const {
    return commandArray(sequence).dump();
}

std::string CommandWriter::write(const CommandSequence& sequence) const {
    Json subject;
    if (const auto* world = std::get_if<WorldTarget>(&sequence.target)) {
        subject = world_recipe::writeTarget(*world);
    } else if (const auto* definition = std::get_if<DefinitionTarget>(&sequence.target)) {
        if (definition->id && definition->copyFrom) {
            throw ForgeError(ErrorKind::Recipe, "Definition target has both a destination and a duplicate source");
        }
        const auto type = definition->id ? "definition" : definition->copyFrom ? "duplicate_definition" : "new_definition";
        subject = {{"type", type},
                   {"family", definitionFamilyName(definition->family)}};
        if (definition->id) subject["id"] = *definition->id;
        if (definition->copyFrom) subject["source_id"] = *definition->copyFrom;
    } else if (const auto* modelSubject = std::get_if<ModelTarget>(&sequence.target)) {
        subject = modelTarget(*modelSubject);
    } else if (const auto* frameSubject = std::get_if<animation::FrameTarget>(&sequence.target)) {
        subject = frame_recipe::writeTarget(*frameSubject);
    } else {
        subject = target(std::get<ImageTarget>(sequence.target));
    }
    return Json{{"format", "eldoria.forge"}, {"version", 1}, {"target", std::move(subject)},
                {"commands", commandArray(sequence)}}.dump(2) + "\n";
}

void CommandWriter::save(const std::filesystem::path& file, const CommandSequence& sequence) const {
    const auto encoded = write(sequence);
    std::ofstream output(file, std::ios::binary);
    output << encoded;
    output.close();
    if (!output) throw ForgeError(ErrorKind::Recipe, "Cannot write recipe: " + file.string());
}

}
