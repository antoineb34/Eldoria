#include <cstdint>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveParser.h"

namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::archive::Archive;
using eld::archive::ArchiveFile;
using eld::archive::ArchiveParser;

const Bytes RawArchive{
    0, 0, 15, 0, 0, 15,
    0, 1,
    0xfe, 0xdc, 0xba, 0x98, 0, 0, 3, 0, 0, 3,
    11, 22, 33
};

}

TEST_CASE("Archive preserves decoded body and member bytes across copies and moves", "[archive]") {
    auto parsed = ArchiveParser{}.parse(RawArchive);
    REQUIRE(parsed.has_value());
    auto& original = *parsed;
    auto copy = original;
    auto assigned = copy;
    assigned = original;

    const auto& member = original.get(0);
    const auto* bytes = member.payload.data();
    auto moved = std::move(original);
    REQUIRE(&moved.get(0) == &member);
    REQUIRE(moved.get(0).payload.data() == bytes);
    REQUIRE(copy.get(0).payload.data() != bytes);

    const Bytes expectedBody(RawArchive.begin() + 6, RawArchive.end());
    REQUIRE(moved.getPayload() == expectedBody);
    REQUIRE(copy.getPayload() == expectedBody);
    REQUIRE(assigned.getPayload() == expectedBody);

    const auto& body = moved.getPayload();
    const auto* bodyBytes = body.data();
    assigned = std::move(moved);
    REQUIRE(&assigned.get(0) == &member);
    REQUIRE(assigned.getPayload().data() == bodyBytes);
    REQUIRE(&moved.getPayload() == &body);

    const ArchiveFile saved = assigned.get(0);
    assigned = std::move(copy);
    REQUIRE(saved.payload == Bytes{11, 22, 33});
    REQUIRE(assigned.get(0).payload == saved.payload);
}
