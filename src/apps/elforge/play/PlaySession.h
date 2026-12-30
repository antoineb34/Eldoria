#pragma once

#include <memory>
#include <optional>
#include <filesystem>
#include <string>
#include <vector>
#include <cstdint>

#include <SDL3/SDL.h>

#include "apps/content/ProjectContent.h"
#include "live/LiveConnection.h"
#include "platform/Window.h"
#include "render/backend/opengl/Context.h"
#include "world/Position.h"

namespace eld::client { class Client; class ClientSession; }

namespace eld::elforge {

class PlaySession {
public:
    PlaySession();
    ~PlaySession();

    PlaySession(const PlaySession&) = delete;
    PlaySession& operator=(const PlaySession&) = delete;

    bool start(SDL_Renderer* renderer,
               const std::filesystem::path& cache,
               app::content::ProjectContent project,
               std::optional<world::TilePosition> spawn = std::nullopt,
               std::optional<std::uint16_t> port = std::nullopt);

    void stop() noexcept;
    void deactivate() noexcept;
    void prepare(SDL_Renderer* renderer);
    void handleEvent(const SDL_Event& event);
    void renderUi(bool manual = true);
    std::uint32_t tick() const noexcept;
    nlohmann::json inspect(int radius) const;
    nlohmann::json act(const nlohmann::json& command);
    forge::LiveReply capture() const;

    bool active() const { return client_ != nullptr; }
    std::optional<world::TilePosition> joinedSpawn() const noexcept { return joinedSpawn_; }
    const std::string& error() const { return error_; }

private:
    void prepareFrame(SDL_Renderer* renderer);
    std::optional<world::TilePosition> joinedSpawn_;
    std::optional<platform::Window> window_;
    std::unique_ptr<render::opengl::Context> display_;
    std::unique_ptr<client::ClientSession> server_;
    std::unique_ptr<client::Client> client_;

    SDL_Texture* texture_ = nullptr;

    int width_ = 0;
    int height_ = 0;

    SDL_FRect bounds_{};
    bool acceptsInput_ = false;
    bool focused_ = false;
    bool dragging_ = false;

    std::vector<std::uint8_t> pixels_;
    std::vector<std::uint8_t> flipped_;

    std::optional<std::uint32_t> frameTick_;
    std::uint64_t previousTicks_ = 0;
    std::string error_;
};

}
