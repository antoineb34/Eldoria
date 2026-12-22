#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"
#include "font/BitmapFont.h"

namespace eld::font {

class FontStore {
public:
    explicit FontStore(const cache::Cache& cache);

    std::shared_ptr<const BitmapFont> read(std::uint16_t id) const;
    std::shared_ptr<const BitmapFont> read(std::string_view name) const;
    std::shared_ptr<const BitmapFont> find(std::uint16_t id) const;
    std::vector<std::uint16_t> listIds() const;
    // A title archive member ID is independent of a widget's font slot.
    std::string_view name(std::uint16_t id) const;
    bool contains(std::uint16_t id) const;
    std::size_t count() const;
    void refresh();

private:
    std::shared_ptr<const BitmapFont> findMember(const archive::ArchiveFile* member) const;

    cache::Store config_;
    archive::Archive archive_;
    mutable std::mutex mutex_;
    mutable std::unordered_map<std::uint16_t, std::shared_ptr<const BitmapFont>> fonts_;
};

}
