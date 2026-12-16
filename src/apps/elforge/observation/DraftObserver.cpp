#include "observation/DraftObserver.h"

#include <chrono>

namespace eld::elforge {

DraftObserver::DraftObserver(std::filesystem::path cache, std::filesystem::path manifest, std::string workspace,
                             Prepare prepare, std::filesystem::path project)
    : worker_([this,cache=std::move(cache),manifest=std::move(manifest),workspace=std::move(workspace),
               prepare=std::move(prepare), project=std::move(project)](std::stop_token stop) {
        watch(stop,cache,manifest,workspace,prepare,project);
      }) {}

DraftObservation DraftObserver::latest() const {
    const std::lock_guard lock(mutex_);
    return state_;
}

void DraftObserver::watch(std::stop_token stop, const std::filesystem::path& cache,
                          const std::filesystem::path& manifest, const std::string& workspace,
                          const Prepare& prepare, const std::filesystem::path& project) {
    using namespace std::chrono_literals;
    std::string previous;
    std::uint64_t highest = 0;
    while (!stop.stop_requested()) {
        try {
            const auto bytes = forge::loadDraftCheckpointFile(manifest);
            if (bytes != previous) {
                previous = bytes;
                const auto checkpoint = forge::readDraftCheckpoint(bytes);
                if (workspace != checkpoint.workspace) throw std::runtime_error("Checkpoint is for a different workspace");
                if (checkpoint.plan && checkpoint.plan->project != project) {
                    throw std::runtime_error("Checkpoint is for a different project");
                }
                if (checkpoint.generation > highest) {
                    highest = checkpoint.generation;
                    auto scene = prepare(cache,checkpoint);
                    if (stop.stop_requested()) break;
                    // A newer atomic replacement can arrive while a large scene
                    // is being built. Discard the result before it reaches the UI.
                    if (forge::loadDraftCheckpointFile(manifest) != bytes) continue;
                    auto observed = std::make_shared<const ObservedScene>(ObservedScene{
                        checkpoint.generation,checkpoint.summary,checkpoint.cameraView,std::move(scene)});
                    const std::lock_guard lock(mutex_);
                    state_ = {std::move(observed),{}};
                }
            }
        } catch (const std::exception& error) {
            const std::lock_guard lock(mutex_);
            state_.error = error.what();
        }
        std::this_thread::sleep_for(75ms);
    }
}

}
