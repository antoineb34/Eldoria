#include "observation/LiveObservation.h"

#include <algorithm>
#include <array>
#include <map>

#include <nlohmann/json.hpp>

#include "editor/FollowSession.h"
#include "graphics/image/PngReader.h"
#include "live/LiveConnection.h"
#include "world/World.h"

namespace eld::elforge {

namespace {

using nlohmann::json;
using namespace std::chrono_literals;

math::Vec3 vec(const json& v) {
    return {v.at(0).get<float>(),v.at(1).get<float>(),v.at(2).get<float>()};
}

json list(math::Vec3 v) { return {v.x,v.y,v.z}; }

std::string captureView(forge::CaptureView view) {
    const std::array names{"front","back","left","right","top","three-quarter","iso","ground","orbit","seam","explicit"};
    return names.at(static_cast<std::size_t>(view));
}

forge::LiveReply checked(forge::LiveReply response) {
    if (!response.document.value("ok", false))
        throw std::runtime_error(response.document.value("message","Forge observation failed"));
    return response;
}

forge::LiveReply captureReply(const std::filesystem::path& socket, const json& request) {
    forge::LiveConnection connection(socket,6s);
    auto observed = request;
    observed["client"] = "elforge-observer";
    auto response = checked(connection.request(observed));
    const auto operation = response.document.at("operation");
    response = checked(connection.request({{"op","wait"},{"operation",operation},{"timeout_ms",5000u},{"client","elforge-observer"}}));
    if (response.document.at("state") != "completed")
        throw std::runtime_error("Forge preview did not finish within five seconds");
    return response;
}

void worldView(json& spec, const std::optional<world::TerrainOrigin>& origin, int plane) {
    if (!origin) return;
    spec["region"] = world::World::regionId(world::World::regionCoordAt({origin->x,origin->y,plane})).value();
    spec["plane"] = plane;
}

}

LiveObservation::LiveObservation(std::filesystem::path socket)
    : socket_(std::move(socket)), worker_([this](std::stop_token stop){poll(stop);}) {}

void LiveObservation::readChanges(LiveObservationSnapshot& destination) const {
    const std::lock_guard lock(mutex_);
    if (destination.serial != latest_.serial) destination = latest_;
}

const LiveAgentObservation* LiveObservationSnapshot::mostRecent(std::string_view preferredAgent) const {
    const LiveAgentObservation* chosen = nullptr;
    for (const auto& agent : agents) {
        if (!preferredAgent.empty() && agent.name != preferredAgent) continue;
        if (!agent.connected || agent.name == localEditor || !agent.draft || agent.draft->delivered) continue;
        const auto& draft = *agent.draft;
        // An active reservation determines who controls the working tile,
        // even when the editor owns the surrounding world.
        if (!draft.workingController.empty()) {
            if (draft.workingController != agent.name) continue;
        } else if (draft.owner == localEditor || (!draft.shared && draft.owner != agent.name)) {
            continue;
        }
        if (!chosen || agent.activityOrder > chosen->activityOrder) chosen = &agent;
    }
    return chosen;
}

json LiveObservationFeed::request(std::uint64_t refresh) const {
    if (!synced_ || refresh != refreshId_)
        return {{"op","status"},{"client","elforge-observer"}};
    return {{"op","events"},{"client","elforge-observer"},{"after",event_},{"timeout_ms",200u}};
}

std::optional<LiveObservationSnapshot> LiveObservationFeed::receive(const json& status, std::uint64_t refresh) {
    if (status.at("version") != 1) throw std::runtime_error("Unsupported Forge live status version");
    const auto latest = status.at("event").get<std::uint64_t>();
    const bool full = !synced_ || refresh != refreshId_;
    if (!full) {
        auto cursor = event_;
        for (const auto& entry : status.at("events")) {
            if (entry.at("event") != ++cursor) {
                disconnected();
                return std::nullopt;
            }
        }
        if (latest < event_ || cursor != latest) {
            disconnected();
            return std::nullopt;
        }
    }
    LiveObservationSnapshot next;
    if (const auto local = status.find("local_editor"); local != status.end() && local->is_string())
        next.localEditor = local->get<std::string>();
    next.event = latest;
    next.refreshId = refresh;
    next.resyncEpoch = epoch_ + (full ? 1 : 0);
    const auto& drafts = status.at("drafts");
    std::map<std::string,LiveDraft> current;
    for (const auto& [name,value] : drafts.items()) {
        const auto& target = value.at("target");
        LiveDraft item{name,target.at("type").get<std::string>(),value.at("revision").get<std::uint64_t>(),
            value.at("preview_revision").get<std::uint64_t>(),target.value("regions",std::vector<std::uint16_t>{}),
            target.dump(2)};
        item.owner = value.at("owner").get<std::string>();
        item.generation = value.value("generation",std::uint64_t{0});
        item.shared = value.at("shared").get<bool>();
        item.delivered = value.at("delivered").get<bool>();
        item.definitionFamily = target.value("family","");
        const auto& area = value.at("working_area");
        if (area.is_object() && area.contains("x") && area.contains("y") && area.contains("plane")) {
            const auto x = area.at("x").get<int>() + area.value("width",1)/2;
            const auto y = area.at("y").get<int>() + area.value("height",1)/2;
            const auto plane = area.at("plane").get<int>();
            if (x >= 0 && x < 16384 && y >= 0 && y < 16384 && plane >= 0 && plane <= 3)
                item.workingTile = std::array{x,y,plane};
        }
        if (item.family == "world" && value.value("reservations_enabled",false)) {
            if (const auto region = followedRegion(item.regions,item.workingTile))
                item.workingController = value.at("reservations").value(std::to_string(*region),"");
        }
        current.emplace(name,std::move(item));
    }
    // Keep diagnostics across coalesced UI frames. The service retains a
    // bounded error history even when this events response is empty.
    const auto& errors = status.contains("errors") ? status.at("errors") : status.at("events");
    for (const auto& value : status.at("agents")) {
        LiveAgentObservation agent;
        agent.name = value.at("agent").get<std::string>();
        agent.connected = value.at("connected").get<bool>();
        agent.activityOrder = value.value("last_change",std::uint64_t{0});
        if (const auto& active = value.at("active_draft"); active.is_string()) {
            agent.draft = current.at(active.get<std::string>());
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
        for (const auto& event : errors) {
            if (event.value("type","") != "error" || event.value("agent","") != agent.name) continue;
            agent.activity.push_back({.generation=agent.draft ? agent.draft->revision : 0,
                .asset=agent.draft ? agent.draft->name : "",.operation="Forge rejected an operation",
                .diagnostic=event.value("message",""),.received=std::chrono::system_clock::now(),
                .sourceEvent=event.at("event").get<std::uint64_t>(),.measured=false});
        }
        next.agents.push_back(std::move(agent));
    }
    synced_ = true;
    epoch_ = next.resyncEpoch;
    event_ = latest;
    refreshId_ = refresh;
    return next;
}

void LiveObservation::poll(std::stop_token stop) {
    forge::LiveConnection connection(socket_,1500ms);
    LiveObservationFeed feed;
    while (!stop.stop_requested()) {
        const auto refresh = refreshId_.load();
        try {
            const auto reply = checked(connection.request(feed.request(refresh)));
            auto next = feed.receive(reply.document,refresh);
            if (!next || refresh != refreshId_.load()) continue;
            const std::lock_guard lock(mutex_);
            next->serial = latest_.serial + 1;
            latest_ = std::move(*next);
        } catch (const std::exception& error) {
            feed.disconnected();
            {
                const std::lock_guard lock(mutex_);
                latest_ = LiveObservationSnapshot{.error=error.what(),.serial=latest_.serial+1};
            }
            for (int i = 0; i < 15 && !stop.stop_requested() && refresh == refreshId_.load(); ++i)
                std::this_thread::sleep_for(20ms);
        }
    }
}

std::optional<math::Vec3> LiveObservation::pick(const StudioFrame& frame, float x, float y, bool compiled) const {
    const auto& live = std::get<LiveDraft>(frame.draft->draft);
    const auto c = studioPickCamera(*frame.camera);
    json spec{{"style","lit_world"},{"view","explicit"},{"position",list(c.position)},
        {"rotation_radians",list(c.rotation)},{"width",c.viewportWidth},{"height",c.viewportHeight},
        {"near",c.nearPlane},{"far",c.farPlane},{"vertical_fov_radians",c.verticalFov}};
    if (compiled) spec["model_preview"] = "compiled";
    worldView(spec,frame.origin,frame.plane);
    const auto hit = captureReply(socket_, {{"op","pick"},{"draft",live.name},{"x",x},{"y",y},
        {"capture",std::move(spec)}}).document.at("result");
    if (hit.at("revision").get<std::string>() != std::to_string(live.revision)) return {};
    return studioPickPosition(hit,frame,c.viewportWidth-x,y);
}

StudioFrame LiveObservation::preview(std::shared_ptr<const ObservedScene> draft, const StudioPreviewOptions& options) const {
    const auto& live = std::get<LiveDraft>(draft->draft);
    StudioFrame frame{.draft=draft,.regions=live.regions};
    const auto inspectFields = [&] {
        forge::LiveConnection connection(socket_,1500ms);
        const auto result = checked(connection.request({{"op","inspect"},{"draft",live.name},{"client","elforge-observer"}})).document;
        if (result.at("revision") != live.revision) throw std::runtime_error("Asset draft advanced during inspection");
        const auto& summary = result.at("result");
        frame.detail = summary.at(live.family == "frame_set" ? "frame_ids" : "fields").dump(2);
    };
    if (live.family == "frame_set" || (!live.hasAppearance() && !live.definitionFamily.empty())) {
        inspectFields();
        return frame;
    }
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
        worldView(spec,world::TerrainOrigin{x,y},plane);
        if (!request.distance) spec["distance"] = 56.f;
    } else {
        worldView(spec,options.worldOrigin,options.worldPlane);
    }
    if (options.compiled) spec["model_preview"] = "compiled";
    forge::LiveReply response;
    try {
        response = captureReply(socket_, {{"op","capture"},{"draft",live.name},{"capture",std::move(spec)}});
    } catch (const std::runtime_error& error) {
        if (!live.hasAppearance()) throw;
        // A new NPC can be followed before the author links its first model.
        inspectFields();
        frame.detail = std::string("Preview unavailable. ") + error.what() + "\n" + frame.detail;
        return frame;
    }
    const auto& result = response.document;
    frame.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::microseconds(result.at("operation_duration_us").get<std::int64_t>()));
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
            frame.plane = i->at("effective_plane").get<int>();
            frame.focus = vec(result.at("focus"));
        }
    } else if (result.at("revision") != live.revision) {
        throw std::runtime_error("Image draft advanced during capture");
    }
    frame.image = graphics::PngReader{}.read(response.attachment);
    return frame;
}

}
