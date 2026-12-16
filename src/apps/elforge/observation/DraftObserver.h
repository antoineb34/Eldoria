#pragma once

#include <chrono>
#include <deque>
#include <mutex>
#include <thread>

#include "capture/DraftCheckpoint.h"
#include "observation/StudioDraft.h"

namespace eld::elforge {

struct ObservedScene {
    std::uint64_t generation;
    std::string summary;
    std::optional<forge::CaptureView> cameraView;
    StudioDraft draft;
    std::string asset;
    std::string warning;
};

enum class ObservationPhase { Waiting, Preparing, Ready, Error };

struct ObservationEvent {
    std::uint64_t generation = 0;
    std::string asset;
    std::string operation;
    std::string diagnostic;
    std::chrono::system_clock::time_point received;
    std::chrono::milliseconds preparation{};
    bool valid = false;
    std::uint64_t sourceEvent = 0;
    bool measured = true;
};

struct DraftObservation {
    std::shared_ptr<const ObservedScene> scene;
    std::string error;
    ObservationPhase phase = ObservationPhase::Waiting;
    std::deque<ObservationEvent> activity;
    std::uint64_t change = 0;
};

// Reads one local checkpoint channel. Scene preparation is CPU-only and runs
// on the worker. The viewport owns render and SDL resources on its UI thread.
class DraftObserver {
public:
    using Prepare = std::function<forge::CaptureScene(const std::filesystem::path&, const forge::DraftCheckpoint&)>;

    DraftObserver(std::filesystem::path cache, std::filesystem::path manifest, std::string workspace,
                  Prepare prepare = forge::prepareDraftCheckpoint, std::filesystem::path project = {});
    struct RecipeFile {};
    DraftObserver(RecipeFile, std::filesystem::path cache, std::filesystem::path recipe);
    DraftObservation latest() const;
    void readChanges(DraftObservation& destination) const;

private:
    void watch(std::stop_token stop, const std::filesystem::path& cache, const std::filesystem::path& manifest,
               const std::string& workspace, const Prepare& prepare, const std::filesystem::path& project);

    void finish(ObservationEvent event, std::shared_ptr<const ObservedScene> scene);
    mutable std::mutex mutex_;
    DraftObservation state_;
    std::jthread worker_;
};

}
