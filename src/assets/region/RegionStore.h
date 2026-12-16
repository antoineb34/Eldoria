#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

#include "Region.h"
#include "cache/Cache.h"
#include "metadata/RegionIndex.h"

namespace eld::assets::region {

struct RegionEdit {
    const Region& region;
    // Empty for create. Updates compare the contents of the captured snapshot.
    std::shared_ptr<const Region> expected;
};

class RegionStore {
public:
    explicit RegionStore(const cache::Cache& cache);

    std::shared_ptr<const Region> read(RegionId id) const;
    std::shared_ptr<const Region> find(RegionId id) const;
    std::vector<RegionId> listIds() const;
    bool contains(RegionId id) const;
    std::size_t count() const;
    metadata::RegionIndex index() const;

    void create(RegionId id, const Region& region);
    void update(RegionId id, const Region& region, std::shared_ptr<const Region> expected);
    void publish(std::span<const RegionEdit> edits,
                 std::span<const std::shared_ptr<const Region>> dependencies = {},
                 std::span<const RegionId> absentDependencies = {},
                 const std::function<void(const cache::Cache&)>& preflight = {});
    void refresh();
    bool isStagedCandidate() const { return cache_.isStagedCandidate(); }

private:
    struct Snapshot {
        std::shared_ptr<const Region> region;
        cache::IndexEntry terrain;
        cache::IndexEntry locations;
    };

    std::shared_ptr<const Region> load(const metadata::RegionIndexEntry& association) const;
    void refreshIndex(metadata::RegionIndex index);

    cache::Cache cache_;
    cache::Store maps_;
    cache::Store config_;
    mutable std::mutex mutex_;
    metadata::RegionIndex index_;
    mutable std::unordered_map<RegionId, Snapshot> regions_;
};

}
