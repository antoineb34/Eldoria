#pragma once

#include <nlohmann/json_fwd.hpp>

namespace eld::cache { class Cache; }

namespace eld::forge::live {
class Workspace;

// Encode a working asset under the workspace lock. Only the caller knows
// where the resulting file (or pair of files for a region) will be written.
nlohmann::json encodeSnapshotExport(const cache::Cache& cache, const nlohmann::json& arguments);
nlohmann::json encodeAssetExport(const Workspace& workspace, const nlohmann::json& arguments);

}
