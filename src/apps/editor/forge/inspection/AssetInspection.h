#pragma once

#include <optional>

#include "cache/Cache.h"
#include <nlohmann/json_fwd.hpp>

namespace eld::forge {

struct AssetQuery {
    std::string family;
    std::uint16_t first = 0;
    std::uint16_t last = 65535;
    std::size_t limit = 50;
    std::string name;
};

// Page one native collection at a time. A track selects MIDI events,
// and a glyph selects its row-major alpha values instead of metrics.
struct AssetPage {
    std::uint32_t offset = 0;
    std::uint16_t limit = 100;
    std::optional<std::uint16_t> track;
    std::optional<std::uint8_t> glyph;
    bool dump = false;
};

class AssetInspection {
public:
    explicit AssetInspection(const cache::Cache& cache) : cache_(cache) {}

    static std::vector<std::string_view> families();
    nlohmann::json list(const AssetQuery& query) const;
    nlohmann::json inspect(std::string_view family, std::uint16_t id) const;
    nlohmann::json inspect(std::string_view family, std::uint16_t id, const AssetPage& page) const;
    nlohmann::json usages(std::string_view family, std::uint16_t id, const AssetQuery& scope) const;

private:
    nlohmann::json identity(std::string_view family, std::uint16_t id) const;
    const cache::Cache& cache_;
};

}
