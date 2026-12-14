#pragma once

#include <vector>

#include "ModelManager.h"

namespace eld::render {

// Retires a group's model handles while its manager still owns the resources.
class OwnedModels {
public:
    explicit OwnedModels(ModelManager& manager) noexcept;
    ~OwnedModels();

    OwnedModels(OwnedModels&& other) noexcept;
    OwnedModels& operator=(OwnedModels&& other) noexcept;

    ModelHandle create(ModelResource resource);
    // Transfers a handle if this group owns it.
    void transfer(ModelHandle handle, OwnedModels& destination);
    void retire(ModelHandle handle) noexcept;
    void clear() noexcept;

private:
    ModelManager* manager_;
    std::vector<ModelHandle> handles_;
};

}
