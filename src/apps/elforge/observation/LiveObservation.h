#pragma once

#include "observation/StudioPreview.h"

namespace eld::elforge {

struct LiveAgentObservation {
    std::string name;
    std::string role;
    bool connected = false;
    std::string operation;
    std::optional<LiveDraft> draft;
    std::vector<ObservationEvent> activity;
};

struct LiveObservationSnapshot {
    std::vector<LiveAgentObservation> agents;
    std::string error;
    std::uint64_t serial = 0;
};

// Uses the Forge service's supported read-only CLI. No authoring token is
// inherited and Studio never opens or mutates a Forge session.
class LiveObservation {
public:
    LiveObservation(std::filesystem::path forge, std::filesystem::path socket);
    void readChanges(LiveObservationSnapshot& destination) const;
    std::optional<math::Vec3> pick(const StudioFrame& frame, float x, float y, bool compiled) const;
    StudioFrame preview(std::shared_ptr<const ObservedScene> draft, const StudioPreviewOptions& options) const;

private:
    void poll(std::stop_token stop);
    std::string run(const std::vector<std::string>& args, std::chrono::milliseconds timeout,
                    std::stop_token stop = {}) const;

    std::filesystem::path forge_;
    std::filesystem::path socket_;
    mutable std::mutex mutex_;
    LiveObservationSnapshot latest_;
    std::jthread worker_;
};

}
