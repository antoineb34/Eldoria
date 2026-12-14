#include "WalkPackets.h"

#include <stdexcept>

#include "Opcodes.h"
#include "PacketFraming.h"

namespace eld::protocol
{
    namespace
    {
        void validateStep(const WalkStep& step)
        {
            if (step.dx < -1 || step.dx > 1 || step.dy < -1 ||
                step.dy > 1 || (step.dx == 0 && step.dy == 0)) {
                throw std::runtime_error("WalkRequest contains an invalid step");
            }
        }
    }

    std::vector<std::uint8_t> encode(const WalkRequest& packet)
    {
        if (packet.sequence == 0 || packet.steps.empty() ||
            packet.steps.size() > MaxWalkSteps) {
            throw std::runtime_error("WalkRequest has an invalid sequence or step count");
        }

        eld::binary::ByteWriter writer;
        writer.writeU32(packet.sequence);
        writeTile(writer, packet.source);
        writer.writeU16(static_cast<std::uint16_t>(packet.steps.size()));
        for (const auto& step : packet.steps) {
            validateStep(step);
            writer.writeI8(step.dx);
            writer.writeI8(step.dy);
        }
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::Walk), writer.data());
    }

    WalkRequest decodeWalkRequest(const Packet& packet)
    {
        if (packet.opcode != static_cast<std::uint8_t>(ClientOpcode::Walk)) {
            throw std::runtime_error("Expected a WalkRequest packet");
        }
        if (packet.payload.size() < 11) {
            throw std::runtime_error("WalkRequest header is truncated");
        }

        eld::binary::ByteReader reader(packet.payload);
        WalkRequest result;
        result.sequence = reader.readU32();
        result.source = readTile(reader);
        const auto stepCount = reader.readU16();
        if (result.sequence == 0 || stepCount == 0 || stepCount > MaxWalkSteps ||
            reader.remaining() != static_cast<std::size_t>(stepCount) * 2) {
            throw std::runtime_error("WalkRequest has an invalid sequence or step count");
        }

        result.steps.reserve(stepCount);
        for (std::uint16_t index = 0; index < stepCount; ++index) {
            const WalkStep step{reader.readI8(), reader.readI8()};
            validateStep(step);
            result.steps.push_back(step);
        }
        return result;
    }
}
