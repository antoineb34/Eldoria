#include "midi/MidiStore.h"

#include "midi/MidiDecoder.h"

#include <stdexcept>
#include <string>

namespace eld::midi {

MidiStore::MidiStore(const cache::Cache& cache)
    : store_(cache.open(cache::IndexId::Midi)) {}

std::shared_ptr<const MidiData> MidiStore::read(std::uint16_t id) const {
    if (auto track = find(id)) return track;
    throw std::out_of_range("MIDI " + std::to_string(id) + " does not exist");
}

std::shared_ptr<const MidiData> MidiStore::find(std::uint16_t id) const {
    std::lock_guard lock(mutex_);
    if (const auto cached = tracks_.find(id); cached != tracks_.end()) return cached->second;
    if (!store_.contains(id)) return {};

    try {
        auto track = MidiDecoder{}.decode(store_.get(id).decodedBytes());
        return tracks_.emplace(id, std::make_shared<const MidiData>(std::move(track))).first->second;
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode MIDI " + std::to_string(id) + ": " + error.what());
    }
}

std::vector<std::uint16_t> MidiStore::listIds() const {
    const auto entries = store_.list();
    std::vector<std::uint16_t> ids;
    ids.reserve(entries.size());
    for (const auto& entry : entries) ids.push_back(entry.fileId);
    return ids;
}

bool MidiStore::contains(std::uint16_t id) const { return store_.contains(id); }

std::size_t MidiStore::count() const { return store_.count(); }

void MidiStore::refresh() {
    std::lock_guard lock(mutex_);
    tracks_.clear();
}

}
