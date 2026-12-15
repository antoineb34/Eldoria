#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "RegionData.h"
#include "cache/Cache.h"
#include "map/MapIndexData.h"

namespace eld::region {

// Reads a fixed cache revision. A returned reference lasts until the store is destroyed.
class RegionStore {
public:
    explicit RegionStore(const eld::cache::Cache& cache);

    const RegionData& read(std::uint16_t id) const;
    bool contains(std::uint16_t id) const;
    std::vector<std::uint16_t> listIds() const;
    std::size_t count() const;

private:
    eld::cache::Store maps_;
    eld::map::MapIndexData index_;
    mutable std::unordered_map<std::uint16_t, RegionData> regions_;
};

}
