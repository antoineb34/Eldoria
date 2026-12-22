#include "IntegrityCheck.h"

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <utility>

#include "Cache.h"
#include "DataLock.h"
#include "IndexReader.h"
#include "NativeLayout.h"
#include "Reader.h"

namespace eld::cache {

class IntegrityCheck {
public:
    IntegrityReport scan(const Cache& cache) {
        if (cache.list().empty()) {
            issue("no_indexes", "Cache has no indexes");
            return std::move(report_);
        }
        const auto path = cache.list().front().path.parent_path() / NativeLayout::files.front();
        const DataLock lock(path, LOCK_SH);
        data_.open(path, std::ios::binary | std::ios::ate);
        const std::streamoff size = data_.tellg();
        if (size < 0) {
            issue("dat_unreadable", "Cannot determine DAT size");
            return std::move(report_);
        }

        // The 24-bit sector field caps memory at 64 MiB, including sparse
        // DAT files. Read each referenced sector at most once across all IDXs.
        const auto bytes = static_cast<std::uint64_t>(size);
        const auto blocks = (bytes + Sector::TotalSize - 1) / Sector::TotalSize;
        owners_.resize(std::min<std::uint64_t>(blocks, 1u << 24));
        for (const auto& index : cache.list()) {
            report_.indexes.push_back({index.id, {}});
            auto& counts = report_.indexes.back().counts;
            scanIndex(index, counts);
            report_.totals.slots += counts.slots;
            report_.totals.emptySlots += counts.emptySlots;
            report_.totals.files += counts.files;
            report_.totals.storedBytes += counts.storedBytes;
            report_.totals.sectors += counts.sectors;
        }
        // A short final sector is legal only if its declared payload fits.
        // No active chain may refer to block zero, which is reserved.
        if (bytes % Sector::TotalSize && (blocks > owners_.size() || !owners_.back()))
            issue("unowned_tail", "Short DAT tail has no active chain");
        return std::move(report_);
    }

private:
    void issue(const char* code, const char* message,
               std::optional<IndexId> index = {}, std::optional<std::uint16_t> file = {},
               std::optional<std::uint32_t> sector = {}) {
        ++report_.totals.issueCount;
        if (index) ++report_.indexes.back().counts.issueCount;
        if (report_.issues.size() < 32)
            report_.issues.push_back({code, message, index, file, sector});
    }

    void scanIndex(const Index& index, IntegrityCounts& counts) {
        try {
            IndexReader entries(index);
            counts.slots = entries.entryCount();
            for (std::size_t slot = 0; slot < counts.slots; ++slot) {
                const auto file = static_cast<std::uint16_t>(slot);
                std::optional<IndexEntry> entry;
                try {
                    entry = entries.find(file);
                } catch (const std::runtime_error&) {
                    issue("invalid_entry", "Unreadable or inconsistent IDX entry", index.id, file);
                    continue;
                }
                if (!entry) {
                    ++counts.emptySlots;
                    continue;
                }
                ++counts.files;
                counts.storedBytes += entry->size;
                counts.sectors += (entry->size + Sector::DataSize - 1) / Sector::DataSize;
                scanChain(index.id, file, *entry);
            }
        } catch (const std::runtime_error&) {
            issue("invalid_index", "Unreadable, misaligned or oversized IDX", index.id);
        }
    }

    void scanChain(IndexId index, std::uint16_t file, const IndexEntry& entry) {
        // Reserve zero for an unclaimed sector, even for index 0, file 0.
        const auto owner = ((static_cast<std::uint32_t>(index) + 1u) << 16) | file;
        auto sector = entry.firstSector;
        std::size_t remaining = entry.size;
        for (std::uint32_t chunk = 0; remaining; ++chunk) {
            if (sector >= owners_.size())
                return issue("sector_out_of_bounds", "Sector lies outside DAT", index, file, sector);
            if (owners_[sector] == owner)
                return issue("sector_cycle", "Chain revisits a sector", index, file, sector);
            if (owners_[sector])
                return issue("shared_sector", "Another file references this sector", index, file, sector);
            owners_[sector] = owner;
            const auto bytes = std::min<std::size_t>(remaining, Sector::DataSize);
            SectorHeader header;
            try {
                header = reader_.readSector(data_, sector, bytes).header;
            } catch (const std::out_of_range&) {
                return issue("incomplete_sector", "Cannot read required sector bytes", index, file, sector);
            } catch (const std::runtime_error&) {
                return issue("invalid_header", "Invalid sector header", index, file, sector);
            }
            if (header.fileId != file)
                return issue("file_id", "Sector names another file", index, file, sector);
            if (header.indexId != index)
                return issue("index_id", "Sector names another index", index, file, sector);
            if (header.chunkId != chunk)
                return issue("chunk_id", "Unexpected sector chunk number", index, file, sector);

            remaining -= bytes;
            if (remaining && !header.nextSector)
                return issue("early_end", "Chain ends before the declared size", index, file, sector);
            if (!remaining && header.nextSector)
                return issue("extra_sector", "Chain exceeds the declared size", index, file, sector);
            sector = header.nextSector;
        }
    }

    Reader reader_;
    std::ifstream data_;
    std::vector<std::uint32_t> owners_;
    IntegrityReport report_;
};

IntegrityReport checkIntegrity(const Cache& cache) {
    try {
        return IntegrityCheck{}.scan(cache);
    } catch (const std::system_error&) {
        IntegrityReport report;
        report.totals.issueCount = 1;
        report.issues.push_back({"dat_unreadable", "Cannot open and lock DAT", {}, {}, {}});
        return report;
    }
}

}
