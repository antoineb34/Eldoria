#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace eld::archive::format {

inline constexpr std::size_t HeaderSize = 6;
inline constexpr std::size_t FileCountSize = 2;
inline constexpr std::size_t TableEntrySize = 10;
inline constexpr std::size_t MaxSize = 0xFFFFFF;
inline constexpr std::size_t MaxFileCount = std::numeric_limits<std::uint16_t>::max();
inline constexpr std::array<std::uint8_t, 4> Bzip2Prefix{'B', 'Z', 'h', '1'};

}
