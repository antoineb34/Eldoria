#include "play/PlaytestRuns.h"

#include <chrono>
#include <stdexcept>
#include "session/Validation.h"
#include <utility>
#include <imgui.h>

#include "apps/elserver/app/PlaytestServer.h"
#include "play/PlaySession.h"

namespace eld::elforge {

struct PlaytestRuns::Run {
    PlaytestLaunch launch;
    std::unique_ptr<elserver::PlaytestServer> server;
    PlaySession player;
    std::string serverError;
    std::string controller;
    std::string lastInput;

    void giveControl(std::string next) {
        player.deactivate();
        controller = std::move(next);
        lastInput.clear();
    }

    std::string error() const {
        if (!serverError.empty()) return serverError;
        return player.error();
    }

    explicit Run(PlaytestLaunch data) : launch(std::move(data)) {}

    void pause(bool paused) {
        if (paused) player.deactivate();
        if (server) server->pause(paused || !serverError.empty() || !player.error().empty());
    }
};

// Keep the visible labels short, but avoid reusing stale command targets
// after an editor restart. Microsecond IDs fit exactly in JSON's safe range.
PlaytestRuns::PlaytestRuns()
    : firstId_(std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::system_clock::now().time_since_epoch()).count()), nextId_(firstId_) {}
PlaytestRuns::~PlaytestRuns() = default;

std::uint64_t PlaytestRuns::launch(SDL_Renderer* renderer, PlaytestLaunch launch, std::string controller) {
    auto run = std::make_unique<Run>(std::move(launch));
    auto& setup = run->launch;
    run->controller = std::move(controller);
    const auto& cache = setup.snapshot->cache();
    std::optional<std::uint16_t> port;
    if (setup.serverBacked) {
        run->server = std::make_unique<elserver::PlaytestServer>();
        setup.spawn = run->server->start(cache, setup.project, setup.spawn, setup.nearNpc);
        port = run->server->port();
    }
    if (!run->player.start(renderer, cache, setup.project, setup.spawn, port)) {
        const auto serverError = run->server ? run->server->error() : std::string{};
        throw std::runtime_error(serverError.empty() ? run->player.error() : serverError);
    }
    // A newly joined server stays frozen until its tab actually gains focus.
    run->pause(true);
    const auto id = nextId_++;
    runs_.emplace(id, std::move(run));
    return id;
}

void PlaytestRuns::focus(std::optional<std::uint64_t> id) {
    if (id && !runs_.contains(*id)) id.reset();
    if (focused_ == id) return;
    if (focused_) runs_.at(*focused_)->pause(true);
    focused_ = id;
    if (id) runs_.at(*id)->pause(false);
}

void PlaytestRuns::handleEvent(const SDL_Event& event) {
    if (!focused_) return;
    auto& run = *runs_.at(*focused_);
    if (run.controller.empty()) run.player.handleEvent(event);
}

void PlaytestRuns::prepare(SDL_Renderer* renderer) {
    if (!focused_) return;
    auto& run = *runs_.at(*focused_);
    if (run.server) run.serverError = run.server->error();
    if (run.serverError.empty() && run.player.error().empty()) run.player.prepare(renderer);
    if (!run.serverError.empty() || !run.player.error().empty()) run.pause(true);
}

void PlaytestRuns::render(std::uint64_t id, const std::function<std::vector<std::string>()>& participants) {
    if (!runs_.contains(id)) return;
    auto& run = *runs_.at(id);
    const auto& setup = run.launch;
    const auto& p = setup.spawn;
    ImGui::TextDisabled("%s / %s   |   %s   |   Start %d, %d, plane %d",
        setup.project.world.c_str(), setup.project.profile.c_str(),
        run.server ? "Local server" : "Offline", p.x, p.y, p.plane);
    ImGui::TextDisabled("%s", setup.revisions.c_str());
    if (!setup.omissions.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.f,.75f,.35f,1.f), "%zu changes omitted", setup.omissions.size());
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            for (const auto& issue : setup.omissions) ImGui::TextWrapped("%s", issue.c_str());
            ImGui::EndTooltip();
        }
    }
    if (run.server && participants) {
        if (!run.controller.empty()) {
            ImGui::Text("Controlled by %s   |   Tick %u",run.controller.c_str(),run.player.tick());
            ImGui::SameLine();
            if (ImGui::SmallButton("Take control")) run.giveControl({});
            if (!run.lastInput.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", run.lastInput.c_str());
            }
        } else {
            ImGui::SetNextItemWidth(165);
            if (ImGui::BeginCombo("##PlaytestController","Give control")) {
                const auto agents = participants();
                if (agents.empty()) ImGui::TextDisabled("No active agents");
                for (const auto& name : agents)
                    if (ImGui::Selectable(name.c_str())) run.giveControl(name);
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            ImGui::TextDisabled("Manual   |   Tick %u",run.player.tick());
        }
    }
    if (!run.serverError.empty()) ImGui::TextWrapped("%s", run.serverError.c_str());
    else run.player.renderUi(run.controller.empty());
}

std::string PlaytestRuns::label(std::uint64_t id) const {
    return "Play " + std::to_string(id - firstId_ + 1) + " / " + runs_.at(id)->launch.project.profile;
}

forge::LiveReply PlaytestRuns::control(const std::string& agent, const PlaytestCommand& cmd,
                                        const nlohmann::json& request, const PlaytestNavigation& navigation) {
    using Json = nlohmann::json;
    if (agent.empty()) throw forge::ForgeError(forge::ErrorKind::Conflict, "Missing agent identity");

    const auto status = [&](std::uint64_t id, const Run& run) {
        const auto& setup = run.launch;
        const auto& p = setup.spawn;
        Json info{{"tab",id},{"label",label(id)},{"controller",run.controller},
            {"world",setup.project.world},{"profile",setup.project.profile},{"spawn",{p.x,p.y,p.plane}},
            {"working",setup.working},{"native_revision",setup.nativeRevision},{"tick",run.player.tick()},
            {"paused",focused_ != id || !run.error().empty()},
            {"pending_gameplay_excluded",!setup.working && setup.pendingGameplay}};
        if (setup.previewId) info["preview_id"] = setup.previewId;
        if (setup.gameplayRevision)
            info[setup.working ? "gameplay_revision" : "gameplay_commit"] = *setup.gameplayRevision;
        else info["source_profile"] = true;
        if (!run.error().empty()) info["error"] = run.error();
        return info;
    };

    if (cmd.action == "list") {
        auto tabs = Json::array();
        for (const auto& [id, run] : runs_)
            if (run->controller == agent) tabs.push_back(status(id, *run));
        return {{{"ok",true},{"agent",agent},{"tabs",std::move(tabs)}},{}};
    }
    const auto id = cmd.action == "start" ? navigation.start(cmd,agent) : cmd.tab;
    const auto found = runs_.find(id);
    if (found == runs_.end())
        throw forge::ForgeError(forge::ErrorKind::Target, "Unknown or closed playtest tab. Run playtest list");
    auto& run = *found->second;
    cmd.authorize(agent, run.controller, id == focused_, run.error().empty());
    forge::LiveReply reply{Json::object(),{}};
    if (cmd.action == "close") {
        navigation.close(id);
        close(id);
        return {{{"ok",true},{"tab",id},{"closed",true}},{}};
    }
    if (cmd.action == "focus") {
        navigation.show(id);
        focus(id);
    } else if (cmd.action == "release") {
        run.giveControl({});
        reply.document["released"] = true;
    } else if (cmd.action == "inspect") {
        reply.document = run.player.inspect(cmd.radius);
    } else if (cmd.action == "events") {
        reply.document = playtestEvents(run.player.inspect(0), cmd.since);
    } else if (cmd.action == "capture") {
        reply = run.player.capture();
    } else if (cmd.submitsInput()) {
        auto input = request;
        input.erase("tab");
        reply.document = run.player.act(input);
        run.lastInput = "Sent " + cmd.action + " at tick " + std::to_string(run.player.tick());
    }
    reply.document.update(status(id,run));
    reply.document["ok"] = true;
    return reply;
}

void PlaytestRuns::close(std::uint64_t id) {
    if (focused_ == id) focus(std::nullopt);
    runs_.erase(id);
}

void PlaytestRuns::clear() {
    focus(std::nullopt);
    runs_.clear();
}

std::optional<world::TilePosition> PlaytestRuns::startTile(std::optional<std::uint64_t> id) const {
    if (!id || !runs_.contains(*id)) return std::nullopt;
    return runs_.at(*id)->launch.spawn;
}
}
