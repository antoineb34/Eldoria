#include "LayoutProbe.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <utility>

#include "NativeLayout.h"
#include "Sector.h"

namespace eld::cache {
namespace {

namespace fs = std::filesystem;
constexpr std::string_view IndexPrefix = "main_file_cache.idx";
constexpr std::string_view Dat2 = "main_file_cache.dat2";

bool numbered(std::string_view name, std::string_view prefix) {
    if (!name.starts_with(prefix)) return false;
    const auto suffix = name.substr(prefix.size());
    return !suffix.empty() && suffix.find_first_not_of("0123456789") == suffix.npos;
}

LayoutReport failure(std::string status, std::string code, const std::string& message) {
    LayoutReport result;
    result.status = std::move(status);
    result.summary = message;
    result.issues.push_back({std::move(code), message});
    return result;
}

LayoutReport inventory(const fs::path& root) {
    const auto directory = fs::status(root);
    if (!fs::exists(directory))
        return failure("missing","missing_root","Cache directory does not exist.");
    if (!fs::is_directory(directory))
        return failure("invalid","not_directory","Select the directory containing the cache files.");

    LayoutReport report;
    bool dat = false, dat2 = false, extra = false, invalid = false;
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto name = entry.path().filename().string();
        const bool index = numbered(name, IndexPrefix);
        if (!index && name != NativeLayout::files.front() && !numbered(name,NativeLayout::files.front()))
            continue;
        // The file inventory is also a CLI response. Bound it even for a directory
        // filled with misleading numeric suffixes. Ignore unrelated sidecars.
        if (report.files.size() == 258)
            return failure("invalid","too_many_files","Too many native cache files to identify one layout.");

        dat |= name == NativeLayout::files.front();
        dat2 |= name == Dat2;
        extra |= name != Dat2 && std::ranges::find(NativeLayout::files,name) == NativeLayout::files.end();
        auto& file = report.files.emplace_back();
        file.name = name;
        if (index) {
            unsigned id = 0;
            const auto end = name.data() + name.size();
            if (std::from_chars(name.data() + IndexPrefix.size(), end, id).ec == std::errc{})
                file.index = id;
        }

        if (!fs::is_regular_file(entry.symlink_status())) {
            report.issues.push_back({"file_type",name + " must be a regular file."});
            invalid = true;
            continue;
        }
        file.bytes = entry.file_size();
        if (index && *file.bytes % IndexEntry::TotalSize == 0)
            file.slots = *file.bytes / IndexEntry::TotalSize;
    }
    std::ranges::sort(report.files, [](const LayoutFile& a, const LayoutFile& b) {
        if (a.index != b.index) return a.index < b.index;
        return a.name < b.name;
    });
    auto stop = [&](const char* status, const char* code, const char* message) {
        report.status = status;
        report.summary = message;
        report.issues.push_back({code,message});
        return std::move(report);
    };

    report.layout = dat ? (dat2 ? "mixed" : "dat") : (dat2 ? "dat2" : "unknown");
    if (dat && dat2)
        return stop("ambiguous","mixed_data","Both DAT and DAT2 are present. Choose a directory with one complete cache.");
    if (invalid)
        return stop("invalid","invalid_storage","A native cache path is not a regular file.");
    if (dat2)
        return stop("unsupported","dat2","DAT2 storage detected. Game and revision are unknown. Only file inventory is available.");
    if (report.files.empty())
        return stop("unknown","unrecognized","No recognized cache files found.");
    if (extra)
        return stop("unsupported","extra_files","Additional native files fall outside the supported DAT layout. Select an isolated cache.");

    bool missing = false;
    for (const auto name : NativeLayout::files) {
        const auto item = std::ranges::find(report.files,name,&LayoutFile::name);
        if (item == report.files.end()) {
            report.issues.push_back({"missing_file","Missing " + std::string(name) + "."});
            missing = true;
            continue;
        }

        // Two native names must not share a physical file. A write through
        // either name would also modify the other logical index or the DAT.
        if (fs::hard_link_count(root / name) > 1) {
            for (auto earlier = report.files.begin(); earlier != item; ++earlier) {
                if (fs::equivalent(root / name,root / earlier->name)) {
                    report.issues.push_back({"aliased_file",item->name + " aliases " + earlier->name + "."});
                    break;
                }
            }
        }
        if (item->index) {
            constexpr auto maxSlots = std::uintmax_t{std::numeric_limits<std::uint16_t>::max()} + 1;
            if (!item->slots)
                report.issues.push_back({"partial_entry",item->name + " has a truncated index entry."});
            else if (*item->slots > maxSlots)
                report.issues.push_back({"file_id_range",item->name + " exceeds the file ID range."});
        } else if (*item->bytes > (std::uintmax_t{1} << 24) * Sector::TotalSize) {
            report.issues.push_back({"sector_id_range","DAT exceeds the 24-bit sector address space."});
        }
    }
    if (!report.issues.empty()) {
        report.status = missing ? "incomplete" : "invalid";
        report.summary = report.issues.front().message;
    } else {
        report.status = "compatible";
        report.summary = "DAT and five indexes match the 317 layout. The game revision and asset codecs are unverified.";
    }
    return report;
}

}

LayoutReport probeLayout(const fs::path& root) {
    try {
        return inventory(root);
    } catch (const fs::filesystem_error&) {
        return failure("inaccessible","metadata_error","Cannot read the cache directory or file metadata.");
    }
}

void requireNativeLayout(const fs::path& root) {
    const auto report = probeLayout(root);
    if (!report.compatible())
        throw std::runtime_error(report.summary + " Run forge CACHE profile for details.");
}

}
