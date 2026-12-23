#pragma once

#include "live/LiveService.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>

namespace eld::forge::live {

// Transient requests cross from a socket thread to the editor's SDL thread.
// Unlike native edits these operations cannot survive a process restart.
class PlaytestBridge {
public:
    explicit PlaytestBridge(std::chrono::milliseconds queueLimit = std::chrono::seconds(5),
                            std::chrono::milliseconds runLimit = std::chrono::seconds(30));

    void setHandler(LiveServiceHost::PlaytestHandler handler);
    LiveReply request(const std::string& authenticatedAgent, const nlohmann::json& input);
    void pump();
    void stop() noexcept;

private:
    struct Job;
    using Entry = std::shared_ptr<Job>;
    LiveServiceHost::PlaytestHandler handler_;
    std::chrono::milliseconds queueLimit_, runLimit_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<Entry> pending_, completed_;
    Entry running_;
    bool stopped_ = false;
};

}
