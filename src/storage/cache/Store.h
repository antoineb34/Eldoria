#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <vector>

#include "File.h"
#include "Index.h"
#include "Reader.h"
#include "Writer.h"

namespace eld::cache {

class WriteConflict : public std::runtime_error {
public:
    WriteConflict() : std::runtime_error("Cache entry changed before publication") {}
};

class Store {
public:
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

    // Includes empty IDX slots. Append starts after the last slot.
    std::size_t slotCount() const;

    std::uint16_t create(
        FileData data,
        FileIdAllocationPolicy policy = FileIdAllocationPolicy::Reuse
    );

    void update(
        std::uint16_t fileId,
        FileData data
    );

    // Compare the append-only entry under the writer lock and return an owned readback.
    File replace(const File& expected, FileData data);

private:
    friend class Cache;

    Store(
        std::filesystem::path dataPath,
        Index index,
        std::vector<Index> indexes,
        std::optional<std::weak_ptr<const std::thread::id>> stagedEdit
    );

    std::filesystem::path dataPath_;
    Index index_;
    std::optional<std::weak_ptr<const std::thread::id>> stagedEdit_;

    Reader reader_;
    Writer writer_;
};

}
