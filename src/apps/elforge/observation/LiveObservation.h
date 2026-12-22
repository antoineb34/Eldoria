#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

#include "observation/StudioPreview.h"

namespace eld::elforge {

struct LiveAgentObservation {
    std::string name;
    std::string role;
    bool connected = false;
    std::string operation;
    std::optional<LiveDraft> draft;
    std::vector<ObservationEvent> activity;
    std::uint64_t activityOrder = 0;
};

struct LiveObservationSnapshot {
    std::vector<LiveAgentObservation> agents;
    std::string error;
    std::uint64_t serial = 0;
    std::string localEditor;
    std::uint64_t event = 0;
    std::uint64_t resyncEpoch = 0;
    std::uint64_t refreshId = 0;

    const LiveAgentObservation* mostRecent(std::string_view preferredAgent = {}) const;
};

// One stream per observer. The service returns a complete workspace snapshot
// alongside a bounded event range. Never acknowledge a missing range until a
// fresh status has been received, even if the server reused event numbers.
class LiveObservationFeed {
public:
    nlohmann::json request(std::uint64_t refresh) const;
    std::optional<LiveObservationSnapshot> receive(
        const nlohmann::json& reply, std::uint64_t refresh);
    void disconnected() noexcept { synced_ = false; }

private:
    bool synced_ = false;
    std::uint64_t event_ = 0;
    std::uint64_t epoch_ = 0;
    std::uint64_t refreshId_ = 0;
};

// Sends read-only requests directly to the service without an authoring session.
class LiveObservation {
public:
    explicit LiveObservation(std::filesystem::path socket);
    void readChanges(LiveObservationSnapshot& destination) const;
    // The returned ticket is satisfied only by a status requested after this call.
    std::uint64_t refresh() noexcept { return ++refreshId_; }
    std::optional<math::Vec3> pick(const StudioFrame& frame, float x, float y, bool compiled) const;
    StudioFrame preview(std::shared_ptr<const ObservedScene> draft, const StudioPreviewOptions& options) const;

private:
    void poll(std::stop_token stop);
    std::filesystem::path socket_;
    mutable std::mutex mutex_;
    LiveObservationSnapshot latest_;
    std::atomic<std::uint64_t> refreshId_{0};
    std::jthread worker_;
};

}
