#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

#include "File.h"
#include "Index.h"
#include "Reader.h"
#include "Writer.h"

namespace eld::cache {

class Store {
public:
    Store(
        std::filesystem::path dataPath,
        Index index
    );

    File get(
        std::uint16_t fileId
    ) const;

    // Returns nullopt for an empty slot or an ID past a valid index's end.
    // Checks the index length and the requested record's structure.
    std::optional<FileEntry> find(
        std::uint16_t fileId
    ) const;

    std::vector<FileEntry> list() const;

    bool contains(
        std::uint16_t fileId
    ) const;

    std::size_t count() const;

    std::uint16_t create(
        FileData data,
        FileIdAllocationPolicy policy = FileIdAllocationPolicy::Reuse
    );

    void update(
        std::uint16_t fileId,
        FileData data
    );

private:
    friend class Cache;

    Store(
        std::filesystem::path dataPath,
        Index index,
        std::shared_ptr<const std::vector<Index>> indexes
    );

    std::filesystem::path dataPath_;
    Index index_;

    Reader reader_;
    Writer writer_;
};

}
