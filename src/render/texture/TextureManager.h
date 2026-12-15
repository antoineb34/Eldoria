#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "TextureHandle.h"
#include "TextureResource.h"

namespace eld::render {

class TextureManager {
public:
    TextureManager() = default;
    TextureManager(const TextureManager&) = delete;
    TextureManager& operator=(const TextureManager&) = delete;

    TextureHandle create(TextureResource resource);
    const TextureResource* find(TextureHandle handle) const noexcept;
    const TextureResource& get(TextureHandle handle) const;
    bool isValid(TextureHandle handle) const noexcept;
    void destroy(TextureHandle handle);
    std::size_t size() const noexcept { return size_; }

private:
    struct Slot {
        std::optional<TextureResource> resource;
        std::uint32_t generation = 1;
    };

    std::vector<Slot> slots_;
    std::size_t size_ = 0;
};

}
