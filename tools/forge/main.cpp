#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "DiagnosticsCommands.h"
#include "diagnostics/Telemetry.h"
#include "FrameCommands.h"
#include "LiveCommands.h"
#include "CaptureCommands.h"
#include "InspectionCommands.h"
#include "ModelCommands.h"
#include "ProceduralCommands.h"
#include "DefinitionCommands.h"
#include "WorldCommands.h"
#include "command/CommandCatalogue.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "image/ImageSession.h"
#include "publication/PublicationPlan.h"
#include "world/region/WorldRevisions.h"
#include "image/PngWriter.h"

namespace {
namespace diag = eld::forge::diagnostics;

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

int run(int argc, char** argv) {
    if (argc >= 2 && std::string_view(argv[1]) == "diagnostics") {
        return runDiagnosticsCommands(std::span(argv + 2, static_cast<std::size_t>(argc - 2)));
    }
    if (argc >= 2 && std::string_view(argv[1]) == "live") {
        return runLiveCommands(std::span(argv + 2, static_cast<std::size_t>(argc - 2)));
    }
    if (argc == 2 && std::string_view(argv[1]) == "catalogue") {
        std::cout << CommandCatalogue{}.json() << '\n';
        return 0;
    }
    if (argc >= 3) {
        const std::span args(argv+3,static_cast<std::size_t>(argc-3));
        if (const auto result = runInspectionCommands(argv[1],argv[2],args)) return *result;
        if (const auto result = runCaptureCommands(argv[1],argv[2],args)) return *result;
        if (const auto result = runProceduralCommands(argv[2],args)) return *result;
    }
    if (argc < 4) {
        throw ForgeError(ErrorKind::Recipe, "Usage: forge CACHE inspect|sample|preview|validate|execute|commit|export RECIPE [arguments]");
    }
    const std::string_view action = argv[2];

    if (action == "adopt-registration") {
        if (argc != 6 && argc != 8) {
            throw ForgeError(ErrorKind::Recipe,
                "Usage: forge CACHE adopt-registration WORKSPACE REVISION STAGE [X Y]");
        }

        std::optional<eld::world::TilePosition> spawn;

        if (argc == 8) {
            const auto x = number(argv[6]);
            const auto y = number(argv[7]);

            if (x >= 16384 || y >= 16384) {
                throw ForgeError(ErrorKind::Recipe,
                    "Invalid spawn tile");
            }

            spawn = eld::world::TilePosition{
                static_cast<int>(x),
                static_cast<int>(y),
                0
            };
        }

        WorldRevisions workspace(argv[3], argv[1], argv[4]);
        std::cout << workspace.adoptRegistration(argv[5], spawn) << '\n';
        return 0;
    }

    if (action == "validate-plan" || action == "inspect-plan" || action == "publish-plan") {
        const auto plan = PublicationPlan::load(argv[3]);
        const eld::cache::Cache cache(argv[1]);
        if (action == "validate-plan" && argc == 4) {
            std::cout << nlohmann::json{{"source_snapshot", plan.validate(cache)}}.dump() << '\n';
        } else if (action == "inspect-plan" && argc == 4) {
            const auto output = writePublicationResult(plan.inspect(cache, {}), false);
            if (diag::Operation::enabled()) diag::Operation::publication(json::parse(output));
            std::cout << output << '\n';
        } else if (action == "publish-plan" && argc <= 6) {
            const auto source = argc >= 5 ? std::optional<std::string_view>{argv[4]} : std::nullopt;
            const auto candidate = argc == 6 ? std::optional<std::string_view>{argv[5]} : std::nullopt;
            std::cout << writePublicationResult(plan.publish(cache, source, candidate)) << '\n';
        } else {
            throw ForgeError(ErrorKind::Recipe, "Unexpected publication plan arguments");
        }
        return 0;
    }
    CommandReader reader;
    auto sequence = reader.load(argv[3]);
    if (std::holds_alternative<DefinitionTarget>(sequence.target)) {
        return runDefinitionCommands(argv[1], action, std::move(sequence), std::span(argv + 4, static_cast<std::size_t>(argc - 4)));
    }
    if (std::holds_alternative<WorldTarget>(sequence.target)) {
        return runWorldCommands(argv[1], action, std::move(sequence),
                                std::span(argv + 4, static_cast<std::size_t>(argc - 4)));
    }
    if (std::holds_alternative<ModelTarget>(sequence.target)) {
        return runModelCommands(argv[1], action, sequence, std::span(argv + 4, static_cast<std::size_t>(argc - 4)));
    }
    if (std::holds_alternative<eld::forge::animation::FrameTarget>(sequence.target)) {
        return runFrameCommands(argv[1], action, std::move(sequence),
            std::span(argv + 4, static_cast<std::size_t>(argc - 4)));
    }
    eld::graphics::ImageCompileOptions compile;
    PreviewOptions preview;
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
    const std::string_view mode = argc >= 2 ? argv[1] : "";
    auto directory = argc >= 3 && mode != "diagnostics" && mode != "live"
        ? diag::standaloneDiagnosticsDirectory() : std::filesystem::path{};
    if (!directory.empty()) {
        // An explicitly configured diagnostic stream still cannot write into
        // the native cache. Configuration failures leave the CLI usable.
        std::error_code error;
        const auto source = std::filesystem::weakly_canonical(argv[1], error);
        const auto destination = std::filesystem::weakly_canonical(directory, error);
        const auto relative = destination.lexically_relative(source);
        if (error || (!relative.empty() && *relative.begin() != "..")) directory.clear();
    }
    diag::Telemetry telemetry(directory);
    diag::Operation diagnostic(telemetry, telemetry.identify(), diag::Source::Standalone,
                               {{"op",argc >= 3 ? argv[2] : "unknown"}});
    if (diagnostic.active()) {
        try {
            diagnostic.result("build",diag::buildInformation());
            if (const char* agent = std::getenv("ELDORIA_FORGE_DIAGNOSTICS_AGENT")) diag::Operation::agent(agent);
        } catch (...) {}
    }
    try {
        const auto result = run(argc, argv);
        if (result == 0) diagnostic.finish({{"ok",true}});
        else diagnostic.failure("operation");
        return result;
    } catch (const ForgeError& error) {
        diagnostic.failure(category(error.kind()),error.what());
        std::cerr << json{{"category", category(error.kind())}, {"message", error.what()}}.dump() << '\n';
    } catch (const json::exception& error) {
        diagnostic.failure("recipe",error.what());
        std::cerr << json{{"category", "recipe"}, {"message", error.what()}}.dump() << '\n';
    } catch (const std::exception& error) {
        diagnostic.failure("io",error.what());
        std::cerr << json{{"category", "io"}, {"message", error.what()}}.dump() << '\n';
    }
    return 1;
}
