#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "ModelHandle.h"
#include "ModelResource.h"

namespace eld::render {

class ModelManager {
public:
    ModelManager() = default;
    ModelManager(const ModelManager&) = delete;
    ModelManager& operator=(const ModelManager&) = delete;

    ModelHandle create(ModelResource resource);
    const ModelResource* find(ModelHandle handle) const noexcept;
    const ModelResource& get(ModelHandle handle) const;
    bool isValid(ModelHandle handle) const noexcept;
    void destroy(ModelHandle handle);
    std::size_t size() const noexcept { return size_; }

private:
    struct Slot {
        std::optional<ModelResource> resource;
        std::uint32_t generation = 1;
    };

    std::vector<Slot> slots_;
    std::size_t size_ = 0;
};

}
