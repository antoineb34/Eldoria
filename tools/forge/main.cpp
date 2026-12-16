#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string_view>

#include <nlohmann/json.hpp>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "image/ImageSession.h"
#include "image/PngWriter.h"
#include "model/ModelSession.h"
#include "model/ModelWriter.h"
#include "render/backend/software/SoftwareRenderer.h"

namespace {

using nlohmann::json;
using namespace eld::forge;

std::uint32_t number(std::string_view word) {
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), value);
    if (error != std::errc{} || end != word.data() + word.size()) throw ForgeError(ErrorKind::Recipe, "Expected a nonnegative integer");
    return value;
}

std::string_view category(ErrorKind kind) {
    switch (kind) {
        case ErrorKind::Recipe: return "recipe";
        case ErrorKind::Target: return "target";
        case ErrorKind::Selection: return "selection";
        case ErrorKind::Operation: return "operation";
        case ErrorKind::Compilation: return "compilation";
        case ErrorKind::Conflict: return "conflict";
        case ErrorKind::Publication: return "publication";
    }
    return "unknown";
}

json bounds(const std::optional<Rectangle>& value) {
    if (!value) return nullptr;
    return {value->origin.x, value->origin.y, value->width, value->height};
}

json inspect(const ImageAnalysis& analysis) {
    json result{{"width", analysis.width}, {"height", analysis.height},
                {"transparent", analysis.transparent}, {"translucent", analysis.translucent}};
    auto& colours = result["histogram"] = json::array();
    for (const auto& [colour, count] : analysis.histogram) colours.push_back({{"rgba32", colour}, {"count", count}});
    auto& selections = result["selections"] = json::object();
    for (const auto& [name, info] : analysis.selections) selections[name] = {{"count", info.first}, {"bounds", bounds(info.second)}};
    if (analysis.canvasWidth) {
        result["canvas"] = {*analysis.canvasWidth, *analysis.canvasHeight};
        result["transparent_index"] = *analysis.transparentIndex;
        result["palette_rgb24"] = analysis.palette;
        auto& frames = result["frames"] = json::array();
        for (const auto& frame : analysis.frames) {
            frames.push_back({{"width", frame.width}, {"height", frame.height},
                {"offset", {frame.offsetX, frame.offsetY}},
                {"order", frame.order == eld::assets::image::PixelOrder::RowMajor ? "row_major" : "column_major"}});
        }
    }
    if (analysis.floorReferences) result["floor_references"] = *analysis.floorReferences;
    return result;
}

PreviewKind previewKind(std::string_view input) {
    if (input == "original") return PreviewKind::Original;
    if (input == "modified") return PreviewKind::Modified;
    if (input == "side-by-side") return PreviewKind::SideBySide;
    if (input == "difference") return PreviewKind::Difference;
    if (input == "enlarged") return PreviewKind::Enlarged;
    if (input == "palette") return PreviewKind::Palette;
    if (input == "tiled") return PreviewKind::Tiled;
    if (input == "sheet") return PreviewKind::Sheet;
    throw ForgeError(ErrorKind::Recipe, "Unknown preview kind");
}

int modelAction(const eld::cache::Cache& cache, const CommandSequence& sequence,
                std::string_view action, const std::vector<std::string_view>& arguments, bool compiled) {
    using namespace eld;
    assets::model::ModelStore models(cache);
    assets::image::TextureStore images(cache);
    graphics::TextureLibrary textures(images);
    ModelSession session(models, images, std::get<ModelTarget>(sequence.target));
    CommandExecutor{}.execute(session, sequence);
    const auto count = [&](std::size_t expected) {
        if (arguments.size() != expected) {
            throw ForgeError(ErrorKind::Recipe, "Wrong number of arguments for model " + std::string(action));
        }
    };
    if (action == "commit") {
        count(0);
        std::cout << json{{"model_id", session.commit()}}.dump(2) << '\n';
    } else if (action == "validate") {
        count(0);
        const auto validation = session.validate();
        json errors = json::array();
        for (const auto& error : validation.errors) errors.push_back(error.message);
        std::cout << json{{"valid", validation.valid()}, {"errors", errors}}.dump(2) << '\n';
        return validation.valid() ? 0 : 2;
    } else if (action == "export" || action == "execute") {
        count(1);
        graphics::ModelWriter{}.write(arguments.front(), session.document());
    } else if (action == "preview") {
        count(1);
        const auto model = session.preview(graphics::ModelBuilder(textures), compiled);
        render::RenderScene scene;
        scene.camera.viewportWidth = 512;
        scene.camera.viewportHeight = 512;
        if (model->bounds) {
            const auto& bounds = *model->bounds;
            const auto center = (bounds.minimum + bounds.maximum) * 0.5f;
            const auto distance = std::max(1.0f, (bounds.maximum - bounds.minimum).length() * 1.6f);
            scene.camera.position = center - math::Vec3{0, 0, distance};
        }
        scene.objects.push_back({.model = model});
        const auto frame = render::SoftwareRenderer{}.render(scene, {30, 32, 36, 255});
        graphics::RgbaImage image{512, 512, {}};
        for (const auto pixel : std::span(frame.color().data(), 512 * 512)) {
            image.pixels.push_back({pixel.red, pixel.green, pixel.blue, pixel.alpha});
        }
        graphics::PngWriter{}.write(arguments.front(), image);
    } else if (action == "inspect") {
        count(0);
        const auto& document = session.document();
        json meshes = json::array();
        for (const auto& [id, mesh] : document.meshes) {
            meshes.push_back({{"id", id}, {"vertices", mesh.vertices.size()}, {"edges", mesh.edges.size()},
                              {"faces", mesh.faces.size()}});
        }
        json results = json::object();
        for (const auto& [name, result] : session.results()) {
            json entry = json::object();
            if (result.mesh) entry["mesh"] = *result.mesh;
            if (result.node) entry["node"] = *result.node;
            if (result.material) entry["material"] = *result.material;
            if (!result.createdMeshes.empty()) entry["created_meshes"] = result.createdMeshes;
            if (!result.createdNodes.empty()) entry["created_nodes"] = result.createdNodes;
            if (result.selection) {
                entry["mesh"] = result.selection->mesh;
                entry["elements"] = result.selection->ids;
            }
            results[name] = std::move(entry);
        }
        std::cout << json{{"meshes", meshes}, {"results", results}}.dump(2) << '\n';
    } else {
        throw ForgeError(ErrorKind::Recipe, "Unknown Forge model action");
    }
    return 0;
}

int run(int argc, char** argv) {
    if (argc < 4) {
        throw ForgeError(ErrorKind::Recipe, "Usage: forge CACHE inspect|sample|preview|validate|execute|commit|export RECIPE [arguments]");
    }
    const std::string_view action = argv[2];
    CommandReader reader;
    auto sequence = reader.load(argv[3]);
    eld::graphics::ImageCompileOptions compile;
    PreviewOptions preview;
    bool compiledModelPreview = false;
    auto bounds = eld::graphics::ImageBounds::Frame;
    std::vector<std::string_view> arguments;
    for (int i = 4; i < argc; ++i) {
        const std::string_view flag = argv[i];
        const auto value = [&]() -> std::string_view {
            if (++i == argc) throw ForgeError(ErrorKind::Recipe, "Option needs a value");
            return argv[i];
        };
        if (flag == "--append") sequence.append(reader.load(value()));
        else if (flag == "--quantize") compile.palette = eld::graphics::PalettePolicy::Quantize;
        else if (flag == "--discard-transparent-rgb") compile.transparentRgb = eld::graphics::TransparentRgbPolicy::Discard;
        else if (flag == "--resize-canvas") compile.resizeCanvas = true;
        else if (flag == "--row-major") compile.order = eld::assets::image::PixelOrder::RowMajor;
        else if (flag == "--column-major") compile.order = eld::assets::image::PixelOrder::ColumnMajor;
        else if (flag == "--grid") preview.grid = true;
        else if (flag == "--compiled") compiledModelPreview = true;
        else if (flag == "--canvas") bounds = eld::graphics::ImageBounds::Canvas;
        else if (flag == "--alpha-threshold") {
            const auto threshold = number(value());
            if (!threshold || threshold > 255) throw ForgeError(ErrorKind::Recipe, "Alpha threshold must be between 1 and 255");
            compile.alphaThreshold = static_cast<std::uint8_t>(threshold);
        } else if (flag == "--scale") {
            const auto scale = number(value());
            if (!scale || scale > 32) throw ForgeError(ErrorKind::Recipe, "Preview scale must be between 1 and 32");
            preview.scale = static_cast<std::uint16_t>(scale);
        } else if (flag.starts_with("--")) throw ForgeError(ErrorKind::Recipe, "Unknown option: " + std::string(flag));
        else arguments.push_back(flag);
    }

    if (action == "canonicalize" && arguments.size() == 1) {
        CommandWriter{}.save(arguments.front(), sequence);
        return 0;
    }
    if (std::holds_alternative<ModelTarget>(sequence.target)) {
        return modelAction(eld::cache::Cache(argv[1]), sequence, action, arguments, compiledModelPreview);
    }
    const auto argcFor = [&](std::size_t count) {
        if (arguments.size() != count) throw ForgeError(ErrorKind::Recipe, "Wrong number of arguments for " + std::string(action));
    };
    ImageSession session(eld::cache::Cache(argv[1]), std::get<ImageTarget>(sequence.target));
    CommandExecutor{}.execute(session, sequence);
    if (action == "inspect") {
        argcFor(0);
        std::cout << inspect(session.inspect()).dump(2) << '\n';
    } else if (action == "sample") {
        argcFor(2);
        const auto pixel = session.sample({number(arguments[0]), number(arguments[1])});
        std::cout << json::array({pixel.red, pixel.green, pixel.blue, pixel.alpha}).dump() << '\n';
    } else if (action == "execute" || action == "export") {
        argcFor(1);
        session.exportPng(arguments.front(), bounds);
        std::cout << inspect(session.inspect()).dump(2) << '\n';
    } else if (action == "preview") {
        argcFor(2);
        preview.kind = previewKind(arguments[0]);
        const auto image = session.preview(preview, compile);
        eld::graphics::PngWriter{}.write(arguments[1], image.pixels);
        std::cout << image.metadata;
    } else if (action == "validate") {
        argcFor(0);
        const auto validation = session.validate(compile);
        if (!validation.valid()) {
            json errors = json::array();
            for (const auto& error : validation.errors) errors.push_back({{"category", category(error.kind)}, {"message", error.message}});
            std::cout << json{{"valid", false}, {"errors", errors}}.dump(2) << '\n';
            return 2;
        }
        const auto result = session.compile(compile);
        std::cout << json{{"valid", true}, {"original_colours", result.originalColours},
                          {"resulting_colours", result.resultingColours}, {"quantized", result.quantized},
                          {"max_colour_error", result.maxColourError}, {"mean_colour_error", result.meanColourError},
                          {"layout_changes", result.layoutChanges}, {"transparency_changes", result.transparencyChanges},
                          {"changed_transparency_from_original", result.changedTransparencyFromOriginal},
                          {"warnings", result.warnings}}.dump(2) << '\n';
    } else if (action == "commit" || action == "duplicate") {
        if (action == "duplicate") {
            if (arguments.empty()) session.duplicate(NewTexture{});
            else if (arguments.size() == 2 && (arguments[0] == "media" || arguments[0] == "title")) {
                session.duplicate(NewSprite{arguments[0] == "title" ? eld::assets::image::SpriteArchive::Title :
                                                                     eld::assets::image::SpriteArchive::Media,
                                            std::string(arguments[1])});
            } else throw ForgeError(ErrorKind::Recipe, "Duplicate takes an optional sprite archive and name");
        } else argcFor(0);
        const auto result = session.commit(compile);
        const auto identity = json::parse(CommandWriter{}.write(CommandSequence{result.identity, {}})).at("target");
        std::cout << json{{"target", identity}, {"store_refreshed", result.storeRefreshed},
                          {"invalidate_texture", result.invalidateTexture ? json(*result.invalidateTexture) : json(nullptr)},
                          {"rebuild", result.rebuild}}.dump(2) << '\n';
    } else {
        throw ForgeError(ErrorKind::Recipe, "Unknown Forge action");
    }
    return 0;
}

}

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const ForgeError& error) {
        std::cerr << json{{"category", category(error.kind())}, {"message", error.what()}}.dump() << '\n';
    } catch (const std::exception& error) {
        std::cerr << json{{"category", "io"}, {"message", error.what()}}.dump() << '\n';
    }
    return 1;
}
