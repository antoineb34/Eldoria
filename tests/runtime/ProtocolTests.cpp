#include <array>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "HelloPackets.h"
#include "Opcodes.h"
#include "PacketDecoder.h"
#include "PacketFraming.h"
#include "WalkPackets.h"
#include "WorldPackets.h"

using namespace eld::protocol;

TEST_CASE("TCP frame decoder handles each split point and coalesced frames")
{
    const auto frame = encode(ClientHello{2});
    REQUIRE(frame == std::vector<std::uint8_t>{0, 2, 1, 0, 2});

    for (std::size_t split = 0; split < frame.size(); ++split) {
        PacketDecoder decoder;
        decoder.append(std::span(frame).first(split));
        CHECK_FALSE(decoder.next());
        decoder.append(std::span(frame).subspan(split));
        decoder.append(frame);
        for (int count = 0; count < 2; ++count) {
            const auto packet = decoder.next();
            REQUIRE(packet);
            CHECK(decodeClientHello(*packet).protocolVersion == 2);
        }
        CHECK_FALSE(decoder.next());
        CHECK_FALSE(decoder.hasPendingBytes());
    }

    PacketDecoder decoder;
    decoder.append(std::array<std::uint8_t, 3>{0x10, 0x01, 1});
    CHECK_THROWS(decoder.next());
    CHECK_THROWS(framePacket(1, std::vector<std::uint8_t>(MaxPacketPayload + 1)));
}

TEST_CASE("Walk request encodes phase-independent values and rejects invalid payloads")
{
    const WalkRequest request{0x01020304, {3232, 3233, 0}, {{-1, 0}, {1, 1}}};
    const auto frame = encode(request);
    REQUIRE(frame == std::vector<std::uint8_t>{
        0, 15, 2, 1, 2, 3, 4, 0x0c, 0xa0, 0x0c, 0xa1, 0, 0, 2, 0xff, 0, 1, 1});
    PacketDecoder decoder;
    decoder.append(frame);
    auto packet = decoder.next();
    REQUIRE(packet);
    const auto decoded = decodeWalkRequest(*packet);
    CHECK(decoded.sequence == request.sequence);
    CHECK(decoded.source == request.source);
    CHECK(decoded.steps == request.steps);

    SECTION("Truncated or trailing bytes") {
        packet->payload.pop_back();
        CHECK_THROWS(decodeWalkRequest(*packet));
        packet->payload.insert(packet->payload.end(), {0, 0});
        CHECK_THROWS(decodeWalkRequest(*packet));
    }
    SECTION("Invalid step") {
        packet->payload.back() = 2;
        CHECK_THROWS(decodeWalkRequest(*packet));
    }
    SECTION("Invalid count") {
        packet->payload[9] = 2;
        packet->payload[10] = 1;
        CHECK_THROWS(decodeWalkRequest(*packet));
    }
    SECTION("Maximum route") {
        WalkRequest longRoute{1, {1, 1, 0}, std::vector<WalkStep>(MaxWalkSteps, {1, 0})};
        decoder.append(encode(longRoute));
        CHECK(decodeWalkRequest(*decoder.next()).steps.size() == MaxWalkSteps);
        longRoute.steps.push_back({1, 0});
        CHECK_THROWS(encode(longRoute));
    }
}

TEST_CASE("World join and roster carry explicit identities and movement progress")
{
    PacketDecoder decoder;
    const auto join = encode(WorldJoined{7, 600});
    CHECK(join == std::vector<std::uint8_t>{0, 6, 3, 0, 0, 0, 7, 2, 88});
    decoder.append(join);
    auto packet = decoder.next();
    REQUIRE(packet);
    CHECK(decodeWorldJoined(*packet).selfId == 7);
    CHECK(decodeWorldJoined(*packet).tickMilliseconds == 600);

    WorldSnapshot snapshot{
        34, 8, WalkOutcome::Accepted, 2,
        {{7, {3232, 3233, 0}, Facing::West}, {9, {3231, 3233, 0}, Facing::South}}
    };
    const auto bytes = encode(snapshot);
    CHECK(bytes.size() == 36);
    decoder.append(bytes);
    packet = decoder.next();
    REQUIRE(packet);
    const auto decoded = decodeWorldSnapshot(*packet);
    CHECK(decoded.tick == snapshot.tick);
    CHECK(decoded.lastWalkSequence == snapshot.lastWalkSequence);
    CHECK(decoded.walkOutcome == snapshot.walkOutcome);
    CHECK(decoded.stepsTaken == snapshot.stepsTaken);
    CHECK(decoded.players == snapshot.players);

    SECTION("Invalid facing") {
        packet->payload.back() = 8;
        CHECK_THROWS(decodeWorldSnapshot(*packet));
    }
    SECTION("Invalid roster count") {
        packet->payload[12] = 3;
        CHECK_THROWS(decodeWorldSnapshot(*packet));
    }
    SECTION("Duplicate identity") {
        snapshot.players[1].playerId = snapshot.players[0].playerId;
        CHECK_THROWS(encode(snapshot));
    }
    SECTION("Invalid outcome") {
        packet->payload[8] = 255;
        CHECK_THROWS(decodeWorldSnapshot(*packet));
    }
}

TEST_CASE("Wide revision fields preserve byte order and reject truncation")
{
    constexpr std::uint64_t revision = 0xfedcba9876543210ULL;
    eld::binary::ByteWriter writer;
    writer.writeU64(revision);
    REQUIRE(writer.data() == std::vector<std::uint8_t>{
        0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10});

    eld::binary::ByteReader reader(writer.data());
    CHECK(reader.readU64() == revision);
    CHECK(reader.atEnd());

    eld::binary::ByteReader truncated(std::span(writer.data()).first(7));
    CHECK_THROWS(truncated.readU64());
    CHECK(truncated.position() == 0);
}
