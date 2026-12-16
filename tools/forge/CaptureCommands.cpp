#include "CaptureCommands.h"

#include <cmath>
#include <algorithm>
#include <bit>
#include <fstream>
#include <iostream>
#include <limits>

#include <nlohmann/json.hpp>

#include "QueryArguments.h"
#include "capture/DraftCheckpoint.h"
#include "capture/ImageComparison.h"
#include "capture/SceneCapture.h"
#include "capture/WorldDiagnostics.h"
#include "command/CommandReader.h"
#include "diagnostics/Telemetry.h"
#include "command/CommandWriter.h"
#include "graphics/image/PngReader.h"
#include "graphics/image/PngWriter.h"
#include "inspection/WorldInspection.h"
#include "model/ModelSession.h"
#include "publication/PublicationPlan.h"

namespace {
using namespace eld;
using namespace eld::forge;
using nlohmann::json;


json readJson(const std::filesystem::path& path, std::uintmax_t maxSize) {
    if (std::filesystem::file_size(path) > maxSize) throw ForgeError(ErrorKind::Recipe,"JSON input is too large");
    std::ifstream input(path);
    if (!input) throw ForgeError(ErrorKind::Recipe,"Unable to read JSON input");
    return json::parse(input);
}

void writeJson(const std::filesystem::path& path, const json& value) {
    std::ofstream file(path);
    file << value.dump(2) << '\n';
    file.close();
    if (!file) throw std::runtime_error("Unable to write JSON artifact: "+path.string());
}

std::filesystem::path artifact(const std::filesystem::path& prefix, std::string_view suffix) {
    return prefix.string()+std::string(suffix);
}

template<class T>
T unsignedField(const json& value, std::string_view key, T maximum) {
    const auto& node = value.at(key);
    if (!node.is_number_unsigned() || node.get<std::uint64_t>() > maximum) {
        throw ForgeError(ErrorKind::Recipe,"Invalid numeric field: "+std::string(key));
    }
    return node.get<T>();
}

void writeDepth(const std::filesystem::path& path, const CaptureResult& result) {
    // Standard portable float map, RGB channels not needed. Store native order
    // explicitly via the signed scale and bottom-up rows prescribed by PFM.
    std::ofstream file(path,std::ios::binary);
    file << "Pf\n" << result.color.width << ' ' << result.color.height << '\n'
         << (std::endian::native == std::endian::little ? "-1.0\n" : "1.0\n");
    for (auto y = result.color.height; y-- > 0;) {
        file.write(reinterpret_cast<const char*>(result.linearDepth.data()+std::size_t(y)*result.color.width),
                   result.color.width*sizeof(float));
    }
    file.close();
    if (!file) throw std::runtime_error("Unable to write depth image");
}

json sceneQuery(const cache::Cache& cache, const CommandSequence& recipe, std::string revision,
                std::string_view action, std::span<char*> args, int defaultPlane = 0,
                const std::function<void()>& verifySource = {}) {
    const auto expected = action == "capture" ? 3 : action == "capture-pick" ? 4 : 5;
    if (args.size() != static_cast<std::size_t>(expected)) throw ForgeError(ErrorKind::Recipe,"Wrong capture argument count");
    const auto spec = readJson(args[1],64*1024);
    if (forge::diagnostics::Operation::enabled()) forge::diagnostics::Operation::parameters(spec);
    auto options = parseCaptureRequest(spec);
    std::optional<WorldInspection> world;
    CaptureScene scene;
    std::uint16_t region = 0;
    int plane = 0;
    if (const auto* target = std::get_if<WorldTarget>(&recipe.target)) {
        if (target->regions.empty()) throw ForgeError(ErrorKind::Target,"Capture recipe has no regions");
        region = spec.contains("region") ? unsignedField<std::uint16_t>(spec,"region",65535) : target->regions.front();
        plane = spec.contains("plane") ? unsignedField<int>(spec,"plane",3) : defaultPlane;
        world.emplace(cache,recipe);
        scene = worldCaptureScene(cache,*world,region,plane,revision);
        std::optional<world::TerrainLayerPosition> focus;
        if (spec.contains("focus_tile")) {
            const auto& tile = spec.at("focus_tile");
            focus = {unsignedField<int>(tile,"x",16383),unsignedField<int>(tile,"y",16383),
                     unsignedField<int>(tile,"source_plane",3)};
        }
        if (spec.contains("focus_placement")) {
            if (focus) throw ForgeError(ErrorKind::Recipe,"Choose one world capture focus");
            const auto id = queryNumber<std::uint64_t>(spec.at("focus_placement").get<std::string>());
            const auto placement = world->session().find(static_cast<PlacementId>(id));
            if (!placement) throw ForgeError(ErrorKind::Target,"Capture placement identity is absent");
            focus = WorldSession::anchor(*placement);
        }
        if (spec.contains("focus_group")) {
            if (focus) throw ForgeError(ErrorKind::Recipe,"Choose one world capture focus");
            const auto id = queryNumber<std::uint64_t>(spec.at("focus_group").get<std::string>());
            const auto& groups = world->session().groups();
            const auto group = groups.find(static_cast<PlacementGroupId>(id));
            if (group == groups.end()) throw ForgeError(ErrorKind::Target,"Capture group identity is absent");
            focus = group->second.pivot;
        }
        if (focus) {
            if (options.focus || options.view == CaptureView::Explicit) {
                throw ForgeError(ErrorKind::Recipe,"World focus requires one preset camera target");
            }
            const auto sampled = world->tile(*focus,{.5f,.5f});
            options.focus = math::Vec3{focus->x+.5f-scene.origin->x,sampled.at("world_elevation").get<float>(),
                                       scene.origin->y-focus->y-.5f};
            if (!options.distance) options.distance = 16.f;
        }
    } else if (const auto* target = std::get_if<ModelTarget>(&recipe.target)) {
        ModelSession session(cache,*target);
        session.execute(recipe);
        const auto kind = spec.value("model_preview","editable");
        if (kind != "editable" && kind != "compiled") throw ForgeError(ErrorKind::Recipe,"Invalid model preview kind");
        render::RenderObject object;
        if (spec.contains("animation_clip")) {
            if (kind != "editable") throw ForgeError(ErrorKind::Recipe,"Clip sampling requires editable preview");
            auto preview = session.previewAnimation(NamedGeometry{spec.at("animation_clip").get<std::string>()});
            const auto time = spec.value("animation_time_ms",0.0);
            if (!std::isfinite(time) || time < 0 || time > 1e9) throw ForgeError(ErrorKind::Recipe,"Invalid fixed animation time");
            preview.player.seekMilliseconds(time);
            object = preview.object();
        } else {
            graphics::ModelCompileOptions compile;
            if (const auto found = spec.find("model_compile"); found != spec.end()) {
                compile.quantizeColor = found->value("quantize_color",false);
                compile.quantizeAlpha = found->value("quantize_alpha",false);
                compile.quantizePositions = found->value("quantize_positions",false);
                compile.dropNonNativeAttributes = found->value("drop_non_native_attributes",false);
            }
            object.model = session.preview(kind == "editable" ? ModelPreviewKind::Editable : ModelPreviewKind::Compiled,compile);
        }
        const auto* stored = std::get_if<StoredModel>(target);
        scene = modelCaptureScene(std::move(object),revision,stored ? std::optional{stored->id} : std::nullopt);
    } else throw ForgeError(ErrorKind::Target,"Capture supports world and model recipes");
    if (verifySource) verifySource();
    if (action == "capture-pick") return pickCapture(scene,options,queryNumber<float>(args[2],0,2048),queryNumber<float>(args[3],0,2048));
    if (action == "capture-project") {
        const auto coord = [](const char* arg) { return queryNumber<float>(arg,-100000.f,100000.f); };
        math::Vec3 point{coord(args[2]),coord(args[3]),coord(args[4])};
        if (scene.origin) point = {point.x-scene.origin->x,point.z,scene.origin->y-point.y};
        const auto projected = projectCapture(scene,options,point);
        return {{"revision",revision},{"pixel",projected ? json::array({projected->x,projected->y}) : json(nullptr)},
                {"forward_depth",projected ? json(projected->depth) : json(nullptr)}};
    }
    const auto result = capture(scene,options);
    auto metadata = captureMetadata(scene,options,result);
    metadata["animation_clip"] = spec.value("animation_clip","");
    metadata["animation_time_ms"] = spec.value("animation_time_ms",0.0);
    const auto prefix = std::filesystem::absolute(args[2]);
    const auto colorBytes = result.color.bytes();
    forge::diagnostics::Operation::capture(metadata,colorBytes);
    metadata["color_sha256"] = contentFingerprint({reinterpret_cast<const char*>(colorBytes.data()),colorBytes.size()});
    auto& files = metadata["files"];
    const auto png = [&](std::string_view role, const graphics::RgbaImage& pixels) {
        if (!pixels.width) return;
        const auto file = artifact(prefix,"."+std::string(role)+".png");
        graphics::PngWriter{}.write(file,pixels);
        files[role] = file.string();
    };
    png("color",result.color);
    png("depth",result.depth);
    png("normals",result.normals);
    png("wireframe",result.wireframe);
    png("identification",result.identification);
    if (options.depth) {
        const auto depth = artifact(prefix,".depth.pfm");
        writeDepth(depth,result);
        files["depth_values"] = depth.string();
    }
    const auto outputs = spec.value("outputs",std::vector<std::string>{});
    if (std::ranges::find(outputs,"world_diagnostics") != outputs.end()) {
        if (!world) throw ForgeError(ErrorKind::Target,"World diagnostics require a world recipe");
        const auto source = spec.contains("source_plane") ? unsignedField<int>(spec,"source_plane",3) : plane;
        const auto maps = worldDiagnostics(world->world(),region,source,plane);
        png("elevation",maps.elevation);
        png("surfaces",maps.surfaces);
        png("collision",maps.collision);
        png("footprints",maps.footprints);
        metadata["world_diagnostics"] = {{"region",region},{"source_plane",source},{"movement_plane",plane},
            {"pixels_per_tile",4},{"orientation","north at top"},
            {"elevation_range",{maps.minElevation,maps.maxElevation}},
            {"surfaces","R native underlay, G native overlay, B effective plane"},
            {"collision","red blocked tile; amber blocked cardinal exit; green clear; movement uses World collision"}};
    }
    writeJson(artifact(prefix,".json"),metadata);
    return metadata;
}

json compare(std::span<char*> args) {
    const std::string_view mode(args[0]);
    graphics::PngReader reader;
    graphics::RgbaImage first, second;
    std::optional<graphics::RgbaImage> mask;
    if (mode == "aligned") {
        const auto a = readJson(args[1],64*1024*1024);
        const auto b = readJson(args[2],64*1024*1024);
        if (!compatibleCaptures(a,b) || a.value("animation_clip","") != b.value("animation_clip","") ||
            a.value("animation_time_ms",0.0) != b.value("animation_time_ms",0.0)) {
            throw ForgeError(ErrorKind::Target,"Capture settings differ; use qualitative comparison for unaligned references");
        }
        first = reader.read(std::filesystem::path(a.at("files").at("color").get<std::string>()));
        second = reader.read(std::filesystem::path(b.at("files").at("color").get<std::string>()));
        const auto fingerprint = [](const graphics::RgbaImage& image) {
            const auto bytes = image.bytes();
            return contentFingerprint({reinterpret_cast<const char*>(bytes.data()),bytes.size()});
        };
        if (a.at("color_sha256") != fingerprint(first) || b.at("color_sha256") != fingerprint(second)) {
            throw ForgeError(ErrorKind::Target,"Capture color image does not match its metadata fingerprint");
        }
        if (a.at("dimensions") != json::array({first.width,first.height}) ||
            b.at("dimensions") != json::array({second.width,second.height})) {
            throw ForgeError(ErrorKind::Target,"Capture images do not match their metadata dimensions");
        }
        if (args.size()==5) mask = reader.read(std::filesystem::path(args[4]));
    } else if (mode=="qualitative" && args.size()==4) {
        first = reader.read(std::filesystem::path(args[1]));
        second = reader.read(std::filesystem::path(args[2]));
    } else throw ForgeError(ErrorKind::Recipe,"Expected aligned or qualitative comparison");
    const auto result = compareImages(first,second,mode=="aligned",mask ? &*mask : nullptr);
    const auto side = artifact(args[3],".side-by-side.png");
    graphics::PngWriter{}.write(side,result.sideBySide);
    json output{{"mode",mode},{"side_by_side",side.string()}};
    if (result.aligned) {
        const auto difference = artifact(args[3],".difference.png");
        graphics::PngWriter{}.write(difference,result.difference);
        output.update(json{{"difference",difference.string()},{"compared_pixels",result.compared},
            {"changed_pixels",result.changed},{"max_channel_error",result.maximumChannelError},
            {"mean_absolute_channel_error",result.meanAbsoluteChannelError},
            {"changed_bounds",result.changedBounds ? json(*result.changedBounds) : json(nullptr)}});
    }
    writeJson(artifact(args[3],".json"),output);
    return output;
}

}

std::optional<int> runCaptureCommands(const std::filesystem::path& cache, std::string_view action,
                                      std::span<char*> args) {
    json output;
    if (action == "capture" || action == "capture-pick" || action == "capture-project") {
        if (args.empty()) throw ForgeError(ErrorKind::Recipe,"Capture requires a recipe");
        const auto base = cacheFingerprint(cache);
        const auto recipe = CommandReader{}.load(args[0]);
        const auto recipeRevision = recipeFingerprint(recipe);
        output = sceneQuery(cache::Cache(cache),recipe,base+":"+recipeRevision,action,args,0,[&] {
            if (cacheFingerprint(cache) != base || recipeFingerprint(recipe) != recipeRevision) {
                throw ForgeError(ErrorKind::Conflict,"Source cache changed during capture preparation");
            }
        });
    } else if (action == "capture-checkpoint" || action == "checkpoint-pick") {
        if (args.empty()) throw ForgeError(ErrorKind::Recipe,"Capture requires a checkpoint");
        const auto draft = readDraftCheckpoint(loadDraftCheckpointFile(args[0]));
        inspectDraftCheckpoint(cache,draft,[&](const cache::Cache& candidate, const CommandSequence& recipe,
                                              std::string_view revision) {
            output = sceneQuery(candidate,recipe,std::string(revision),
                                action == "capture-checkpoint" ? "capture" : "capture-pick",args,draft.plane);
        });
    } else if (action == "compare-images") {
        if (args.size() < 4 || args.size() > 5) throw ForgeError(ErrorKind::Recipe,"Wrong comparison argument count");
        output = compare(args);
    } else if (action == "checkpoint") {
        if (args.size()!=7 && args.size()!=8) {
            throw ForgeError(ErrorKind::Recipe,"Usage: checkpoint RECIPE FILE WORKSPACE GENERATION REGION PLANE SUMMARY [VIEW]");
        }
        DraftCheckpoint draft{args[2],cacheFingerprint(cache),queryNumber<std::uint64_t>(args[3],1),
            queryNumber<std::uint16_t>(args[4]),queryNumber<int>(args[5],0,3),args[6],CommandReader{}.load(args[0]),{},{}};
        if (args.size()==8) draft.cameraView = parseCaptureView(args[7]);
        const auto prepared = prepareDraftCheckpoint(cache,draft);
        saveDraftCheckpoint(args[1],draft);
        output = {{"checkpoint",args[1]},{"workspace",draft.workspace},{"generation",draft.generation},
                  {"revision",prepared.revision},{"valid",true}};
    } else if (action == "checkpoint-plan") {
        if (args.size()!=8 && args.size()!=9) {
            throw ForgeError(ErrorKind::Recipe,"Usage: checkpoint-plan PLAN FILE PROJECT WORKSPACE GENERATION REGION PLANE SUMMARY [VIEW]");
        }
        const auto plan = PublicationPlan::readSelfContained(loadDraftCheckpointFile(args[0]));
        const auto path = std::filesystem::canonical(cache);
        DraftCheckpoint draft{std::filesystem::canonical(args[3]).string(),cacheFingerprint(path),
            queryNumber<std::uint64_t>(args[4],1),queryNumber<std::uint16_t>(args[5]),queryNumber<int>(args[6],0,3),
            args[7],{},{},PlanCheckpoint{std::filesystem::canonical(args[2]),path,std::string(plan.document()),{}}};
        if (args.size()==9) draft.cameraView = parseCaptureView(args[8]);
        const auto resolved = resolvePlanCheckpoint(draft);
        saveDraftCheckpoint(args[1],draft);
        output = {{"checkpoint",args[1]},{"workspace",draft.workspace},{"generation",draft.generation},
                  {"valid",true},{"publication",json::parse(writePublicationResult(resolved,false))}};
    } else return std::nullopt;
    std::cout << output.dump(2) << '\n';
    return 0;
}
