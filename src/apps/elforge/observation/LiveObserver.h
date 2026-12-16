#pragma once

#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include <nlohmann/json.hpp>

#include "graphics/image/RgbaImage.h"

namespace eld::elforge {

class LiveObserver {
public:
    struct Frame {
        graphics::RgbaImage pixels;
        nlohmann::json capture;
    };

    struct Latest {
        nlohmann::json status;
        std::shared_ptr<const Frame> frame;
        std::string error;
        bool connected = false;
    };

    explicit LiveObserver(std::filesystem::path socket);
    Latest latest() const;
    void camera(nlohmann::json camera, bool follow, bool paused);

private:
    void run(std::stop_token stop, const std::filesystem::path& socket);

    mutable std::mutex mutex_;
    Latest latest_;
    nlohmann::json camera_ = nlohmann::json::object();
    bool follow_ = true;
    bool paused_ = false;
    std::jthread worker_;
};

}
