#pragma once

#include <string>
#include <string_view>

namespace eld::forge {

// Native records expose byte strings. Latin-1 code points give each byte
// a reversible representation in JSON's UTF-8 strings.
inline std::string nativeTextUtf8(std::string_view bytes) {
    std::string result;
    for (const unsigned char byte : bytes) {
        if (byte >= 128) {
            result.push_back(static_cast<char>(0xc0 | (byte >> 6)));
            result.push_back(static_cast<char>(0x80 | (byte & 63)));
        } else {
            result.push_back(static_cast<char>(byte));
        }
    }
    return result;
}

} // namespace eld::forge
