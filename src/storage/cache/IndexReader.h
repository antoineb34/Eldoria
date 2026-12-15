#pragma once

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <optional>

#include "Index.h"

namespace eld::cache {

// Opens one stream for a lookup or scan. The index must outlive the reader.
class IndexReader {
public:
    explicit IndexReader(
        const Index& index
    );

    std::size_t entryCount() const;

    std::optional<IndexEntry> find(
        std::uint16_t fileId
    );

private:
    const Index& index_;
    std::ifstream stream_;
    std::size_t entryCount_;
    std::size_t nextFileId_;
};

}
