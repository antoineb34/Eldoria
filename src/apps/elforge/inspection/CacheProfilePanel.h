#pragma once

#include <array>
#include <filesystem>
#include <future>
#include <string>

#include <nlohmann/json.hpp>

namespace eld::elforge {

// Inspect the source selected when the editor opened, independently of
// working previews and of the project profile used by the game client.
class CacheProfilePanel {
public:
    explicit CacheProfilePanel(const std::filesystem::path& source) : source_(source) {}
    void renderMenu();
    void renderUi();

private:
    void inspect(bool verify);

    std::filesystem::path source_;
    std::array<char,4096> directory_{};
    bool open_ = false;
    bool verifying_ = false;
    std::future<nlohmann::json> pending_;
    nlohmann::json report_;
    std::string error_;
};

}
