#include <algorithm>
#include <cstdint>
#include <future>
#include <latch>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "../../support/NativeFixtures.h"

#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteWriter.h"
#include "binary/Compression.h"
#include "cache/Cache.h"

namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::archive::ArchiveFile;
using eld::archive::ArchiveReader;
using eld::archive::ArchiveReadError;
using eld::archive::ArchiveReadErrorKind;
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

void requireReadError(
    const Bytes& bytes,
    ArchiveReadErrorKind kind,
    std::string_view message
) {
    try {
        ArchiveReader{}.read(bytes);
        FAIL("Expected an archive read error");
    }
    catch (const ArchiveReadError& error) {
        REQUIRE(error.kind() == kind);
        REQUIRE(std::string_view(error.what()).find(message) != std::string_view::npos);
    }
}

}

TEST_CASE("Archive reader distinguishes invalid headers, tables and stored sizes", "[archive]") {
    requireReadError(Bytes(5), ArchiveReadErrorKind::Header, "Truncated archive header");
    requireReadError(wrapBody({}, 0), ArchiveReadErrorKind::FileTable, "member count");
    requireReadError(wrapBody({0, 1}, 2), ArchiveReadErrorKind::FileTable, "1 members");
    requireReadError(wrapBody({0xff, 0xff}, 2), ArchiveReadErrorKind::FileTable, "65535");
    requireReadError(
        wrapBody({0, 0, 1}, 3), ArchiveReadErrorKind::PayloadSize, "unclaimed"
    );

    auto truncated = RawArchive;
    truncated.pop_back();
    requireReadError(truncated, ArchiveReadErrorKind::PayloadSize, "stored body");
    truncated[2]--;
    truncated[5]--;
    requireReadError(truncated, ArchiveReadErrorKind::PayloadSize, "member 0");
}

TEST_CASE("Archive reader bounds Bzip2 decoding at each declared size", "[archive]") {
    const Bytes body(RawArchive.begin() + 6, RawArchive.end());
    const auto compressed = eld::binary::compress(body, eld::binary::CompressionType::Bzip2);
    REQUIRE(ArchiveReader{}.read(wrapBody(compressed, body.size())).payload() == body);

    auto truncated = compressed;
    truncated.pop_back();
    requireReadError(
        wrapBody(truncated, body.size()), ArchiveReadErrorKind::Decompression, "truncated"
    );
    requireReadError(
        wrapBody(compressed, body.size() + 1), ArchiveReadErrorKind::PayloadSize, "decoded"
    );
    requireReadError(
        wrapBody(compressed, body.size() - 1), ArchiveReadErrorKind::PayloadSize, "expands"
    );
    auto padded = compressed;
    padded.push_back(0);
    requireReadError(
        wrapBody(padded, body.size()), ArchiveReadErrorKind::PayloadSize, "after the end"
    );
    padded.erase(padded.begin(), padded.begin() + eld::binary::CompressionHeaderSize);
    requireReadError(
        wrapBody(padded, body.size()), ArchiveReadErrorKind::PayloadSize, "after the end"
    );

    ByteWriter memberBody;
    memberBody.writeU16(1);
    memberBody.writeU32(0x01234567);
    memberBody.writeU24(100);
    memberBody.writeU24(2);
    memberBody.writeBytes(Bytes{0x31, 0x41});
    requireReadError(
        wrapBody(memberBody.data(), memberBody.size()),
        ArchiveReadErrorKind::Decompression, "member 0"
    );
}

TEST_CASE("Archive retains exact stored bytes when raw and compressed members share a body", "[archive]") {
    const Bytes payload(128, 0x81);
    // Use full framing so preservation differs from re-encoding a native member.
    const auto storedStream = eld::binary::compress(payload, eld::binary::CompressionType::Bzip2);

    ByteWriter body;
    body.writeU16(2);
    body.writeU32(1);
    body.writeU24(1);
    body.writeU24(1);
    body.writeU32(2);
    body.writeU24(payload.size());
    body.writeU24(storedStream.size());
    body.writeU8(9);
    body.writeBytes(storedStream);

    const auto archive = ArchiveReader{}.read(wrapBody(body.data(), body.size()));
    REQUIRE(archive.count() == 2);
    CHECK(archive.get(0).payload == Bytes{9});
    CHECK(archive.get(1).payload == payload);
    CHECK(archive.payload() == body.data());
    CHECK(archive.sections().fileData.size == storedStream.size() + 1);

    eld::archive::ArchiveWriter writer(archive);
    CHECK(writer.serializePreservingMembers(archive) == wrapBody(body.data(), body.size()));
    writer.replace(0, {8, 7, 6});
    const auto changed = ArchiveReader{}.read(writer.serializePreservingMembers(archive));
    CHECK(changed.get(0).payload == Bytes{8, 7, 6});
    CHECK(changed.get(1).payload == payload);
    CHECK(changed.get(1).compressed());
    CHECK(std::ranges::equal(std::span(changed.payload()).last(storedStream.size()), storedStream));
}

TEST_CASE("Archive reader and writer round-trip the supplied native config cache", "[archive][cache-fixture]") {
    const auto cachePath = eld::test::nativeFixturePath("ELDORIA_ARCHIVE_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_ARCHIVE_TEST_CACHE to a representative 317 cache");
    }

    const eld::cache::Cache cache(*cachePath);
    const auto store = cache.open(eld::cache::IndexId::Config);
    const ArchiveReader reader;
    CHECK(reader.read(store, 1).contains("title.dat"));
    CHECK(reader.read(store, 2).contains("loc.dat"));
    CHECK(reader.read(store, 3).contains("data"));
    CHECK(reader.read(store, 4).contains("index.dat"));
    CHECK(reader.read(store, 5).contains("map_index"));
    CHECK(reader.read(store, 6).contains("index.dat"));

    using eld::archive::ArchiveCompression;
    for (std::uint16_t id = 1; id <= 8; ++id) {
        CAPTURE(id);
        const auto original = reader.read(store, id);
        REQUIRE(original.count() > 0);
        auto mode = ArchiveCompression::None;
        if (original.header().compressed()) {
            mode = ArchiveCompression::WholeBzip2;
        }
        else if (std::any_of(original.list().begin(), original.list().end(), [](const ArchiveFile& file) {
            return file.compressed();
        })) {
            mode = ArchiveCompression::MemberBzip2;
        }

        const eld::archive::ArchiveWriter writer(original);
        const auto result = reader.read(writer.serialize(mode));
        REQUIRE(result.count() == original.count());
        for (const auto& expected : original.list()) {
            const auto& actual = result.list()[expected.id];
            CHECK(actual.id == expected.id);
            CHECK(actual.nameHash == expected.nameHash);
            CHECK(actual.payload == expected.payload);
        }
    }
}

TEST_CASE("Archive preserves decoded body and member bytes across copies and moves", "[archive]") {
    auto original = ArchiveReader{}.read(RawArchive);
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
    std::latch start(2);
    auto concurrent = std::async(std::launch::async, [&] {
        start.arrive_and_wait();
        return &moved.payload();
    });
    start.arrive_and_wait();
    const auto& body = moved.payload();
    REQUIRE(concurrent.get() == &body);
    REQUIRE(body == expectedBody);
    REQUIRE(copy.payload() == expectedBody);
    REQUIRE(assigned.payload() == expectedBody);

    const auto* bodyBytes = body.data();
    assigned = std::move(moved);
    REQUIRE(&assigned.get(0) == &member);
    REQUIRE(assigned.payload().data() == bodyBytes);
    REQUIRE(&moved.payload() == &body);

    const ArchiveFile saved = assigned.get(0);
    assigned = std::move(copy);
    REQUIRE(saved.payload == Bytes{11, 22, 33});
    REQUIRE(assigned.get(0).payload == saved.payload);
}
