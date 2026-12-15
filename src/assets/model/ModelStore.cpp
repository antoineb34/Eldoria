#include "model/ModelStore.h"

#include <exception>
#include <stdexcept>
#include <string>

#include "model/ModelDecoder.h"

namespace eld::model {

ModelStore::ModelStore(const eld::cache::Cache& cache)
    : store_(cache.open(eld::cache::IndexId::Models)) {}

NativeModel ModelStore::get(ModelId id) const {
    const auto file = store_.get(id);
    try {
        return ModelDecoder{}.decode(file.decodedBytes());
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode model " + std::to_string(id) + ": " + error.what());
    }
}

std::optional<NativeModel> ModelStore::find(ModelId id) const {
    return contains(id) ? std::optional{get(id)} : std::nullopt;
}

std::vector<ModelId> ModelStore::listIds() const {
    const auto entries = store_.list();
    std::vector<ModelId> ids;
    ids.reserve(entries.size());
    for (const auto& entry : entries) {
        ids.push_back(entry.fileId);
    }
    return ids;
}

bool ModelStore::contains(ModelId id) const {
    return store_.contains(id);
}

std::size_t ModelStore::count() const {
    return store_.count();
}

}
