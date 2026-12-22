#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <ostream>
#include <span>
#include <string>

namespace eld::binary {

inline std::string hexText(std::span<const std::uint8_t> bytes) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string text;
    for (auto value : bytes) {
        if (!text.empty()) text += ' ';
        text += digits[value >> 4];
        text += digits[value & 15];
    }
    return text;
}

inline std::string asciiText(std::span<const std::uint8_t> bytes) {
    std::string text;
    for (auto value : bytes)
        text += value >= 32 && value <= 126 ? static_cast<char>(value) : '.';
    return text;
}

// Byte offsets are relative to the complete payload, including for a subrange.
inline void writeHexRows(std::ostream& out, std::span<const std::uint8_t> bytes, std::size_t offset) {
    const auto flags = out.flags();
    const auto fill = out.fill();
    while (!bytes.empty()) {
        const auto row = bytes.first(std::min<std::size_t>(16, bytes.size()));
        out << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << offset
            << "  " << hexText(row) << "  " << asciiText(row) << '\n';
        bytes = bytes.subspan(row.size());
        offset += row.size();
    }
    out.flags(flags);
    out.fill(fill);
}

}
