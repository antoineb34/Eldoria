#include "command/CommandWriter.h"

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

}

std::string CommandWriter::write(const CommandSequence& sequence) const {
    Json commands = Json::array();
    for (const auto& command : sequence.commands) {
        const auto& image = std::get<ImageCommand>(command);
        if (const auto* select = std::get_if<Selection>(&image.action)) commands.push_back(selection(*select));
        else commands.push_back(operation(std::get<ImageOperation>(image.action)));
    }
    return Json{{"format", "eldoria.forge"}, {"version", 1},
                {"target", target(std::get<ImageTarget>(sequence.target))},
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
