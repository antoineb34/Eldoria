#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "RegionData.h"
#include "cache/Cache.h"
#include "map/MapIndexData.h"

namespace eld::region {

// A returned reference lasts until the store is destroyed and reflects updates by this store.
class RegionStore {
public:
    explicit RegionStore(const eld::cache::Cache& cache);

    const RegionData& read(std::uint16_t id) const;
    bool contains(std::uint16_t id) const;
    std::vector<std::uint16_t> listIds() const;
    std::size_t count() const;

    void create(const RegionData& region);
    void update(const RegionData& region);

private:
    eld::cache::Store maps_;
    eld::cache::Store config_;
    eld::map::MapIndexData index_;
    mutable std::unordered_map<std::uint16_t, RegionData> regions_;
};

}
