#include "observation/LiveObservation.h"

#include <algorithm>
#include <array>
#include <map>

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include "graphics/image/PngReader.h"

namespace eld::elforge {

namespace {

using nlohmann::json;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

math::Vec3 vec(const json& v) {
    return {v.at(0).get<float>(),v.at(1).get<float>(),v.at(2).get<float>()};
}

json list(math::Vec3 v) { return {v.x,v.y,v.z}; }

std::string captureView(forge::CaptureView view) {
    const std::array names{"front","back","left","right","top","three-quarter","iso","ground","orbit","seam","explicit"};
    return names.at(static_cast<std::size_t>(view));
}

class PreviewDirectory {
public:
    PreviewDirectory() {
        auto name = (std::filesystem::temp_directory_path()/"eldoria-studio-XXXXXX").string();
        if (!::mkdtemp(name.data())) throw std::runtime_error("Unable to create a private Studio preview directory");
        path_ = std::move(name);
    }
    ~PreviewDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_,error);
    }
    std::filesystem::path image() const { return path_/"color.png"; }
private:
    std::filesystem::path path_;
};

json reply(std::string_view text) {
    auto result = json::parse(text);
    if (!result.value("ok", false)) throw std::runtime_error(result.value("message","Forge observation failed"));
    return result;
}

}

LiveObservation::LiveObservation(std::filesystem::path forge, std::filesystem::path socket)
    : forge_(std::move(forge)), socket_(std::move(socket)),
      worker_([this](std::stop_token stop){poll(stop);}) {}

void LiveObservation::readChanges(LiveObservationSnapshot& destination) const {
    const std::lock_guard lock(mutex_);
    if (destination.serial != latest_.serial) destination = latest_;
}

std::string LiveObservation::run(const std::vector<std::string>& args, std::chrono::milliseconds timeout,
                                 std::stop_token stop) const {
    const auto program = forge_.string();
    const auto socket = socket_.string();
    std::vector<const char*> argv{program.c_str(),"live","--socket",socket.c_str()};
    for (const auto& arg : args) argv.push_back(arg.c_str());
    argv.push_back(nullptr);

    std::unique_ptr<SDL_Environment,decltype(&SDL_DestroyEnvironment)> environment(
        SDL_CreateEnvironment(true),SDL_DestroyEnvironment);
    if (!environment) throw std::runtime_error(SDL_GetError());
    if (SDL_GetEnvironmentVariable(environment.get(),"ELDORIA_FORGE_SESSION") &&
        !SDL_UnsetEnvironmentVariable(environment.get(),"ELDORIA_FORGE_SESSION"))
        throw std::runtime_error(SDL_GetError());
    const auto properties = SDL_CreateProperties();
    if (!properties) throw std::runtime_error(SDL_GetError());
    const bool configured = SDL_SetPointerProperty(properties,SDL_PROP_PROCESS_CREATE_ARGS_POINTER,argv.data()) &&
        SDL_SetPointerProperty(properties,SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER,environment.get()) &&
        SDL_SetNumberProperty(properties,SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,SDL_PROCESS_STDIO_NULL) &&
        SDL_SetNumberProperty(properties,SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,SDL_PROCESS_STDIO_APP) &&
        SDL_SetBooleanProperty(properties,SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN,true);
    std::unique_ptr<SDL_Process,decltype(&SDL_DestroyProcess)> process(
        configured ? SDL_CreateProcessWithProperties(properties) : nullptr,SDL_DestroyProcess);
    SDL_DestroyProperties(properties);
    if (!process) throw std::runtime_error("Forge observation client: " + std::string(SDL_GetError()));
    auto* output = SDL_GetProcessOutput(process.get());
    const auto deadline = Clock::now()+timeout;
    std::string text;
    std::array<char,8192> buffer{};
    while (Clock::now() < deadline && !stop.stop_requested()) {
        const auto size = SDL_ReadIO(output,buffer.data(),buffer.size());
        text.append(buffer.data(),size);
        if (text.size() > 1024u*1024u) break;
        if (size) continue;
        if (SDL_GetIOStatus(output) == SDL_IO_STATUS_EOF) {
            int code = -1;
            if (SDL_WaitProcess(process.get(),false,&code)) {
                if (code && !text.starts_with('{'))
                    throw std::runtime_error(text.empty() ? "Forge client failed" : text);
                return text;
            }
        }
        std::this_thread::sleep_for(8ms);
    }
    SDL_KillProcess(process.get(),true);
    SDL_WaitProcess(process.get(),true,nullptr);
    throw std::runtime_error("Forge observation client exceeded its time or output budget");
}

void LiveObservation::poll(std::stop_token stop) {
    std::map<std::string,LiveDraft> previous;
    std::map<std::string,std::string> active;
    while (!stop.stop_requested()) {
        try {
            const auto status = reply(run({"status"},1500ms,stop));
            if (status.at("version") != 1) throw std::runtime_error("Unsupported Forge live status version");
            LiveObservationSnapshot next;
            const auto& drafts = status.at("drafts");
            std::map<std::string,LiveDraft> current;
            for (const auto& [name,value] : drafts.items()) {
                const auto& target = value.at("target");
                const auto owner = value.at("owner").get<std::string>();
                LiveDraft item{name,target.at("type").get<std::string>(),value.at("revision").get<std::uint64_t>(),
                    value.at("preview_revision").get<std::uint64_t>(),target.value("regions",std::vector<std::uint16_t>{}),
                    target.dump(2)};
                const auto& area = value.at("working_area");
                if (area.is_object() && area.contains("x") && area.contains("y") && area.contains("plane")) {
                    const auto x = area.at("x").get<int>() + area.value("width",1)/2;
                    const auto y = area.at("y").get<int>() + area.value("height",1)/2;
                    const auto plane = area.at("plane").get<int>();
                    if (x >= 0 && x < 16384 && y >= 0 && y < 16384 && plane >= 0 && plane <= 3)
                        item.workingTile = std::array{x,y,plane};
                }
                const auto old = previous.find(name);
                if (!active.contains(owner) || (old != previous.end() && old->second.revision != item.revision))
                    active[owner] = name;
                if (old == previous.end() && !previous.empty()) active[owner] = name;
                current.emplace(name,std::move(item));
            }
            for (const auto& value : status.at("agents")) {
                LiveAgentObservation agent;
                agent.name = value.at("agent").get<std::string>();
                agent.connected = value.at("connected").get<bool>();
                const auto owned = active.find(agent.name);
                if (owned != active.end()) {
                    if (const auto draft = current.find(owned->second); draft != current.end()) agent.draft = draft->second;
                }
                agent.role = agent.name == status.at("world_builder").get<std::string>() ? "World builder" :
                    agent.draft ? agent.draft->family : "Author";
                for (const auto& operation : status.at("operations")) {
                    const auto draftName = operation.at("draft").get<std::string>();
                    const auto owner = drafts.find(draftName);
                    if (owner == drafts.end() || owner->at("owner").get<std::string>() != agent.name || operation.at("kind") == "capture" ||
                        operation.at("kind") == "pick") continue;
                    const auto phase = operation.at("state").get<std::string>();
                    const auto summary = operation.at("kind").get<std::string>();
                    if (phase == "running") agent.operation = summary;
                    if (phase == "completed" || phase == "failed") {
                        const auto duration = operation.value("operation_duration_us",0ll);
                        agent.activity.push_back({.generation=owner->at("revision").get<std::uint64_t>(),
                            .asset=draftName,.operation=summary,.diagnostic=operation.value("message",""),
                            .received=std::chrono::system_clock::now(),
                            .preparation=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::microseconds(duration)),
                            .valid=phase=="completed",.measured=operation.contains("operation_duration_us")});
                    }
                }
                for (const auto& event : status.at("events")) {
                    if (event.value("type","") != "error" || event.value("agent","") != agent.name) continue;
                    agent.activity.push_back({.generation=agent.draft ? agent.draft->revision : 0,
                        .asset=agent.draft ? agent.draft->name : "",.operation="Forge rejected an operation",
                        .diagnostic=event.value("message",""),.received=std::chrono::system_clock::now(),
                        .sourceEvent=event.at("event").get<std::uint64_t>(),.measured=false});
                }
                next.agents.push_back(std::move(agent));
            }
            previous = std::move(current);
            const std::lock_guard lock(mutex_);
            next.serial = latest_.serial+1;
            latest_ = std::move(next);
        } catch (const std::exception& error) {
            const std::lock_guard lock(mutex_);
            latest_.error = error.what();
            ++latest_.serial;
        }
        for (int i = 0; i < 15 && !stop.stop_requested(); ++i) std::this_thread::sleep_for(20ms);
    }
}

std::optional<math::Vec3> LiveObservation::pick(const StudioFrame& frame, float x, float y, bool compiled) const {
    const auto& live = std::get<LiveDraft>(frame.draft->draft);
    const auto c = studioPickCamera(*frame.camera);
    std::vector<std::string> args{"pick",live.name,std::to_string(x),std::to_string(y),
        "style=lit_world","view=explicit","position="+list(c.position).dump(),
        "rotation_radians="+list(c.rotation).dump(),"width="+std::to_string(c.viewportWidth),
        "height="+std::to_string(c.viewportHeight),"near="+std::to_string(c.nearPlane),
        "far="+std::to_string(c.farPlane),"vertical_fov_radians="+std::to_string(c.verticalFov)};
    if (compiled) args.emplace_back("model_preview=compiled");
    if (frame.origin) {
        args.push_back("region="+std::to_string(frame.origin->x/64*256+frame.origin->y/64));
        if (live.workingTile) args.push_back("plane="+std::to_string(live.workingTile->at(2)));
    }
    const auto hit = reply(run(args,6000ms)).at("result");
    if (hit.at("revision").get<std::string>() != std::to_string(live.revision)) return {};
    return studioPickPosition(hit,frame,c.viewportWidth-x,y);
}

StudioFrame LiveObservation::preview(std::shared_ptr<const ObservedScene> draft, const StudioPreviewOptions& options) const {
    const auto& live = std::get<LiveDraft>(draft->draft);
    const auto request = options.camera.request(options.width,options.height);
    const auto camera = studioPickCamera(request.camera);
    json spec{{"view",captureView(request.view)},{"style","lit_world"},
        {"width",camera.viewportWidth},{"height",camera.viewportHeight},{"near",camera.nearPlane},
        {"far",camera.farPlane},{"vertical_fov_radians",camera.verticalFov},
        {"background_rgba",{24,33,41,255}},{"orbit_yaw",request.orbitYaw},{"orbit_pitch",request.orbitPitch}};
    if (request.view == forge::CaptureView::Explicit) {
        spec["position"] = list(camera.position);
        spec["rotation_radians"] = list(camera.rotation);
    }
    if (request.distance) spec["distance"] = *request.distance;
    if (request.focus) spec["focus"] = list(*request.focus);
    if (live.workingTile && options.followWorkingArea && request.view != forge::CaptureView::Explicit && !request.focus) {
        const auto [x,y,plane] = *live.workingTile;
        spec["focus_tile"] = {{"x",x},{"y",y},{"source_plane",plane}};
        spec["plane"] = plane;
        if (!request.distance) spec["distance"] = 56.f;
    }
    if (options.compiled) spec["model_preview"] = "compiled";
    std::vector<std::string> args{"capture",live.name};
    const PreviewDirectory directory;
    args.push_back(directory.image().string());
    for (const auto& [name,value] : spec.items()) args.push_back(name+"="+value.dump());
    const auto result = reply(run(args,6000ms));
    StudioFrame frame{.draft=std::move(draft),.regions=live.regions};
    if (const auto i = result.find("capture"); i != result.end()) {
        if (i->at("revision").get<std::string>() != std::to_string(live.revision)) throw std::runtime_error("Draft advanced during capture");
        frame.metadata = i->dump();
        const auto& c = i->at("camera");
        frame.camera = studioPickCamera(render::Camera{.position=vec(c.at("position")),.rotation=vec(c.at("rotation_radians")),
            .verticalFov=c.at("vertical_fov_radians").get<float>(),.nearPlane=c.at("near").get<float>(),
            .farPlane=c.at("far").get<float>(),.viewportWidth=options.width,.viewportHeight=options.height});
        const auto& bounds = i->at("bounds");
        if (!bounds.is_null()) frame.bounds = render::ModelBounds{vec(bounds.at("min")),vec(bounds.at("max"))};
        const auto& origin = i->at("origin");
        if (!origin.is_null()) {
            frame.origin = world::TerrainOrigin{origin.at(0).get<int>(),origin.at(1).get<int>()};
            frame.focus = live.workingTile
                ? math::Vec3{float(live.workingTile->at(0)-frame.origin->x),0,float(frame.origin->y-live.workingTile->at(1))}
                : math::Vec3{};
        }
    } else {
        // Image capture replies have no revision field. Verify the source
        // still has the requested revision before displaying the attachment.
        const auto status = reply(run({"status"},1500ms));
        if (status.at("drafts").at(live.name).at("revision") != live.revision)
            throw std::runtime_error("Image draft advanced during capture");
    }
    frame.image = graphics::PngReader{}.read(directory.image());
    return frame;
}

}
