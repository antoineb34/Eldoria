#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <SDL3/SDL.h>

#include "apps/content/ProjectContent.h"
#include "world/PlaytestSnapshot.h"
#include "live/LiveConnection.h"
#include "play/PlaytestCommand.h"

namespace eld::elforge {

struct PlaytestLaunch {
    std::unique_ptr<forge::PlaytestSnapshot> snapshot;
    app::content::ProjectContent project;
    world::TilePosition spawn;
    bool serverBacked = false;
    std::optional<std::uint32_t> nearNpc;
    std::uint64_t nativeRevision = 0;
    std::optional<std::uint64_t> gameplayRevision;
    bool working = false;
    std::uint64_t previewId = 0;
    bool pendingGameplay = false;
    std::string revisions;
    std::vector<std::string> omissions;
};

// Keep all navigation on the normal Explorer path for both launchers.
struct PlaytestNavigation {
    std::function<std::uint64_t(const PlaytestCommand&, const std::string&)> start;
    std::function<void(std::uint64_t)> show;
    std::function<void(std::uint64_t)> close;
};

// The tab strip owns navigation only. Each run owns its simulation, player,
// renderer and private files, in that order of shutdown.
class PlaytestRuns {
public:
    PlaytestRuns();
    ~PlaytestRuns();
    std::uint64_t launch(SDL_Renderer* renderer, PlaytestLaunch launch, std::string controller = {});
    std::string label(std::uint64_t id) const;
    forge::LiveReply control(const std::string& agent, const PlaytestCommand& cmd,
                             const nlohmann::json& request, const PlaytestNavigation& navigation);
    void focus(std::optional<std::uint64_t> id);
    void handleEvent(const SDL_Event& event);
    void prepare(SDL_Renderer* renderer);
    void render(std::uint64_t id, const std::function<std::vector<std::string>()>& participants);
    void close(std::uint64_t id);
    void clear();
    std::optional<world::TilePosition> startTile(std::optional<std::uint64_t> id) const;

private:
    struct Run;
    std::map<std::uint64_t, std::unique_ptr<Run>> runs_;
    std::optional<std::uint64_t> focused_;
    std::uint64_t firstId_;
    std::uint64_t nextId_;
};
}
