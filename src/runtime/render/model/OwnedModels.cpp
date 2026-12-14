#include "OwnedModels.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace eld::render {

OwnedModels::OwnedModels(ModelManager& manager) noexcept
    : manager_(&manager) {}

OwnedModels::~OwnedModels() {
    clear();
}

OwnedModels::OwnedModels(OwnedModels&& other) noexcept
    : manager_(other.manager_) {
    handles_.swap(other.handles_);
}

OwnedModels& OwnedModels::operator=(OwnedModels&& other) noexcept {
    if (this != &other) {
        clear();
        manager_ = other.manager_;
        handles_.swap(other.handles_);
    }
    return *this;
}

ModelHandle OwnedModels::create(ModelResource resource) {
    handles_.push_back({});
    try {
        handles_.back() = manager_->create(std::move(resource));
        return handles_.back();
    } catch (...) {
        handles_.pop_back();
        throw;
    }
}

void OwnedModels::transfer(ModelHandle handle, OwnedModels& destination) {
    if (this == &destination) {
        return;
    }
    if (manager_ != destination.manager_) {
        throw std::invalid_argument("Cannot transfer models between different managers");
    }

    const auto owned = std::find(handles_.begin(), handles_.end(), handle);
    if (owned != handles_.end()) {
        destination.handles_.push_back(handle);
        *owned = handles_.back();
        handles_.pop_back();
    }
}

void OwnedModels::retire(ModelHandle handle) noexcept {
    const auto owned = std::find(handles_.begin(), handles_.end(), handle);
    if (owned != handles_.end()) {
        if (manager_->isValid(handle)) {
            manager_->destroy(handle);
        }
        *owned = handles_.back();
        handles_.pop_back();
    }
}

void OwnedModels::clear() noexcept {
    for (const auto handle : handles_) {
        if (manager_->isValid(handle)) {
            manager_->destroy(handle);
        }
    }
    handles_.clear();
}

}
