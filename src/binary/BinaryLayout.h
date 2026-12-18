#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <stdexcept>

namespace eld::binary {

struct BinarySection {
    std::string name;
    std::size_t offset;
    std::size_t size;
    std::string decodedValue;
};

class BinaryLayout {
public:
    void clear() {
        sections_.clear();
    }

    void add(
        std::string_view name,
        std::size_t offset,
        std::size_t size) {

        if (size != 0)
            sections_.push_back({
                std::string(name), offset, size
            });
    }

    void opcode(
        std::uint8_t code,
        std::string_view name,
        std::size_t begin,
        std::size_t end,
        std::string_view decodedValue = {}) {

        if (end < begin)
            throw std::logic_error("Invalid opcode range");

        add(
            std::to_string(code) + " - " +
                std::string(name),
            begin,
            end - begin);

        if (end > begin)
            sections_.back().decodedValue = decodedValue;
    }

    bool covers(std::size_t payloadSize) const noexcept {
        std::size_t cursor = 0;

        for (const auto& section : sections_) {
            if (section.offset != cursor ||
                cursor > payloadSize ||
                section.size > payloadSize - cursor) {
                return false;
            }

            cursor += section.size;
        }

        return cursor == payloadSize;
    }

    const std::vector<BinarySection>& sections() const {
        return sections_;
    }

private:
    std::vector<BinarySection> sections_;
};

}
