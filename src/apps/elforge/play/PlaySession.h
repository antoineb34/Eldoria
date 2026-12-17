#pragma once

#include <memory>
#include <optional>
#include <filesystem>
#include <string>
#include <vector>
#include <cstdint>

#include <SDL3/SDL.h>

#include "apps/content/ProjectContent.h"
#include "host/sdl/SdlOpenGLContext.h"
#include "apps/elclient/Client.h"
#include "apps/elclient/network/ClientSession.h"

namespace eld::elforge {

class PlaySession {
public:
    PlaySession() = default;
    ~PlaySession();

    PlaySession(const PlaySession&) = delete;
    PlaySession& operator=(const PlaySession&) = delete;

    bool start(SDL_Renderer* renderer,
               const std::filesystem::path& cache,
               app::content::ProjectContent project,
               std::optional<world::TilePosition> spawn = std::nullopt);

    void stop();
    void prepare(SDL_Renderer* renderer);
    void handleEvent(const SDL_Event& event);
    void renderUi();

    bool active() const { return client_ != nullptr; }
    const std::string& error() const { return error_; }

private:
    std::unique_ptr<host::SdlOpenGLContext> host_;
    std::unique_ptr<client::ClientSession> server_;
    std::unique_ptr<client::Client> client_;

    SDL_Texture* texture_ = nullptr;

    int width_ = 0;
    int height_ = 0;

    SDL_FRect bounds_{};
    bool focused_ = false;
    bool dragging_ = false;

    std::vector<std::uint8_t> pixels_;
    std::vector<std::uint8_t> flipped_;

    std::uint64_t previousTicks_ = 0;
    std::string error_;
};

}
