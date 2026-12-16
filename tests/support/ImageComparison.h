#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>

namespace eld::test {

inline std::string describePixelDifference(std::span<const std::uint8_t> expected,
                                           std::span<const std::uint8_t> actual) {
    if (expected.size() != actual.size()) {
        return "Expected " + std::to_string(expected.size()) + " pixel bytes, got " + std::to_string(actual.size());
    }
    const auto [reference, observed] = std::mismatch(expected.begin(), expected.end(), actual.begin());
    if (reference != expected.end()) {
        return "Pixel byte " + std::to_string(reference - expected.begin()) + " expected "
            + std::to_string(*reference) + ", got " + std::to_string(*observed);
    }
    return {};
}

}
