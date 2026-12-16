#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace eld::assets::metadata {

class ModelFlags {
public:
    explicit ModelFlags(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {
        constexpr auto MaxModels = std::size_t{std::numeric_limits<std::uint16_t>::max()} + 1;
        if (bytes_.size() > MaxModels) {
            throw std::runtime_error("Invalid native model flag table size");
        }
    }

    std::size_t count() const { return bytes_.size(); }
    std::uint8_t get(std::uint16_t id) const { return id < count() ? bytes_[id] : 0; }
    void include(std::uint16_t id) { bytes_.resize(std::max(count(), std::size_t{id} + 1)); }
    const std::vector<std::uint8_t>& bytes() const { return bytes_; }
    std::vector<std::uint8_t> takeBytes() { return std::move(bytes_); }

private:
    std::vector<std::uint8_t> bytes_;
};

}
