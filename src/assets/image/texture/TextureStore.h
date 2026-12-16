#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"
#include "image/IndexedImage.h"

namespace eld::assets::image {

using TextureId = std::uint16_t;

class TextureStore {
public:
    explicit TextureStore(const cache::Cache& cache);

    std::shared_ptr<const IndexedImage> read(TextureId id) const;
    std::shared_ptr<const IndexedImage> find(TextureId id) const;
    std::vector<TextureId> listIds() const;
    bool contains(TextureId id) const;
    std::size_t count() const;

    TextureId create(const IndexedImage& image);
    void update(TextureId id, const IndexedImage& image, const IndexedImage* expected = nullptr);
    void refresh() const;

private:
    const archive::Archive& archive() const;
    IndexedImage decode(const archive::Archive& source, TextureId id) const;
    TextureId write(std::optional<TextureId> id, const IndexedImage& image, const IndexedImage* expected = nullptr);

    cache::Store config_;
    mutable std::mutex mutex_;
    mutable std::optional<archive::Archive> archive_;
    mutable std::unordered_map<TextureId, std::shared_ptr<const IndexedImage>> images_;
};

}
