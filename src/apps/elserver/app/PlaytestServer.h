#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "world/Position.h"

namespace eld::app::content { struct ProjectContent; }

namespace eld::elserver
{
    // One private server per playtest tab. The owner starts/stops it on the
    // editor thread. Only the worker handles its TCP sessions and game world.
    class PlaytestServer
    {
    public:
        PlaytestServer();
        ~PlaytestServer();
        PlaytestServer(const PlaytestServer&) = delete;
        PlaytestServer& operator=(const PlaytestServer&) = delete;

        // Return the exact tile the client must verify on its first server tick.
        world::TilePosition start(const std::filesystem::path& cache, const app::content::ProjectContent& project,
                                  world::TilePosition spawn, std::optional<std::uint32_t> nearNpc = std::nullopt);
        std::uint16_t port() const noexcept;
        void pause(bool paused) noexcept;
        std::string error() const;
        void stop() noexcept;

    private:
        struct State;
        std::unique_ptr<State> state_;
    };
}
