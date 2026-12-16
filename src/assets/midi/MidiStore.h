#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "cache/Cache.h"
#include "midi/MidiData.h"

namespace eld::midi {

class MidiStore {
public:
    explicit MidiStore(const cache::Cache& cache);

    std::shared_ptr<const MidiData> read(std::uint16_t id) const;
    std::shared_ptr<const MidiData> find(std::uint16_t id) const;
    std::vector<std::uint16_t> listIds() const;
    bool contains(std::uint16_t id) const;
    std::size_t count() const;
    void refresh();

private:
    cache::Store store_;
    mutable std::mutex mutex_;
    mutable std::unordered_map<std::uint16_t, std::shared_ptr<const MidiData>> tracks_;
};

}
