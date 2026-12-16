#pragma once

#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "binary/ByteWriter.h"

namespace eld::definition {

// Shared wire operations for zero-terminated, opcode-based config records.
class DefinitionRecordWriter : public binary::ByteWriter {
public:
    explicit DefinitionRecordWriter(std::string_view name) : name_(name) {}

    void flag(std::uint8_t opcode, bool present) {
        if (present) writeU8(opcode);
    }

    template<auto Write, class Value>
    void field(std::uint8_t opcode, Value value, Value defaultValue) {
        if (value != defaultValue) {
            writeU8(opcode);
            (this->*Write)(value);
        }
    }

    template<auto Write, class Value>
    void field(std::uint8_t opcode, std::optional<Value> value) {
        if (value) {
            writeU8(opcode);
            (this->*Write)(*value);
        }
    }

    void text(std::uint8_t opcode, std::string_view value, std::string_view defaultValue = {}) {
        if (value == defaultValue) return;
        if (value.find('\n') != std::string_view::npos) fail("text contains a native string terminator");
        if (value.size() >= MaxRecordSize) fail("text exceeds the native record size");
        writeU8(opcode);
        writeTerminatedString(value, 10);
    }

    void optionalId(std::optional<std::uint16_t> id) {
        if (id == AbsentId) fail("identifier uses the reserved value 65535");
        writeU16(id.value_or(AbsentId));
    }

    void idField(std::uint8_t opcode, std::optional<std::uint16_t> id) {
        if (id) {
            writeU8(opcode);
            optionalId(id);
        }
    }

    void count(std::size_t size) {
        if (size > std::numeric_limits<std::uint8_t>::max()) fail("list exceeds 255 entries");
        writeU8(static_cast<std::uint8_t>(size));
    }

    std::vector<std::uint8_t> finish() {
        writeU8(0);
        if (size() > MaxRecordSize) fail("record exceeds the 16-bit index length");
        return takeData();
    }

    [[noreturn]] void fail(std::string_view message) const {
        throw std::invalid_argument(std::string(name_) + ": " + std::string(message));
    }

private:
    static constexpr auto AbsentId = std::numeric_limits<std::uint16_t>::max();
    static constexpr auto MaxRecordSize = std::numeric_limits<std::uint16_t>::max();
    std::string_view name_;
};

}
