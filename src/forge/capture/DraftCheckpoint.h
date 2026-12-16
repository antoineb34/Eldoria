#pragma once

#include <functional>

#include "capture/SceneCapture.h"
#include "command/CommandSequence.h"

namespace eld::forge {

struct PublicationResult;

struct PlanCheckpoint {
    std::filesystem::path project;
    std::filesystem::path cache;
    std::string document;
    std::string candidateRevision;
};

struct DraftCheckpoint {
    std::string workspace;
    std::string baseRevision;
    std::uint64_t generation = 0;
    std::uint16_t region = 0;
    int plane = 0;
    std::string summary;
    CommandSequence recipe;
    std::optional<CaptureView> cameraView;
    std::optional<PlanCheckpoint> plan;
};

DraftCheckpoint readDraftCheckpoint(std::string_view bytes);
std::string writeDraftCheckpoint(const DraftCheckpoint& checkpoint);
std::string loadDraftCheckpointFile(const std::filesystem::path& path);
void saveDraftCheckpoint(const std::filesystem::path& path, const DraftCheckpoint& checkpoint);
// Resolve and validate an unpublished plan before writing its revision into the checkpoint.
PublicationResult resolvePlanCheckpoint(DraftCheckpoint& checkpoint);
void inspectDraftCheckpoint(const std::filesystem::path& cache, const DraftCheckpoint& checkpoint,
    const std::function<void(const cache::Cache&, const CommandSequence&, std::string_view)>& inspect);
CaptureScene prepareDraftCheckpoint(const std::filesystem::path& cache, const DraftCheckpoint& checkpoint);

}
