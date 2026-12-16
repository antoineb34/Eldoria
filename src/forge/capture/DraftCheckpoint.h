#pragma once

#include "capture/SceneCapture.h"
#include "command/CommandSequence.h"

namespace eld::forge {

struct DraftCheckpoint {
    std::string workspace;
    std::string baseRevision;
    std::uint64_t generation = 0;
    std::uint16_t region = 0;
    int plane = 0;
    std::string summary;
    CommandSequence recipe;
    std::optional<CaptureView> cameraView;
};

DraftCheckpoint readDraftCheckpoint(std::string_view bytes);
std::string writeDraftCheckpoint(const DraftCheckpoint& checkpoint);
std::string loadDraftCheckpointFile(const std::filesystem::path& path);
void saveDraftCheckpoint(const std::filesystem::path& path, const DraftCheckpoint& checkpoint);
CaptureScene prepareDraftCheckpoint(const std::filesystem::path& cache, const DraftCheckpoint& checkpoint);

}
