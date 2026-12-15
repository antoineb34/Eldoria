#include <catch2/catch_test_macros.hpp>

#include <array>
#include <concepts>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"

namespace {

using eld::binary::ByteReader;
using eld::binary::ByteWriter;
using Bytes = std::vector<std::uint8_t>;
using ByteArray = std::array<std::uint8_t, 2>;

static_assert(std::constructible_from<ByteReader, const Bytes&>);
static_assert(std::constructible_from<ByteReader, ByteArray&>);
static_assert(std::constructible_from<ByteReader, std::span<const std::uint8_t>>);
static_assert(!std::constructible_from<ByteReader, Bytes>);
static_assert(!std::constructible_from<ByteReader, const Bytes>);
static_assert(!std::constructible_from<ByteReader, ByteArray>);
static_assert(!std::constructible_from<ByteReader, const ByteArray>);

}

TEST_CASE("ByteReader borrows live storage and returns spans into it") {
    Bytes bytes{1, 2, 3};
    ByteReader reader(bytes);
    bytes[0] = 4;
    CHECK(reader.readU8() == 4);
    const auto rest = reader.readSpan(2);
    CHECK(rest.data() == bytes.data() + 1);
    CHECK(reader.atEnd());
}

TEST_CASE("ByteWriter supports edits sourced from its own bytes") {
    ByteWriter writer(Bytes{1, 2, 3, 4});
    const std::span<const std::uint8_t> bytes(writer.data());

    SECTION("Append may reallocate") {
        writer.writeBytes(writer.data());
        CHECK(writer.data() == Bytes{1, 2, 3, 4, 1, 2, 3, 4});
    }
    SECTION("Insertion is valid when no reallocation is needed") {
        writer.reserve(16);
        writer.insertBytes(1, std::span(writer.data()).subspan(1, 2));
        CHECK(writer.data() == Bytes{1, 2, 3, 2, 3, 4});
    }
    SECTION("Fixed-size overwrites may overlap in either direction") {
        writer.setBytes(1, bytes.first(3));
        CHECK(writer.data() == Bytes{1, 1, 2, 3});
        writer.setBytes(0, std::span(writer.data()).subspan(1));
        CHECK(writer.data() == Bytes{1, 2, 3, 3});
    }
    SECTION("Replacement may grow") {
        writer.replaceBytes(1, 1, bytes.subspan(1));
        CHECK(writer.data() == Bytes{1, 2, 3, 4, 3, 4});
    }
    SECTION("Replacement may shrink with an overlapping source") {
        writer.replaceBytes(0, 3, bytes.subspan(2));
        CHECK(writer.data() == Bytes{3, 4, 4});
    }
    SECTION("Replacement may overwrite without resizing") {
        writer.replaceBytes(1, 3, bytes.first(3));
        CHECK(writer.data() == Bytes{1, 1, 2, 3});
    }
}

TEST_CASE("ByteWriter emits terminated strings readable by ByteReader") {
    ByteWriter writer;
    writer.writeTerminatedString("classic", 10);
    writer.writeNullTerminatedString("zero");
    writer.writeTerminatedString("", 0xff);
    writer.writeTerminatedString(std::string_view("a\0b", 3), 10);

    ByteReader reader(writer.data());
    CHECK(reader.readTerminatedString(10) == "classic");
    CHECK(reader.readTerminatedString(0) == "zero");
    CHECK(reader.readTerminatedString(0xff).empty());
    CHECK(reader.readTerminatedString(10) == std::string_view("a\0b", 3));
    CHECK(reader.atEnd());

    const auto original = writer.data();
    CHECK_THROWS_AS(writer.writeTerminatedString("bad\nvalue", 10), std::invalid_argument);
    CHECK_THROWS_AS(writer.writeNullTerminatedString(std::string("bad\0value", 9)), std::invalid_argument);
    CHECK(writer.data() == original);
}

TEST_CASE("ByteWriter can append a terminated string already in its buffer") {
    ByteWriter writer(Bytes{'a', 'b'});
    const std::string_view value(reinterpret_cast<const char*>(writer.data().data()), 2);
    writer.writeTerminatedString(value, 10);
    CHECK(writer.data() == Bytes{'a', 'b', 'a', 'b', 10});
}
