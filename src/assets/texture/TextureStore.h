#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"
#include "texture/ImageDecoder.h"
#include "texture/ImageEncoder.h"

namespace eld::texture {

using TextureId = std::uint16_t;

class TextureStore {
public:
    explicit TextureStore(const cache::Cache& cache);

    std::shared_ptr<const NativeImage> get(TextureId id) const;
    std::shared_ptr<const NativeImage> find(TextureId id) const;
    std::vector<TextureId> listIds() const;
    bool contains(TextureId id) const;
    std::size_t count() const;

    TextureId create(const NativeImage& image);
    void update(TextureId id, const NativeImage& image);

private:
    const archive::Archive& archive() const;
    NativeImage decode(const archive::Archive& source, TextureId id) const;
    TextureId write(std::optional<TextureId> id, const NativeImage& image);

    cache::Store config_;
    mutable std::mutex mutex_;
    mutable std::optional<archive::Archive> archive_;
    mutable std::unordered_map<TextureId, std::shared_ptr<const NativeImage>> images_;
    ImageDecoder decoder_;
    ImageEncoder encoder_;
};

}
