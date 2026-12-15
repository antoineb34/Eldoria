#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <span>
#include <string>
#include <vector>

namespace eld::binary {

class ByteReader {
public:
    // The input storage must outlive the reader and any spans returned by it.
    explicit ByteReader(
        std::span<const std::uint8_t> data
    );

    explicit ByteReader(
        const std::vector<std::uint8_t>& data
    );

    template <typename Range>
        requires (!std::ranges::borrowed_range<Range> &&
                  std::constructible_from<std::span<const std::uint8_t>, Range>)
    explicit ByteReader(Range&&) = delete;

    std::uint8_t readU8();
    std::uint16_t readU16();
    std::uint32_t readU24();
    std::uint32_t readU32();
    std::uint64_t readU64();

    std::int8_t readI8();
    std::int16_t readI16();
    std::int32_t readI32();

    int readSignedSmart();
    int readUnsignedSmart();

    std::vector<std::uint8_t> readBytes(
        std::size_t amount
    );

    std::span<const std::uint8_t> readSpan(
        std::size_t amount
    );

    std::string readTerminatedString(
        std::uint8_t terminator
    );

    void skip(
        std::size_t amount
    );

    void setPosition(
        std::size_t position
    );

    std::size_t position() const;
    std::size_t remaining() const;

    bool atEnd() const;

    bool canRead(
        std::size_t amount
    ) const;

private:
    std::uint8_t peekU8() const;

    void requireReadable(
        std::size_t amount
    ) const;

    void requirePosition(
        std::size_t position
    ) const;

private:
    std::span<const std::uint8_t> data_;
    std::size_t position_ = 0;
};

}
