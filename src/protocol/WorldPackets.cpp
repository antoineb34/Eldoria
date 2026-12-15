#include "WorldPackets.h"

#include <stdexcept>

#include "Opcodes.h"
#include "PacketFraming.h"
#include "WalkPackets.h"

namespace eld::protocol
{
    namespace
    {
        constexpr std::size_t SnapshotHeaderSize = 13;
        constexpr std::size_t PlayerRecordSize = 10;
        constexpr std::size_t MaxPlayerRecords =
            (MaxPacketPayload - SnapshotHeaderSize) / PlayerRecordSize;

        void validateJoin(const WorldJoined& packet)
        {
            if (packet.selfId == 0 || packet.tickMilliseconds == 0) {
                throw std::runtime_error("WorldJoined contains an invalid identity or tick interval");
            }
        }

        void validateSnapshotHeader(const WorldSnapshot& packet)
        {
            using enum WalkOutcome;
            if (packet.tick == 0 || packet.walkOutcome > Interrupted ||
                (packet.lastWalkSequence == 0) != (packet.walkOutcome == None) ||
                packet.stepsTaken > MaxWalkSteps ||
                ((packet.walkOutcome == None || packet.walkOutcome == Rejected) &&
                 packet.stepsTaken != 0)) {
                throw std::runtime_error("WorldSnapshot contains invalid tick or movement progress");
            }
        }

        void validatePlayer(const PlayerState& player, std::uint32_t previousId)
        {
            if (player.playerId <= previousId || player.facing > Facing::NorthWest) {
                throw std::runtime_error("WorldSnapshot contains an invalid player ID or facing");
            }
        }
    }

    std::vector<std::uint8_t> encode(const WorldJoined& packet)
    {
        validateJoin(packet);
        eld::binary::ByteWriter writer;
        writer.writeU32(packet.selfId);
        writer.writeU16(packet.tickMilliseconds);
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::WorldJoined), writer.data());
    }

    WorldJoined decodeWorldJoined(const Packet& packet)
    {
        if (packet.opcode != static_cast<std::uint8_t>(ServerOpcode::WorldJoined) ||
            packet.payload.size() != 6) {
            throw std::runtime_error("Expected a six-byte WorldJoined payload");
        }

        eld::binary::ByteReader reader(packet.payload);
        const WorldJoined result{reader.readU32(), reader.readU16()};
        validateJoin(result);
        return result;
    }

    std::vector<std::uint8_t> encode(const WorldSnapshot& packet)
    {
        validateSnapshotHeader(packet);
        if (packet.players.empty() || packet.players.size() > MaxPlayerRecords) {
            throw std::runtime_error("WorldSnapshot contains an invalid player count");
        }

        eld::binary::ByteWriter writer;
        writer.writeU32(packet.tick);
        writer.writeU32(packet.lastWalkSequence);
        writer.writeU8(static_cast<std::uint8_t>(packet.walkOutcome));
        writer.writeU16(packet.stepsTaken);
        writer.writeU16(static_cast<std::uint16_t>(packet.players.size()));

        std::uint32_t previousId = 0;
        for (const auto& player : packet.players) {
            validatePlayer(player, previousId);
            writer.writeU32(player.playerId);
            writeTile(writer, player.tile);
            writer.writeU8(static_cast<std::uint8_t>(player.facing));
            previousId = player.playerId;
        }

        return framePacket(static_cast<std::uint8_t>(ServerOpcode::WorldSnapshot), writer.data());
    }

    WorldSnapshot decodeWorldSnapshot(const Packet& packet)
    {
        if (packet.opcode != static_cast<std::uint8_t>(ServerOpcode::WorldSnapshot) ||
            packet.payload.size() < SnapshotHeaderSize) {
            throw std::runtime_error("Expected a complete WorldSnapshot header");
        }

        eld::binary::ByteReader reader(packet.payload);
        WorldSnapshot result;
        result.tick = reader.readU32();
        result.lastWalkSequence = reader.readU32();
        result.walkOutcome = static_cast<WalkOutcome>(reader.readU8());
        result.stepsTaken = reader.readU16();
        validateSnapshotHeader(result);

        const auto count = reader.readU16();
        if (count == 0 || count > MaxPlayerRecords ||
            reader.remaining() != count * PlayerRecordSize) {
            throw std::runtime_error("WorldSnapshot player count does not match payload");
        }

        result.players.reserve(count);
        std::uint32_t previousId = 0;
        for (std::uint16_t index = 0; index < count; ++index) {
            const PlayerState player{
                reader.readU32(), readTile(reader), static_cast<Facing>(reader.readU8())};
            validatePlayer(player, previousId);
            result.players.push_back(player);
            previousId = player.playerId;
        }
        return result;
    }
}
