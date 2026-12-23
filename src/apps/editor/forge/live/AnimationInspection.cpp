#include "live/AnimationInspection.h"

#include <algorithm>
#include <memory>

#include "animation/AnimationPlayer.h"
#include "animation/FrameStore.h"
#include "animation/FrameEncoder.h"
#include "model/ModelSession.h"
#include "publication/CompileOptions.h"
#include "animation/ModelAnimator.h"
#include "animation/ModelCompatibility.h"
#include "assets/model/ModelStore.h"
#include "command/RecipeJson.h"
#include "capture/SceneCapture.h"
#include "graphics/model/ModelBuilder.h"

namespace eld::forge::live {
namespace {

using Json = nlohmann::json;
using recipe::number;

Json timing(const graphics::Animation& animation, std::size_t index) {
    const auto& entry = animation.frames.at(index);
    const auto& primary = entry.primary.frame();
    return {{"index", index}, {"primary", primary.id},
            {"secondary", entry.secondary ? Json(entry.secondary->frame().id) : Json(nullptr)},
            {"delay", primary.delay}, {"start_ms", animation.frameStart(index)},
            {"end_ms", entry.endMilliseconds}};
}

graphics::AnimationSample play(const graphics::Animation& animation, const Json& args) {
    if (animation.clip)
        throw ForgeError(ErrorKind::Target, "Use the clip player for skeletal clips or compile-animation "
                         "for a stepped translation clip with a native binding model.");
    if (animation.frames.empty())
        throw ForgeError(ErrorKind::Target, "Add a frame before sampling this timeline");
    if (args.contains("loop") && !args.at("loop").is_boolean())
        recipe::bad("Expected loop=true or loop=false");
    const auto time = args.contains("time_ms") ? number<std::uint64_t>(args.at("time_ms")) : 0;
    if (time > 9007199254740991ULL) recipe::bad("Time exceeds the exact millisecond range");
    return graphics::AnimationPlayer::sample(animation, static_cast<double>(time), args.value("loop",false));
}

std::shared_ptr<const graphics::Animation> resolve(const AnimationSource& source) {
    const auto& [cache,sequence,draft] = source;
    graphics::AnimationBuilder builder;
    std::shared_ptr<const graphics::Animation> timeline;
    try {
        if (sequence) {
            const assets::animation::FrameStore frames(cache);
            timeline = draft ? builder.build(*sequence,*draft,frames) : builder.build(*sequence,frames);
        } else if (draft) timeline = builder.build(*draft);
        else throw ForgeError(ErrorKind::Target,"Select a frame set or a sequence");
    } catch (const ForgeError&) { throw; }
    catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Target,error.what());
    }
    return timeline;
}

std::shared_ptr<const assets::model::Model> readModel(const cache::Cache& cache, const Json& args) {
    if (!args.contains("model")) recipe::bad("Pass the native preview model ID in native_animation.model");
    const auto id = number<std::uint16_t>(args.at("model"));
    auto model = assets::model::ModelStore(cache).find(id);
    if (!model) throw ForgeError(ErrorKind::Target,"Unknown native preview model " + std::to_string(id));
    return model;
}

struct Pose {
    animation::ModelCompatibility match;
    graphics::AnimatedModelFrame posed;
};

Pose applyPose(const assets::model::Model& model, const graphics::Animation& animation, std::size_t index) {
    auto match = animation::modelCompatibility(model, animation);
    if (!match.compatible) throw ForgeError(ErrorKind::Target,match.message);
    const auto& current = animation.frames.at(index).primary;
    try {
        return {std::move(match),graphics::ModelAnimator{}.apply(model,current.frame(),current.skeleton().slots)};
    } catch (const std::overflow_error& error) {
        throw ForgeError(ErrorKind::Operation,error.what());
    }
}

}

Json inspectClip(const ModelSession& model, const Json& args) {
    recipe::keys(args, {"clip","binding","options"});
    if (!args.contains("clip") || !args.contains("binding"))
        recipe::bad("Select a model clip and a native binding model ID");
    const auto& key = args.at("clip");
    const auto clip = key.is_string() ? NamedGeometry{key.get<std::string>()} : NamedGeometry{number<GeometryId>(key)};
    const auto binding = number<std::uint16_t>(args.at("binding"));
    const auto options = readModelOptions(args.value("options",Json::object()));
    const auto compiled = model.compileAnimation(clip,binding,options);
    return {{"binding",binding}, {"provisional",true}, {"cycles",compiled.frameDurations},
            {"bytes",assets::animation::FrameEncoder{}.encode(compiled.frameSet)}};
}

Json sampleAnimation(const graphics::Animation& animation, const assets::model::Model* model, const Json& args) {
    const std::size_t offset = args.contains("offset") ? number<std::uint32_t>(args.at("offset")) : 0;
    const std::size_t limit = args.contains("limit") ? number<std::uint16_t>(args.at("limit")) : 128;
    if (limit == 0 || limit > 256) recipe::bad("Animation pages require a limit of 1 to 256");
    const auto sample = play(animation,args);
    const auto& current = animation.frames.at(sample.index).primary;
    auto result = timing(animation,sample.index);
    result["completed"] = sample.completed;
    result["time_ms"] = static_cast<std::uint64_t>(sample.milliseconds);
    result["duration_ms"] = animation.duration();
    result["frame_count"] = animation.frames.size();
    result["loop_start"] = animation.loopStart();
    result["offset"] = offset;
    result["limit"] = limit;
    result["secondary_applied"] = false;
    auto& channels = result["transforms"] = Json::array();
    for (const auto& transform : current.frame().transforms) {
        const auto& slot = current.skeleton().slots.at(transform.slot);
        channels.push_back({{"slot",transform.slot}, {"type",static_cast<unsigned>(slot.type)},
            {"groups",slot.groups}, {"components",{transform.x,transform.y,transform.z}}});
    }
    auto& entries = result["timeline"] = Json::array();
    std::size_t longest = animation.frames.size();
    for (auto i = offset; i < std::min(longest,offset + limit); ++i)
        entries.push_back(timing(animation,i));

    if (model) {
        const auto [match,posed] = applyPose(*model,animation,sample.index);
        const auto& mesh = posed.mesh;
        auto& pose = result["pose"];
        pose = {{"vertex_count",mesh.vertices.size()}, {"face_count",mesh.faces.size()},
            {"matched_groups",match.matchedGroups}, {"requested_groups",match.requestedGroups},
            {"message",match.message}, {"implicit_pivots",posed.stats.implicitPivots},
            {"ignored_type_4",posed.stats.ignoredUnknownType4}};
        auto& vertices = pose["vertices"] = Json::array();
        auto& alpha = pose["alpha"] = Json::array();
        for (auto i = offset; i < std::min(mesh.vertices.size(),offset + limit); ++i) {
            const auto& v = mesh.vertices[i];
            vertices.push_back({v.x,v.y,v.z});
        }
        for (auto i = offset; i < std::min(mesh.faces.size(),offset + limit); ++i)
            alpha.push_back(mesh.faces[i].alpha);
        longest = std::max({longest,mesh.vertices.size(),mesh.faces.size()});
    }
    result["next_offset"] = offset + limit < longest ? Json(offset + limit) : Json(nullptr);
    return result;
}

Json inspectAnimation(const AnimationSource& source, const Json& args) {
    recipe::keys(args, {"time_ms","loop","model","offset","limit","frame_draft","frame_revision","project_revision"});
    const auto timeline = resolve(source);
    const auto model = args.contains("model") ? readModel(source.cache,args) : nullptr;
    auto result = sampleAnimation(*timeline,model.get(),args);
    if (model) result["model"] = args.at("model");
    if (args.contains("frame_draft")) {
        result["frame_draft"] = args.at("frame_draft");
        result["frame_revision"] = args.at("frame_revision");
    }
    return result;
}

CaptureScene captureAnimation(const AnimationSource& source, const Json& args, const std::string& revision) {
    recipe::keys(args, {"time_ms","loop","model","frame_draft","frame_revision","revision","project_revision"});
    const auto model = readModel(source.cache,args);
    const auto timeline = resolve(source);
    const auto sample = play(*timeline,args);
    const auto frame = applyPose(*model,*timeline,sample.index);
    assets::image::TextureStore images(source.cache);
    graphics::TextureLibrary textures(images);
    const graphics::ModelBuilder builder(textures);
    // Frame the bind mesh once. Refitting each pose would hide translations.
    auto scene = modelCaptureScene({.model=builder.build(*model)},revision,number<std::uint16_t>(args.at("model")));
    scene.scene.objects.front().model = builder.build(frame.posed.mesh);
    return scene;
}

}
