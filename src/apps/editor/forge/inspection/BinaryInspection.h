#pragma once

#include <cstdint>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace eld::cache { class Cache; }

namespace eld::forge {

// The caller selects a revision-pinned cache. No request supplies a host path.
nlohmann::json inspectBinary(const cache::Cache& cache, const nlohmann::json& args);
std::vector<std::uint8_t> exportBinary(const cache::Cache& cache, const nlohmann::json& args);

}
