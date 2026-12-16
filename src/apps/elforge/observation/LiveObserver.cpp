#include "observation/LiveObserver.h"

#include <chrono>
#include <cmath>
#include <stdexcept>

#include "graphics/image/PngReader.h"
#include "live/LiveConnection.h"

namespace eld::elforge {
namespace {
using nlohmann::json;
using namespace std::chrono_literals;

forge::LiveReply request(const std::filesystem::path& socket, const json& document) {
    auto observed = document;
    observed["client"] = "elforge-observer";
    auto result = forge::requestLive(socket, observed, 2s);
    if (!result.document.value("ok",false)) throw std::runtime_error(result.document.value("message","Live Forge request failed"));
    return result;
}

}

LiveObserver::LiveObserver(std::filesystem::path socket)
    : worker_([this, socket = std::move(socket)](std::stop_token stop) { run(stop, socket); }) {}

LiveObserver::Latest LiveObserver::latest() const {
    std::lock_guard lock(mutex_);
    return latest_;
}

void LiveObserver::camera(json camera, bool follow, bool paused) {
    std::lock_guard lock(mutex_);
    camera_ = std::move(camera);
    follow_ = follow;
    paused_ = paused;
}

void LiveObserver::run(std::stop_token stop, const std::filesystem::path& socket) {
    json attempted;
    std::optional<std::uint64_t> pending;
    std::uint64_t cursor = 0;
    while (!stop.stop_requested()) {
        try {
            auto status = request(socket, {{"op","events"},{"after",cursor},{"timeout_ms",125u}}).document;
            cursor = status.value("event",std::uint64_t{0});
            json camera;
            bool paused;
            bool follow;
            {
                std::lock_guard lock(mutex_);
                latest_.status = status;
                latest_.connected = true;
                camera = camera_;
                paused = paused_;
                follow = follow_;
            }
            if (pending) {
                try {
                    auto reply = request(socket, {{"op","wait"},{"operation",*pending},{"timeout_ms",0u}});
                    if (reply.document.at("state") == "completed") {
                        auto frame = std::make_shared<const Frame>(Frame{
                            graphics::PngReader{}.read(reply.attachment), reply.document.at("capture")});
                        pending.reset();
                        std::lock_guard lock(mutex_);
                        latest_.frame = std::move(frame);
                        latest_.error.clear();
                    }
                } catch (const std::exception& error) {
                    pending.reset();
                    std::lock_guard lock(mutex_);
                    latest_.error = error.what();
                }
            }
            if (paused || pending || camera.empty() || !status.at("world").is_string()) continue;
            const auto name = status.at("world").get<std::string>();
            const auto& draft = status.at("drafts").at(name);
            if (follow && draft.at("working_area").is_object()) {
                const auto& area = draft.at("working_area");
                if (area.contains("x") && area.contains("y") && area.contains("plane")) {
                    const auto x = static_cast<unsigned>(area.at("x").get<int>() + area.value("width", 1)/2);
                    const auto y = static_cast<unsigned>(area.at("y").get<int>() + area.value("height", 1)/2);
                    if (x < 16384 && y < 16384) {
                        camera["focus_tile"] = {{"x",x},{"y",y},{"source_plane",area.at("plane")}};
                        camera["plane"] = area.at("plane");
                    }
                }
            }
            const json key{draft.at("preview_revision"),camera};
            if (key == attempted) continue;
            const auto trigger = attempted.is_array() && attempted.at(1) != camera ? "camera-change" : "draft-refresh";
            auto reply = request(socket, {{"op","capture"},{"draft",name},{"capture",camera},{"trigger",trigger}});
            pending = reply.document.at("operation").get<std::uint64_t>();
            attempted = key;
        } catch (const std::exception& error) {
            {
                std::lock_guard lock(mutex_);
                latest_.connected = false;
                latest_.error = error.what();
            }
            attempted = nullptr;
            pending.reset();
            cursor = 0;
            for (int slice = 0; slice < 5 && !stop.stop_requested(); ++slice) std::this_thread::sleep_for(100ms);
        }
    }
}

}
