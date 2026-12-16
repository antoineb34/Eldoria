#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "archive/ArchiveHashes.h"

namespace eld::assets::image {

inline constexpr std::uint16_t TitleArchiveId = 1;
inline constexpr std::string_view TitleJpegName = "title.dat";
inline constexpr std::string_view TitleIndexName = "index.dat";
inline constexpr std::array<std::string_view, 4> TitleFontNames{
    "p11_full.dat", "p12_full.dat", "b12_full.dat", "q8_full.dat"
};

constexpr bool isTitleFont(std::uint32_t hash) {
    for (const auto name : TitleFontNames) {
        if (archive::hashName(name) == hash) return true;
    }
    return false;
}

}
