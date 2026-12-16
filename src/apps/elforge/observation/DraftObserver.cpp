#include "observation/DraftObserver.h"

namespace eld::elforge {

namespace {

constexpr auto PollInterval = std::chrono::milliseconds(75);
constexpr std::size_t ActivityLimit = 64;

}

DraftObserver::DraftObserver(std::filesystem::path cache, std::filesystem::path manifest, std::string workspace,
                             Prepare prepare, std::filesystem::path project)
    : worker_([this, cache=std::move(cache), manifest=std::move(manifest), workspace=std::move(workspace),
               prepare=std::move(prepare), project=std::move(project)](std::stop_token stop) {
        watch(stop, cache, manifest, workspace, prepare, project);
      }) {}

DraftObserver::DraftObserver(RecipeFile, std::filesystem::path cache, std::filesystem::path recipe)
    : worker_([this, cache=std::move(cache), recipe=std::move(recipe)](std::stop_token stop) {
        watch(stop, cache, recipe, {}, {}, {});
      }) {}

DraftObservation DraftObserver::latest() const {
    const std::lock_guard lock(mutex_);
    return state_;
}

void DraftObserver::readChanges(DraftObservation& destination) const {
    const std::lock_guard lock(mutex_);
    if (destination.change != state_.change) destination = state_;
}

void DraftObserver::finish(ObservationEvent event, std::shared_ptr<const ObservedScene> scene) {
    const std::lock_guard lock(mutex_);
    state_.phase = scene ? ObservationPhase::Ready : ObservationPhase::Error;
    state_.error = scene ? std::string{} : event.diagnostic;
    ++state_.change;
    if (scene) state_.scene = std::move(scene);
    if (state_.activity.size() == ActivityLimit) state_.activity.pop_front();
    state_.activity.push_back(std::move(event));
}

void DraftObserver::watch(std::stop_token stop, const std::filesystem::path& cache,
                          const std::filesystem::path& manifest, const std::string& workspace,
                          const Prepare& prepare, const std::filesystem::path& project) {
    std::optional<std::string> previous;
    std::uint64_t highest = 0;
    std::string acceptedBytes;
    std::string previousReadError;
    while (!stop.stop_requested()) {
        ObservationEvent event{.operation = prepare ? "Read checkpoint" : "Replay recipe",
                               .received = std::chrono::system_clock::now()};
        const auto started = std::chrono::steady_clock::now();
        const auto elapsed = [&] {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
        };
        std::string bytes;
        try {
            bytes = forge::loadDraftCheckpointFile(manifest);
        } catch (const std::exception& error) {
            if (previousReadError != error.what()) {
                previousReadError = error.what();
                event.diagnostic = previousReadError;
                finish(std::move(event), {});
            }
            std::this_thread::sleep_for(PollInterval);
            continue;
        }
        try {
            if (!previousReadError.empty()) {
                previousReadError.clear();
                previous.reset();
            }
            if (!previous || bytes != *previous) {
                previous = bytes;
                std::optional<forge::DraftCheckpoint> checkpoint;
                if (prepare) {
                    checkpoint = forge::readDraftCheckpoint(bytes);
                    event.generation = checkpoint->generation;
                    event.asset = "World · region " + std::to_string(checkpoint->region);
                    event.operation = checkpoint->summary;
                    if (workspace != checkpoint->workspace) throw std::runtime_error("Checkpoint is for a different workspace");
                    if (checkpoint->plan && checkpoint->plan->project != project)
                        throw std::runtime_error("Checkpoint is for a different project");
                    // Revalidate the current generation after a temporary source
                    // outage. Old generations must not overtake a newer draft.
                    if (checkpoint->generation < highest)
                        throw std::runtime_error("Checkpoint generation moved backwards");
                    if (checkpoint->generation == highest && bytes != acceptedBytes)
                        throw std::runtime_error("Checkpoint generation was reused for different data");
                } else {
                    event.generation = ++highest;
                }
                {
                    const std::lock_guard lock(mutex_);
                    state_.phase = ObservationPhase::Preparing;
                    ++state_.change;
                }
                auto result = checkpoint
                    ? RecipePreview{prepare(cache, *checkpoint), event.asset, event.operation}
                    : prepareStudioRecipe(cache, manifest, bytes);
                if (stop.stop_requested()) return;
                if (forge::loadDraftCheckpointFile(manifest) == bytes) {
                    highest = event.generation;
                    if (checkpoint) acceptedBytes = bytes;
                    event.asset = result.asset;
                    event.operation = result.operation;
                    event.diagnostic = result.warning;
                    event.preparation = elapsed();
                    event.valid = true;
                    auto observed = std::make_shared<const ObservedScene>(ObservedScene{
                        event.generation, result.operation, checkpoint ? checkpoint->cameraView : std::nullopt,
                        std::move(result.draft), std::move(result.asset), std::move(result.warning)});
                    finish(std::move(event), std::move(observed));
                } else {
                    // Read the newest file again even if it returns to these bytes.
                    previous.reset();
                }
            }
        } catch (const std::exception& error) {
            event.preparation = elapsed();
            event.diagnostic = error.what();
            finish(std::move(event), {});
        }
        std::this_thread::sleep_for(PollInterval);
    }
}

}
