#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <stdexcept>

namespace eld::binary {

struct BinaryField {
    std::string name;
    std::size_t offset;
    std::size_t size;
};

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
        fields_.clear();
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

    // Semantic spans can overlap and need not cover the record. They are
    // separate from the physical section partition used by binary inspection.
    void field(std::string_view name, std::size_t begin, std::size_t end) {
        if (end < begin) throw std::logic_error("Invalid field range");
        if (end > begin) fields_.push_back({std::string(name),begin,end-begin});
    }

    const std::vector<BinaryField>& fields() const noexcept { return fields_; }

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

        if (cursor != payloadSize) return false;
        for (const auto& field:fields_)
            if (field.offset>payloadSize || field.size>payloadSize-field.offset)
                return false;
        return true;
    }

    const std::vector<BinarySection>& sections() const {
        return sections_;
    }

private:
    std::vector<BinarySection> sections_;
    std::vector<BinaryField> fields_;
};

}
