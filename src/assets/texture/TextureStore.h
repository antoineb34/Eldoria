#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <string>
#include <string_view>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"
#include "texture/NativeImage.h"
#include "texture/ImageDecoder.h"

namespace eld::texture
{

    class TextureStore
    {
    public:
        explicit TextureStore(
            const eld::cache::Cache &cache);

        const NativeImage &get(
            std::uint16_t id) const;

        const NativeImage *find(
            std::uint16_t id) const;

        std::vector<std::uint16_t> listIds() const;

        bool contains(
            std::uint16_t id) const;

        std::size_t count() const;

    private:
        static constexpr auto CacheIndex =
            eld::cache::IndexId::Config;

        static constexpr std::uint16_t
            TextureArchiveId = 6;

        static constexpr std::string_view
            IndexFileName = "index.dat";

        static constexpr std::string_view
            TextureFileExtension = ".dat";

        NativeImage load(
            std::uint16_t id) const;

        std::string fileName(
            std::uint16_t id) const;

        eld::archive::Archive archive_;
        ImageDecoder decoder_;
        mutable std::mutex textureCacheMutex_;

        mutable std::unordered_map<
            std::uint16_t,
            NativeImage>
            textureCache_;
    };

}
