#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <nlohmann/json.hpp>

namespace eld::forge {

struct LiveReply {
    nlohmann::json document;
    std::vector<std::uint8_t> attachment;
};

std::filesystem::path liveSocketPath();
LiveReply requestLive(const std::filesystem::path& socket, const nlohmann::json& request,
                      std::chrono::seconds timeout = std::chrono::seconds(40));

}
