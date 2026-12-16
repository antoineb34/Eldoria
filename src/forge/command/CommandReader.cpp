#include "command/CommandReader.h"

#include <algorithm>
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
        CommandSequence result{target(value.at("target")), {}};
        const auto& commands = value.at("commands");
        if (!commands.is_array() || commands.size() > MaxCommands) bad("Invalid recipe command count");
        for (const auto& entry : commands) {
            const auto type = text(entry.at("type"));
            if (type.starts_with("select_")) {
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
    if (auto* imported = std::get_if<ImportedImage>(&std::get<ImageTarget>(sequence.target))) {
        if (imported->file.is_relative()) imported->file = std::filesystem::absolute(file.parent_path() / imported->file).lexically_normal();
    }
    return sequence;
}

}
