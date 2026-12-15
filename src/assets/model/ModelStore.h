#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "cache/Cache.h"
#include "model/ModelId.h"
#include "model/NativeModel.h"

namespace eld::model {

class ModelStore {
public:
    explicit ModelStore(const eld::cache::Cache& cache);

    NativeModel get(ModelId id) const;
    std::optional<NativeModel> find(ModelId id) const;
    std::vector<ModelId> listIds() const;
    bool contains(ModelId id) const;
    std::size_t count() const;

    ModelId create(const NativeModel& model);
    void update(ModelId id, const NativeModel& model);

private:
    ModelId publish(std::optional<ModelId> id, const NativeModel& model);

    eld::cache::Cache cache_;
    eld::cache::Store store_;
};

}
