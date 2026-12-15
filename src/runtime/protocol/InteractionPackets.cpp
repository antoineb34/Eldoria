#include "InteractionPackets.h"

#include <stdexcept>
#include <string>

#include "Opcodes.h"
#include "PacketFraming.h"

namespace eld::protocol
{
    namespace
    {
        using binary::ByteReader;
        using binary::ByteWriter;

        ByteReader readFixedPayload(const Packet& packet, auto opcode,
                                    std::size_t length, const char* name)
        {
            if (packet.opcode != static_cast<std::uint8_t>(opcode) ||
                packet.payload.size() != length) {
                throw std::runtime_error(std::string(name) + " has an invalid opcode or length");
            }
            return ByteReader(packet.payload);
        }

        void requireNonzero(std::uint32_t value, const char* field)
        {
            if (value == 0) {
                throw std::runtime_error(std::string(field) + " must be nonzero");
            }
        }

        void validateOutcome(std::uint32_t tick, std::uint32_t sequence, OutcomeCode outcome)
        {
            requireNonzero(tick, "Outcome tick");
            requireNonzero(sequence, "Outcome sequence");
            if (outcome > OutcomeCode::FireCapacity) {
                throw std::runtime_error("Unknown gameplay outcome");
            }
        }

        std::vector<std::uint8_t> encodeOutcome(
            ServerOpcode opcode, std::uint32_t tick, std::uint32_t sequence, OutcomeCode outcome)
        {
            validateOutcome(tick, sequence, outcome);
            ByteWriter writer;
            writer.writeU32(tick);
            writer.writeU32(sequence);
            writer.writeU8(static_cast<std::uint8_t>(outcome));
            return framePacket(static_cast<std::uint8_t>(opcode), writer.data());
        }
    }

    std::uint32_t commandSequence(const GameplayRequest& request)
    {
        return std::visit([](const auto& command) { return command.sequence; }, request);
    }

    void setCommandSequence(GameplayRequest& request, std::uint32_t sequence)
    {
        std::visit([sequence](auto& command) { command.sequence = sequence; }, request);
    }

    std::vector<std::uint8_t> encode(const ContentHello& packet)
    {
        requireNonzero(packet.compatibilityId, "ContentHello compatibility ID");
        ByteWriter writer;
        writer.writeU32(packet.compatibilityId);
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::ContentHello), writer.data());
    }

    ContentHello decodeContentHello(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ClientOpcode::ContentHello, 4, "ContentHello");
        const ContentHello result{reader.readU32()};
        requireNonzero(result.compatibilityId, "ContentHello compatibility ID");
        return result;
    }

    std::vector<std::uint8_t> encode(const ChopRequest& packet)
    {
        requireNonzero(packet.sequence, "ChopRequest sequence");
        requireNonzero(packet.target.id, "ChopRequest object ID");
        ByteWriter writer;
        writer.writeU32(packet.sequence);
        writer.writeU32(packet.target.id);
        writer.writeU64(packet.target.revision);
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::Chop), writer.data());
    }

    ChopRequest decodeChopRequest(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ClientOpcode::Chop, 16, "ChopRequest");
        const ChopRequest result{reader.readU32(), {reader.readU32(), reader.readU64()}};
        requireNonzero(result.sequence, "ChopRequest sequence");
        requireNonzero(result.target.id, "ChopRequest object ID");
        return result;
    }

    std::vector<std::uint8_t> encode(const TakeRequest& packet)
    {
        requireNonzero(packet.sequence, "TakeRequest sequence");
        requireNonzero(packet.groundItemId, "TakeRequest pile ID");
        ByteWriter writer;
        writer.writeU32(packet.sequence);
        writer.writeU32(packet.groundItemId);
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::Take), writer.data());
    }

    TakeRequest decodeTakeRequest(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ClientOpcode::Take, 8, "TakeRequest");
        const TakeRequest result{reader.readU32(), reader.readU32()};
        requireNonzero(result.sequence, "TakeRequest sequence");
        requireNonzero(result.groundItemId, "TakeRequest pile ID");
        return result;
    }

    std::vector<std::uint8_t> encode(const DropRequest& packet)
    {
        requireNonzero(packet.sequence, "DropRequest sequence");
        requireNonzero(packet.quantity, "DropRequest quantity");
        ByteWriter writer;
        writer.writeU32(packet.sequence);
        writer.writeU8(packet.slot);
        writer.writeU64(packet.inventoryRevision);
        writer.writeU32(packet.quantity);
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::Drop), writer.data());
    }

    DropRequest decodeDropRequest(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ClientOpcode::Drop, 17, "DropRequest");
        const DropRequest result{
            reader.readU32(), reader.readU8(), reader.readU64(), reader.readU32()};
        requireNonzero(result.sequence, "DropRequest sequence");
        requireNonzero(result.quantity, "DropRequest quantity");
        return result;
    }

    std::vector<std::uint8_t> encode(const CancelActionRequest& packet)
    {
        requireNonzero(packet.sequence, "CancelActionRequest sequence");
        requireNonzero(packet.actionSequence, "CancelActionRequest action sequence");
        ByteWriter writer;
        writer.writeU32(packet.sequence);
        writer.writeU32(packet.actionSequence);
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::CancelAction), writer.data());
    }

    CancelActionRequest decodeCancelActionRequest(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ClientOpcode::CancelAction, 8, "CancelActionRequest");
        const CancelActionRequest result{reader.readU32(), reader.readU32()};
        requireNonzero(result.sequence, "CancelActionRequest sequence");
        requireNonzero(result.actionSequence, "CancelActionRequest action sequence");
        return result;
    }

    std::vector<std::uint8_t> encode(const EquipRequest& packet)
    {
        requireNonzero(packet.sequence, "EquipRequest sequence");
        ByteWriter writer;
        writer.writeU32(packet.sequence);
        writer.writeU8(packet.inventorySlot);
        writer.writeU64(packet.inventoryRevision);
        writer.writeU64(packet.equipmentRevision);
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::Equip), writer.data());
    }

    EquipRequest decodeEquipRequest(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ClientOpcode::Equip, 21, "EquipRequest");
        const EquipRequest result{reader.readU32(), reader.readU8(), reader.readU64(), reader.readU64()};
        requireNonzero(result.sequence, "EquipRequest sequence");
        return result;
    }

    std::vector<std::uint8_t> encode(const UnequipRequest& packet)
    {
        requireNonzero(packet.sequence, "UnequipRequest sequence");
        ByteWriter writer;
        writer.writeU32(packet.sequence);
        writer.writeU8(static_cast<std::uint8_t>(packet.slot));
        writer.writeU64(packet.inventoryRevision);
        writer.writeU64(packet.equipmentRevision);
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::Unequip), writer.data());
    }

    UnequipRequest decodeUnequipRequest(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ClientOpcode::Unequip, 21, "UnequipRequest");
        const UnequipRequest result{reader.readU32(), static_cast<EquipmentSlot>(reader.readU8()),
            reader.readU64(), reader.readU64()};
        requireNonzero(result.sequence, "UnequipRequest sequence");
        return result;
    }

    std::vector<std::uint8_t> encode(const AttackNpcRequest& packet)
    {
        requireNonzero(packet.sequence, "AttackNpcRequest sequence");
        requireNonzero(packet.target.id, "AttackNpcRequest NPC ID");
        requireNonzero(packet.target.generation, "AttackNpcRequest NPC generation");
        ByteWriter writer;
        writer.writeU32(packet.sequence);
        writer.writeU32(packet.target.id);
        writer.writeU32(packet.target.generation);
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::AttackNpc), writer.data());
    }

    AttackNpcRequest decodeAttackNpcRequest(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ClientOpcode::AttackNpc, 12, "AttackNpcRequest");
        const AttackNpcRequest result{reader.readU32(), {reader.readU32(), reader.readU32()}};
        requireNonzero(result.sequence, "AttackNpcRequest sequence");
        requireNonzero(result.target.id, "AttackNpcRequest NPC ID");
        requireNonzero(result.target.generation, "AttackNpcRequest NPC generation");
        return result;
    }

    std::vector<std::uint8_t> encode(const MineRequest& packet)
    {
        requireNonzero(packet.sequence, "MineRequest sequence");
        requireNonzero(packet.target.id, "MineRequest object ID");
        ByteWriter writer;
        writer.writeU32(packet.sequence);
        writer.writeU32(packet.target.id);
        writer.writeU64(packet.target.revision);
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::Mine), writer.data());
    }

    static MineRequest decodeMineRequest(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ClientOpcode::Mine, 16, "MineRequest");
        const MineRequest result{reader.readU32(), {reader.readU32(), reader.readU64()}};
        requireNonzero(result.sequence, "MineRequest sequence");
        requireNonzero(result.target.id, "MineRequest object ID");
        return result;
    }

    std::vector<std::uint8_t> encode(const LightLogRequest& packet)
    {
        requireNonzero(packet.sequence, "LightLogRequest sequence");
        ByteWriter writer;
        writer.writeU32(packet.sequence);
        writer.writeU8(packet.tinderboxSlot);
        writer.writeU8(packet.logSlot);
        writer.writeU64(packet.inventoryRevision);
        return framePacket(static_cast<std::uint8_t>(ClientOpcode::LightLog), writer.data());
    }

    static LightLogRequest decodeLightLogRequest(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ClientOpcode::LightLog, 14, "LightLogRequest");
        const LightLogRequest result{reader.readU32(), reader.readU8(), reader.readU8(), reader.readU64()};
        requireNonzero(result.sequence, "LightLogRequest sequence");
        return result;
    }

    std::vector<std::uint8_t> encode(const CommandReceipt& packet)
    {
        validateOutcome(packet.tick, packet.sequence, packet.outcome);
        if (packet.actionSequence > packet.sequence) {
            throw std::runtime_error("CommandReceipt references a future action");
        }
        ByteWriter writer;
        writer.writeU32(packet.tick);
        writer.writeU32(packet.sequence);
        writer.writeU8(static_cast<std::uint8_t>(packet.outcome));
        writer.writeU32(packet.actionSequence);
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::CommandReceipt), writer.data());
    }

    CommandReceipt decodeCommandReceipt(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ServerOpcode::CommandReceipt, 13, "CommandReceipt");
        const CommandReceipt result{reader.readU32(), reader.readU32(),
            static_cast<OutcomeCode>(reader.readU8()), reader.readU32()};
        validateOutcome(result.tick, result.sequence, result.outcome);
        if (result.actionSequence > result.sequence) {
            throw std::runtime_error("CommandReceipt references a future action");
        }
        return result;
    }

    std::vector<std::uint8_t> encode(const ActionOutcome& packet)
    {
        return encodeOutcome(
            ServerOpcode::ActionOutcome, packet.tick, packet.actionSequence, packet.outcome);
    }

    ActionOutcome decodeActionOutcome(const Packet& packet)
    {
        auto reader = readFixedPayload(packet, ServerOpcode::ActionOutcome, 9, "ActionOutcome");
        const ActionOutcome result{
            reader.readU32(), reader.readU32(), static_cast<OutcomeCode>(reader.readU8())};
        validateOutcome(result.tick, result.actionSequence, result.outcome);
        return result;
    }

    std::vector<std::uint8_t> encode(const GameplayRequest& request)
    {
        return std::visit([](const auto& command) { return encode(command); }, request);
    }

    GameplayRequest decodeGameplayRequest(const Packet& packet)
    {
        switch (static_cast<ClientOpcode>(packet.opcode)) {
            case ClientOpcode::Walk: return decodeWalkRequest(packet);
            case ClientOpcode::Chop: return decodeChopRequest(packet);
            case ClientOpcode::Take: return decodeTakeRequest(packet);
            case ClientOpcode::Drop: return decodeDropRequest(packet);
            case ClientOpcode::CancelAction: return decodeCancelActionRequest(packet);
            case ClientOpcode::Equip: return decodeEquipRequest(packet);
            case ClientOpcode::Unequip: return decodeUnequipRequest(packet);
            case ClientOpcode::AttackNpc: return decodeAttackNpcRequest(packet);
            case ClientOpcode::Mine: return decodeMineRequest(packet);
            case ClientOpcode::LightLog: return decodeLightLogRequest(packet);
            default: throw std::runtime_error("Expected a gameplay request");
        }
    }
}
