#pragma once

#include <mutex>
#include <thread>

#include "capture/DraftCheckpoint.h"

namespace eld::elforge {

struct ObservedScene {
    std::uint64_t generation;
    std::string summary;
    std::optional<forge::CaptureView> cameraView;
    forge::CaptureScene scene;
};

struct DraftObservation {
    std::shared_ptr<const ObservedScene> scene;
    std::string error;
};

// Reads one local checkpoint channel. Scene preparation is CPU-only and runs
// on the worker. The viewport owns render and SDL resources on its UI thread.
class DraftObserver {
public:
    using Prepare = std::function<forge::CaptureScene(const std::filesystem::path&, const forge::DraftCheckpoint&)>;

    DraftObserver(std::filesystem::path cache, std::filesystem::path manifest, std::string workspace,
                  Prepare prepare = forge::prepareDraftCheckpoint, std::filesystem::path project = {});
    DraftObservation latest() const;

private:
    void watch(std::stop_token stop, const std::filesystem::path& cache, const std::filesystem::path& manifest,
               const std::string& workspace, const Prepare& prepare, const std::filesystem::path& project);

    mutable std::mutex mutex_;
    DraftObservation state_;
    std::jthread worker_;
};

}
