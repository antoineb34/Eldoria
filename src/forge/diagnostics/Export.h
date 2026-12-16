#pragma once

#include <filesystem>

#include "diagnostics/Analysis.h"

namespace eld::forge::diagnostics {

struct Screenshot {
    std::filesystem::path file;
    std::string operation;
};

struct ExportOptions {
    std::filesystem::path directory;
    std::vector<Screenshot> screenshots;
    std::vector<std::filesystem::path> recipes;
};

void exportDiagnostics(const Snapshot& snapshot, const std::vector<nlohmann::json>& events,
                       const nlohmann::json& report, const ExportOptions& options);

}
