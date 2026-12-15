#include "RegionStore.h"

#include <stdexcept>
#include <string>

#include "RegionDecoder.h"

namespace eld::region {

RegionStore::RegionStore(const eld::cache::Cache& cache)
    : maps_(cache.open(eld::cache::IndexId::Maps)), index_(eld::map::readMapIndex(cache)) {}

const RegionData& RegionStore::read(std::uint16_t id) const {
    if (const auto cached = regions_.find(id); cached != regions_.end()) {
        return cached->second;
    }
    const auto* entry = index_.find(id);
    if (!entry) {
        throw std::out_of_range("Map region does not exist: " + std::to_string(id));
    }

    const auto terrain = maps_.get(entry->terrainFileId).getBytes();
    const auto locations = maps_.get(entry->locationFileId).getBytes();
    return regions_.emplace(id, RegionDecoder{}.decode(id, terrain, locations)).first->second;
}

bool RegionStore::contains(std::uint16_t id) const {
    return index_.find(id) != nullptr;
}

std::vector<std::uint16_t> RegionStore::listIds() const {
    std::vector<std::uint16_t> ids;
    ids.reserve(count());
    for (const auto& entry : index_.entries) {
        ids.push_back(entry.regionId);
    }
    return ids;
}

std::size_t RegionStore::count() const {
    return index_.entries.size();
}

}
