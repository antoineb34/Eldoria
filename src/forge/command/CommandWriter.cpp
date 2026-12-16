#include "command/CommandWriter.h"

#include <array>
#include <fstream>
#include <type_traits>
#include <nlohmann/json.hpp>

#include "session/Validation.h"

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
                result = {{"type", "import"}, {"file", value.file.generic_string()}};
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
        } else {
            return {{"type", "reorder_frames"}, {"order", op.order}};
        }
    }, command);
}

Json target(const ModelTarget& model) {
    if (const auto* cached = std::get_if<CachedModel>(&model)) {
        return {{"type", "model.cache"}, {"id", cached->id}};
    }
    if (const auto* imported = std::get_if<ImportedModel>(&model)) {
        return {{"type", "model.import"}, {"file", imported->file.generic_string()}};
    }
    return {{"type", "model.new"}};
}

Json vector2(math::Vec2 v) { return {v.x, v.y}; }
Json vector3(math::Vec3 v) { return {v.x, v.y, v.z}; }

std::string_view elementName(ModelElement element) {
    switch (element) {
        case ModelElement::Vertex: return "vertex";
        case ModelElement::Edge: return "edge";
        case ModelElement::Face: return "face";
    }
    throw ForgeError(ErrorKind::Recipe, "Invalid model element");
}

Json modelCommand(const ModelCommand& command) {
    namespace c = model_command;
    auto result = std::visit([](const auto& op) -> Json {
        using T = std::decay_t<decltype(op)>;
        if constexpr (std::is_same_v<T, CreatePrimitive>) {
            constexpr std::array names{"cube", "plane", "sphere", "cylinder", "cone", "torus"};
            return {{"type", std::string("model.primitive.") + names.at(static_cast<unsigned>(op.shape))},
                    {"size", vector3(op.size)}, {"position", vector3(op.position)},
                    {"segments", op.segments}, {"rings", op.rings}, {"tube_radius", op.tubeRadius}};
        } else if constexpr (std::is_same_v<T, c::SelectElements>) {
            return {{"type", "model.select.elements"}, {"mesh", op.mesh}, {"element", elementName(op.element)}, {"ids", op.ids}};
        } else if constexpr (std::is_same_v<T, c::SelectByBounds>) {
            return {{"type", "model.select.bounds"}, {"mesh", op.mesh}, {"element", elementName(op.element)},
                    {"minimum", vector3(op.minimum)}, {"maximum", vector3(op.maximum)}};
        } else if constexpr (std::is_same_v<T, c::SelectByMaterial>) {
            return {{"type", "model.select.material"}, {"mesh", op.mesh}, {"material", op.material}};
        } else if constexpr (std::is_same_v<T, c::SelectConnected>) {
            return {{"type", "model.select.connected"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::Translate>) {
            return {{"type", "model.transform.translate"}, {"target", op.target}, {"displacement", vector3(op.displacement)}};
        } else if constexpr (std::is_same_v<T, c::Rotate>) {
            return {{"type", "model.transform.rotate"}, {"target", op.target}, {"axis", vector3(op.axis)},
                    {"pivot", vector3(op.pivot)}, {"radians", op.radians}};
        } else if constexpr (std::is_same_v<T, c::Scale>) {
            return {{"type", "model.transform.scale"}, {"target", op.target}, {"factors", vector3(op.factors)},
                    {"pivot", vector3(op.pivot)}};
        } else if constexpr (std::is_same_v<T, c::Mirror>) {
            return {{"type", "model.transform.mirror"}, {"target", op.target}, {"normal", vector3(op.normal)},
                    {"point", vector3(op.point)}};
        } else if constexpr (std::is_same_v<T, c::Align>) {
            return {{"type", "model.transform.align"}, {"target", op.target}, {"axis", op.axis}, {"position", op.position}};
        } else if constexpr (std::is_same_v<T, c::Collapse>) {
            return {{"type", "model.topology.collapse"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::Weld>) {
            return {{"type", "model.topology.weld"}, {"selection", op.selection}, {"distance", op.distance}};
        } else if constexpr (std::is_same_v<T, c::Dissolve>) {
            return {{"type", "model.topology.dissolve"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::Split>) {
            return {{"type", "model.topology.split"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::Bridge>) {
            return {{"type", "model.topology.bridge"}, {"first", op.first}, {"second", op.second}, {"offset", op.offset}};
        } else if constexpr (std::is_same_v<T, c::LoopCut>) {
            return {{"type", "model.topology.loop_cut"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::Inset>) {
            return {{"type", "model.topology.inset"}, {"selection", op.selection}, {"width", op.width}};
        } else if constexpr (std::is_same_v<T, c::Subdivide>) {
            return {{"type", "model.topology.subdivide"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::Bevel>) {
            return {{"type", "model.topology.bevel"}, {"selection", op.selection}, {"width", op.width}};
        } else if constexpr (std::is_same_v<T, c::Fill>) {
            return {{"type", "model.topology.fill"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::Extrude>) {
            return {{"type", "model.topology.extrude"}, {"selection", op.selection}, {"displacement", vector3(op.displacement)}};
        } else if constexpr (std::is_same_v<T, c::Triangulate>) {
            return {{"type", "model.topology.triangulate"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::DeleteFaces>) {
            return {{"type", "model.topology.delete_faces"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::MergeMeshes>) {
            return {{"type", "model.mesh.merge"}, {"targets", op.targets}};
        } else if constexpr (std::is_same_v<T, c::SeparateMesh>) {
            return {{"type", "model.mesh.separate"}, {"mesh", op.mesh}};
        } else if constexpr (std::is_same_v<T, c::RecalculateNormals>) {
            return {{"type", "model.mesh.recalculate_normals"}, {"selection", op.selection}, {"smooth", op.smooth}};
        } else if constexpr (std::is_same_v<T, c::FlipNormals>) {
            return {{"type", "model.mesh.flip_normals"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::DuplicateMesh>) {
            return {{"type", "model.mesh.duplicate"}, {"mesh", op.mesh}};
        } else if constexpr (std::is_same_v<T, c::Recolor>) {
            return {{"type", "model.material.recolour"}, {"selection", op.selection}, {"colour", vector3(op.color)}};
        } else if constexpr (std::is_same_v<T, c::Retexture>) {
            return {{"type", "model.material.retexture"}, {"selection", op.selection}, {"texture", op.texture}};
        } else if constexpr (std::is_same_v<T, c::BooleanSolid>) {
            constexpr std::array names{"model.boolean.union", "model.boolean.difference", "model.boolean.intersection"};
            return {{"type", names.at(static_cast<unsigned>(op.operation))}, {"first", op.first}, {"second", op.second}};
        } else if constexpr (std::is_same_v<T, c::Bend>) {
            return {{"type", "model.deform.bend"}, {"selection", op.selection}, {"axis", op.axis},
                    {"pivot", vector3(op.pivot)}, {"rate", op.curvature}};
        } else if constexpr (std::is_same_v<T, c::Twist>) {
            return {{"type", "model.deform.twist"}, {"selection", op.selection}, {"axis", op.axis},
                    {"pivot", vector3(op.pivot)}, {"rate", op.radiansPerUnit}};
        } else if constexpr (std::is_same_v<T, c::Taper>) {
            return {{"type", "model.deform.taper"}, {"selection", op.selection}, {"axis", op.axis},
                    {"pivot", vector3(op.pivot)}, {"rate", op.rate}};
        } else if constexpr (std::is_same_v<T, c::Decimate>) {
            return {{"type", "model.deform.decimate"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::Inflate>) {
            return {{"type", "model.deform.inflate"}, {"selection", op.selection}, {"distance", op.distance}};
        } else if constexpr (std::is_same_v<T, c::Smooth>) {
            return {{"type", "model.deform.smooth"}, {"selection", op.selection}, {"amount", op.amount},
                    {"iterations", op.iterations}};
        } else if constexpr (std::is_same_v<T, c::ProjectUv>) {
            return {{"type", "model.uv.project"}, {"selection", op.selection}, {"axis", op.axis}, {"units_per_tile", op.unitsPerTile}};
        } else if constexpr (std::is_same_v<T, c::UnwrapUv>) {
            return {{"type", "model.uv.unwrap"}, {"selection", op.selection}};
        } else if constexpr (std::is_same_v<T, c::TranslateUv>) {
            return {{"type", "model.uv.translate"}, {"selection", op.selection}, {"offset", vector2(op.offset)}};
        } else if constexpr (std::is_same_v<T, c::RotateUv>) {
            return {{"type", "model.uv.rotate"}, {"selection", op.selection}, {"pivot", vector2(op.pivot)},
                    {"radians", op.radians}};
        } else if constexpr (std::is_same_v<T, c::ScaleUv>) {
            return {{"type", "model.uv.scale"}, {"selection", op.selection}, {"factors", vector2(op.factors)},
                    {"pivot", vector2(op.pivot)}};
        } else if constexpr (std::is_same_v<T, c::CreateMaterial>) {
            return {{"type", "model.material.create"}, {"colour", vector3(op.color)}, {"opacity", op.opacity}};
        } else {
            return {{"type", "model.material.assign"}, {"selection", op.selection}, {"material", op.material}};
        }
    }, command.action);
    if (!command.saveAs.empty()) result["save_as"] = command.saveAs;
    return result;
}

}

std::string CommandWriter::write(const CommandSequence& sequence) const {
    Json commands = Json::array();
    const bool model = std::holds_alternative<ModelTarget>(sequence.target);
    for (const auto& command : sequence.commands) {
        if (model) {
            const auto* typed = std::get_if<ModelCommand>(&command);
            if (!typed) throw ForgeError(ErrorKind::Recipe, "Image command in a model recipe");
            commands.push_back(modelCommand(*typed));
        } else {
            const auto* image = std::get_if<ImageCommand>(&command);
            if (!image) throw ForgeError(ErrorKind::Recipe, "Model command in an image recipe");
            if (const auto* select = std::get_if<Selection>(&image->action)) commands.push_back(selection(*select));
            else commands.push_back(operation(std::get<ImageOperation>(image->action)));
        }
    }
    return Json{{"format", "eldoria.forge"}, {"version", 1},
                {"target", std::visit([](const auto& input) { return target(input); }, sequence.target)},
                {"commands", std::move(commands)}}.dump(2) + "\n";
}

void CommandWriter::save(const std::filesystem::path& file, const CommandSequence& sequence) const {
    const auto encoded = write(sequence);
    std::ofstream output(file, std::ios::binary);
    output << encoded;
    output.close();
    if (!output) throw ForgeError(ErrorKind::Recipe, "Cannot write recipe: " + file.string());
}

}
