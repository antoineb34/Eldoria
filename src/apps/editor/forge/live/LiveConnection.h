#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

#include <nlohmann/json.hpp>

namespace eld::forge {

struct LiveReply {
    nlohmann::json document;
    std::vector<std::uint8_t> attachment;
};

std::filesystem::path liveSocketPath();

namespace live { class Descriptor; }

// Sequential requests on a local socket. After a transport failure, the next
// request reconnects. The caller decides whether to retry a mutation.
class LiveConnection {
public:
    explicit LiveConnection(std::filesystem::path socket,
                            std::chrono::milliseconds timeout = std::chrono::seconds(40));
    ~LiveConnection();
    LiveReply request(const nlohmann::json& document);

private:
    std::filesystem::path path_;
    std::chrono::milliseconds timeout_;
    std::unique_ptr<live::Descriptor> socket_;
};

}
