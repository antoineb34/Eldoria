#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>

#include "cache/Cache.h"
#include "assets/model/Model.h"

namespace eld::assets::model {

class ModelStore {
public:
    explicit ModelStore(const cache::Cache& cache);

    std::shared_ptr<const Model> read(ModelId id) const;
    std::shared_ptr<const Model> find(ModelId id) const;
    std::vector<ModelId> listIds() const;
    bool contains(ModelId id) const;
    std::size_t count() const;
    void refresh(std::optional<ModelId> id = std::nullopt) const;

    // Publication is available on marked, isolated working copies of the cache.
    ModelId create(const Model& model);
    void update(ModelId id, const Model& model, const Model* expected = nullptr);

private:
    struct Snapshot {
        std::shared_ptr<const Model> model;
        cache::IndexEntry entry;
    };

    Model decode(const cache::File& file) const;
    std::shared_ptr<const Model> load(ModelId id) const;
    ModelId publish(std::optional<ModelId> id, const Model& model, const Model* expected);

    cache::Cache cache_;
    cache::Store store_;
    mutable std::mutex mutex_;
    mutable std::unordered_map<ModelId, Snapshot> models_;
};

}
