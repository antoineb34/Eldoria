#pragma once

#include <algorithm>
#include <cstddef>
#include <stdexcept>

namespace eld::elforge {

class BinarySelection {
public:
    void reset() noexcept {
        first = last = anchor_ = 0;
        anchored_ = false;
    }

    void set(std::size_t begin, std::size_t end,
             std::size_t size) {
        if (begin > end || end > size)
            throw std::out_of_range("Invalid binary selection");

        first = begin;
        last = end;
        anchor_ = begin;
        anchored_ = begin != end;
    }

    void click(std::size_t position, bool extend,
               std::size_t size) {
        if (position >= size)
            throw std::out_of_range("Invalid byte position");

        if (!extend || !anchored_) {
            anchor_ = position;
            anchored_ = true;
        }

        first = std::min(anchor_, position);
        last = std::max(anchor_, position) + 1;
    }

    std::size_t first = 0;
    std::size_t last = 0;

private:
    std::size_t anchor_ = 0;
    bool anchored_ = false;
};

}
