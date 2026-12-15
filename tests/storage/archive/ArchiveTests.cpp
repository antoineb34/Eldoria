#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveParser.h"
#include "binary/ByteWriter.h"
#include "binary/Compression.h"

namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::archive::Archive;
using eld::archive::ArchiveFile;
using eld::archive::ArchiveParser;
using eld::archive::ArchiveParseError;
using eld::archive::ArchiveParseErrorKind;
using eld::binary::ByteWriter;

const Bytes RawArchive{
    0, 0, 15, 0, 0, 15,
    0, 1,
    0xfe, 0xdc, 0xba, 0x98, 0, 0, 3, 0, 0, 3,
    11, 22, 33
};

Bytes wrapBody(const Bytes& storedBody, std::uint32_t decodedSize) {
    ByteWriter writer;
    writer.writeU24(decodedSize);
    writer.writeU24(static_cast<std::uint32_t>(storedBody.size()));
    writer.writeBytes(storedBody);
    return writer.takeData();
}

void requireParseError(
    const Bytes& bytes,
    ArchiveParseErrorKind kind,
    std::string_view message
) {
    REQUIRE_FALSE(ArchiveParser{}.parse(bytes).has_value());
    try {
        ArchiveParser{}.parseOrThrow(bytes);
        FAIL("Expected an archive parse error");
    }
    catch (const ArchiveParseError& error) {
        REQUIRE(error.kind() == kind);
        REQUIRE(std::string_view(error.what()).find(message) != std::string_view::npos);
    }
}

}

TEST_CASE("Archive parser distinguishes invalid headers, tables and stored sizes", "[archive]") {
    requireParseError(Bytes(5), ArchiveParseErrorKind::Header, "header");
    requireParseError(wrapBody({}, 0), ArchiveParseErrorKind::FileTable, "member count");
    requireParseError(wrapBody({0, 1}, 2), ArchiveParseErrorKind::FileTable, "1 members");
    requireParseError(wrapBody({0xff, 0xff}, 2), ArchiveParseErrorKind::FileTable, "65535");
    requireParseError(
        wrapBody({0, 0, 1}, 3), ArchiveParseErrorKind::PayloadSize, "unclaimed"
    );

    auto truncated = RawArchive;
    truncated.pop_back();
    requireParseError(truncated, ArchiveParseErrorKind::PayloadSize, "stored body");
    truncated[2]--;
    truncated[5]--;
    requireParseError(truncated, ArchiveParseErrorKind::PayloadSize, "member 0");
}

TEST_CASE("Archive parser bounds Bzip2 decoding at each declared size", "[archive]") {
    const Bytes body(RawArchive.begin() + 6, RawArchive.end());
    const auto compressed = eld::binary::compress(body, eld::binary::CompressionType::Bzip2);
    REQUIRE(ArchiveParser{}.parseOrThrow(wrapBody(compressed, body.size())).getPayload() == body);

    auto truncated = compressed;
    truncated.pop_back();
    requireParseError(
        wrapBody(truncated, body.size()), ArchiveParseErrorKind::Decompression, "truncated"
    );
    requireParseError(
        wrapBody(compressed, body.size() + 1), ArchiveParseErrorKind::PayloadSize, "decoded"
    );
    requireParseError(
        wrapBody(compressed, body.size() - 1), ArchiveParseErrorKind::PayloadSize, "expands"
    );
    auto padded = compressed;
    padded.push_back(0);
    requireParseError(
        wrapBody(padded, body.size()), ArchiveParseErrorKind::PayloadSize, "after the end"
    );

    ByteWriter memberBody;
    memberBody.writeU16(1);
    memberBody.writeU32(0x01234567);
    memberBody.writeU24(100);
    memberBody.writeU24(2);
    memberBody.writeBytes(Bytes{0x31, 0x41});
    requireParseError(
        wrapBody(memberBody.data(), memberBody.size()),
        ArchiveParseErrorKind::Decompression, "member 0"
    );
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
