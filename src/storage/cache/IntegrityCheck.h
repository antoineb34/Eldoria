#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Index.h"

namespace eld::cache {

class Cache;

// File, byte and sector counts describe the nonempty, well-formed IDX
// declarations even when their DAT chains later fail verification.
struct IntegrityCounts {
    std::uint64_t slots = 0;
    std::uint64_t emptySlots = 0;
    std::uint64_t files = 0;
    std::uint64_t storedBytes = 0;
    std::uint64_t sectors = 0;
    std::uint64_t issueCount = 0;
};

struct IndexIntegrity {
    IndexId index;
    IntegrityCounts counts;
};

struct IntegrityIssue {
    std::string code;
    std::string message;
    std::optional<IndexId> index;
    std::optional<std::uint16_t> file;
    std::optional<std::uint32_t> sector;
};

struct IntegrityReport {
    IntegrityCounts totals;
    std::vector<IndexIntegrity> indexes;
    // One failure per broken index, entry or chain. Keep the first 32.
    std::vector<IntegrityIssue> issues;

    bool valid() const { return totals.issueCount == 0; }
};

// Read all referenced 317 sector chains under one shared DAT lock. Unused
// sectors are legal after append-only updates. No payload codec is invoked.
IntegrityReport checkIntegrity(const Cache& cache);

}
