#pragma once

#include "TemporaryDirectory.h"
#include "cache/Cache.h"

#include <array>
#include <fstream>

namespace eld::test {

class CacheFixture {
public:
    explicit CacheFixture(const std::filesystem::path& source = {}) {
        initialize(dataPath(), source);
        for (auto id : Indices) {
            initialize(indexPath(id), source);
        }
    }

    const std::filesystem::path& root() const { return directory_.path(); }
    std::filesystem::path dataPath() const { return root() / "main_file_cache.dat"; }

    std::filesystem::path indexPath(cache::IndexId id) const {
        return root() / ("main_file_cache.idx" + std::to_string(static_cast<unsigned int>(id)));
    }

    cache::Cache cache() const { return cache::Cache(root()); }

private:
    static void initialize(const std::filesystem::path& destination, const std::filesystem::path& source) {
        if (source.empty()) {
            auto stream = std::ofstream(destination, std::ios::binary);
            stream.close();
            if (!stream) {
                throw std::runtime_error("Cannot create disposable cache file " + destination.string());
            }
            return;
        }
        std::filesystem::copy_file(source / destination.filename(), destination);
        std::filesystem::permissions(destination, std::filesystem::perms::owner_write,
                                     std::filesystem::perm_options::add);
    }

    static constexpr std::array Indices{cache::IndexId::Config, cache::IndexId::Models,
                                       cache::IndexId::Animations, cache::IndexId::Midi, cache::IndexId::Maps};
    TemporaryDirectory directory_{"eldoria-cache-test"};
};

}
