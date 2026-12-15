#include "TextureManager.h"

#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace eld::render {
namespace {

std::out_of_range invalidHandle(TextureHandle handle) {
    return std::out_of_range(
        "Invalid texture handle " + std::to_string(handle.index) +
        " generation " + std::to_string(handle.generation));
}

}

TextureHandle TextureManager::create(TextureResource resource) {
    const auto pixels = static_cast<std::uint64_t>(resource.width) * resource.height;
    if (pixels == 0 || resource.rgba.size() % 4 != 0 || resource.rgba.size() / 4 != pixels) {
        throw std::invalid_argument("Render texture " + std::to_string(resource.width) + "x" +
            std::to_string(resource.height) + " has " + std::to_string(resource.rgba.size()) +
            " RGBA bytes");
    }

    for (std::size_t index = 0; index < slots_.size(); ++index) {
        auto& slot = slots_[index];
        if (!slot.resource && slot.generation != 0) {
            slot.resource.emplace(std::move(resource));
            ++size_;
            return {static_cast<std::uint32_t>(index), slot.generation};
        }
    }

    if (slots_.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::overflow_error("No texture handle slots remain");
    }
    const auto index = static_cast<std::uint32_t>(slots_.size());
    slots_.push_back(Slot{std::move(resource)});
    ++size_;
    return {index, slots_.back().generation};
}

const TextureResource* TextureManager::find(TextureHandle handle) const noexcept {
    if (handle.index >= slots_.size()) {
        return nullptr;
    }

    const auto& slot = slots_[handle.index];
    if (slot.generation != handle.generation || !slot.resource) {
        return nullptr;
    }
    return &*slot.resource;
}

const TextureResource& TextureManager::get(TextureHandle handle) const {
    if (const auto* resource = find(handle)) {
        return *resource;
    }
    throw invalidHandle(handle);
}

bool TextureManager::isValid(TextureHandle handle) const noexcept {
    return find(handle) != nullptr;
}

void TextureManager::destroy(TextureHandle handle) {
    if (!isValid(handle)) {
        throw invalidHandle(handle);
    }

    auto& slot = slots_[handle.index];
    slot.resource.reset();
    // Generation zero marks an exhausted slot and prevents old handles reviving.
    ++slot.generation;
    --size_;
}

}
