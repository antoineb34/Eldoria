#pragma once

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

class AssetInspection {
public:
    explicit AssetInspection(const cache::Cache& cache) : cache_(cache) {}

    static std::vector<std::string_view> families();
    nlohmann::json list(const AssetQuery& query) const;
    nlohmann::json inspect(std::string_view family, std::uint16_t id) const;
    nlohmann::json usages(std::string_view family, std::uint16_t id, const AssetQuery& scope) const;

private:
    const cache::Cache& cache_;
};

}
