#pragma once

#include <filesystem>
#include <string>
#include <functional>
#include <memory>
#include <stop_token>

#include "live/LiveConnection.h"

namespace eld::forge {

struct LiveServiceOptions {
    std::filesystem::path cache;
    std::filesystem::path state;
    std::filesystem::path socket;
    std::string worldBuilder;
    std::filesystem::path project;
};

namespace live { class Workspace; }

// Single-use host. The caller must join the run thread before destruction.
// Capture work runs on the thread calling run().
class LiveServiceHost {
public:
    explicit LiveServiceHost(const LiveServiceOptions& options);
    ~LiveServiceHost();
    LiveServiceHost(const LiveServiceHost&) = delete;
    LiveServiceHost& operator=(const LiveServiceHost&) = delete;
    void run(std::stop_token token = {});
    void stop() noexcept;
    // Install once before run(). Only pumpPlaytest() calls the handler, on
    // the editor thread and outside the workspace lock. Stop pumping before
    // destroying captured UI state. No playtest is saved in the journal.
    using PlaytestHandler = std::function<LiveReply(const std::string&, const nlohmann::json&)>;
    void setPlaytestHandler(PlaytestHandler handler);
    void pumpPlaytest();

    // Workspace callbacks must not retain references or re-enter the host.
    void access(const std::function<void(live::Workspace&)>& action);
    bool tryAccess(const std::function<void(live::Workspace&)>& action);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Run the local authoring service. Call on the thread that owns the capture contexts.
void serveLiveForge(const LiveServiceOptions& options);

}
