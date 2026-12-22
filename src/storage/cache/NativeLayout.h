#pragma once

#include <array>
#include <filesystem>
#include <string_view>

#include "Index.h"

namespace eld::cache {

// Native DAT storage. The order is part of existing project fingerprints.
// Index n uses files[n + 1] and stores n + 1 in the sector header.
struct NativeLayout {
    static constexpr std::array indexes{
        IndexId::Config, IndexId::Models, IndexId::Animations, IndexId::Midi, IndexId::Maps
    };
    static constexpr auto files = std::to_array<std::string_view>({
        "main_file_cache.dat", "main_file_cache.idx0", "main_file_cache.idx1",
        "main_file_cache.idx2", "main_file_cache.idx3", "main_file_cache.idx4"
    });
    static_assert(files.size() == indexes.size() + 1);

    // Copy into a caller-owned staging directory. Markers, sidecars and
    // cleanup of an incomplete destination belong to the enclosing operation.
    static void copyFiles(
        const std::filesystem::path& source,
        const std::filesystem::path& destination,
        std::filesystem::perms addedPermissions = std::filesystem::perms::none
    );
};

}
