#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

#include "cache/Cache.h"
#include "assets/model/Model.h"

namespace eld::assets::model {

using ModelId = std::uint16_t;

class ModelStore {
public:
    explicit ModelStore(const eld::cache::Cache& cache);

    std::shared_ptr<const Model> read(ModelId id) const;
    std::shared_ptr<const Model> find(ModelId id) const;
    std::vector<ModelId> listIds() const;
    bool contains(ModelId id) const;
    std::size_t count() const;

    // Publication requires a marked, caller-isolated cache copy.
    ModelId create(const Model& model);
    void update(ModelId id, const Model& model, const Model* expected = nullptr);
    void refresh() const;

private:
    ModelId publish(std::optional<ModelId> id, const Model& model, const Model* expected);

    eld::cache::Cache cache_;
    eld::cache::Store store_;
    mutable std::mutex mutex_;
    mutable std::unordered_map<ModelId, std::shared_ptr<const Model>> models_;
};

}
