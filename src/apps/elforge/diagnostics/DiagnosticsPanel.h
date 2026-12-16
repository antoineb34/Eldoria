#pragma once

#include <array>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "diagnostics/Analysis.h"

namespace eld::elforge {

class DiagnosticsPanel {
public:
    explicit DiagnosticsPanel(std::filesystem::path socket);
    void renderUi();

private:
    struct View {
        nlohmann::json status;
        nlohmann::json report;
        std::vector<nlohmann::json> timeline;
        std::string session;
        std::string error;
        std::uint64_t dropped = 0;
    };

    void run(std::stop_token stop, const std::filesystem::path& socket);
    void refresh(bool active);
    void overview(const View& view);
    void timeline(const View& view);

    bool open_ = false;
    bool paused_ = false;
    std::shared_ptr<const View> displayed_;
    std::string selected_;
    nlohmann::json selectedEvent_;
    std::array<char, 80> agent_{}, target_{}, operation_{}, category_{}, source_{}, status_{};

    std::mutex mutex_;
    std::condition_variable_any changed_;
    bool active_ = false;
    forge::diagnostics::Filter filter_;
    std::shared_ptr<const View> latest_;
    std::jthread worker_;
};

}
