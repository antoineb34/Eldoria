#include "app/PlaytestServer.h"

#include "app/ServerRunLoop.h"
#include "app/ServerWorld.h"
#include "protocol/GameplayTiming.h"
#include "TcpServer.h"

#include <exception>
#include <mutex>
#include <thread>
#include <utility>

namespace eld::elserver
{
    struct PlaytestServer::State
    {
        State(game::GameWorld simulation, std::uint32_t compatibilityId)
            : world(std::move(simulation)),
              loop(io, world, app::PlayerRunStep, compatibilityId),
              listener(io, {asio::ip::address_v4::loopback(), 0}, [this](auto transport) {
                  // A tab has one client. No further connections are needed.
                  listener.stop();
                  loop.addConnection(std::move(transport));
                  loop.start();
              }),
              boundPort(listener.port())
        {
            listener.start();
            worker = std::thread([this] {
                try {
                    io.run();
                } catch (const std::exception& e) {
                    std::lock_guard lock(errorMutex);
                    failure = e.what();
                }
            });
        }

        ~State()
        {
            // Stop dispatch before destroying the sessions and their world.
            io.stop();
            if (worker.joinable()) worker.join();
        }

        asio::io_context io;
        game::GameWorld world;
        ServerRunLoop loop;
        network::TcpServer listener;
        const std::uint16_t boundPort;
        mutable std::mutex errorMutex;
        std::string failure;
        std::thread worker;
    };

    PlaytestServer::PlaytestServer() = default;
    PlaytestServer::~PlaytestServer() = default;

    world::TilePosition PlaytestServer::start(const std::filesystem::path& cache,
                                               const app::content::ProjectContent& project,
                                               world::TilePosition spawn, std::optional<std::uint32_t> nearNpc)
    {
        stop();
        auto loaded = loadPlaytestWorld(cache, project, spawn, nearNpc);
        state_ = std::make_unique<State>(std::move(loaded.simulation), project.compatibilityId);
        return loaded.spawn;
    }

    std::uint16_t PlaytestServer::port() const noexcept
    {
        return state_ ? state_->boundPort : 0;
    }

    void PlaytestServer::pause(bool paused) noexcept
    {
        if (state_) state_->loop.pause(paused);
    }

    std::string PlaytestServer::error() const
    {
        if (!state_) return {};
        std::lock_guard lock(state_->errorMutex);
        return state_->failure;
    }

    void PlaytestServer::stop() noexcept
    {
        state_.reset();
    }
}
