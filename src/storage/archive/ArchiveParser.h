#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "Archive.h"

namespace eld::archive {

enum class ArchiveParseErrorKind {
    Header,
    FileTable,
    PayloadSize,
    Decompression
};

class ArchiveParseError : public std::runtime_error {
public:
    ArchiveParseError(ArchiveParseErrorKind kind, const std::string& message);

    ArchiveParseErrorKind kind() const noexcept;

private:
    ArchiveParseErrorKind kind_;
};

class ArchiveParser {
public:
    std::optional<Archive> parse(
        const std::vector<std::uint8_t>& cacheFilePayload
    ) const;

    Archive parseOrThrow(
        std::span<const std::uint8_t> cacheFilePayload
    ) const;
};

}
