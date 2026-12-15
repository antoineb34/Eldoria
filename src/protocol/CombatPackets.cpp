#include "CombatPackets.h"

#include <stdexcept>

#include "Opcodes.h"
#include "PacketFraming.h"

namespace eld::protocol
{
    namespace
    {
        using binary::ByteReader;
        using binary::ByteWriter;

        enum class CombatEventKind : std::uint8_t { Swing, Life };
        constexpr std::size_t SwingEventBytes = 36;
        constexpr std::size_t LifeEventBytes = 16;

        ByteReader readPayload(const Packet& packet, ServerOpcode expected)
        {
            if (packet.opcode != static_cast<std::uint8_t>(expected) ||
                packet.payload.size() > MaxPacketPayload) {
                throw std::runtime_error("Combat packet has an invalid opcode or payload size");
            }
            return ByteReader(packet.payload);
        }

        void requireEnd(const ByteReader& reader)
        {
            if (!reader.atEnd()) {
                throw std::runtime_error("Combat packet has trailing bytes");
            }
        }

        bool readFlag(ByteReader& reader)
        {
            const auto flag = reader.readU8();
            if (flag > 1) {
                throw std::runtime_error("Combat packet has an invalid flag");
            }
            return flag != 0;
        }

        void validateHealth(HealthState health)
        {
            if (health.maximum == 0 || health.current > health.maximum) {
                throw std::runtime_error("Combat health is out of range");
            }
        }

        void writeHealth(ByteWriter& writer, HealthState health)
        {
            validateHealth(health);
            writer.writeU16(health.current);
            writer.writeU16(health.maximum);
        }

        HealthState readHealth(ByteReader& reader)
        {
            const HealthState health{reader.readU16(), reader.readU16()};
            validateHealth(health);
            return health;
        }

        void validateIdentity(std::uint32_t id, std::uint32_t generation)
        {
            if (id == 0 || generation == 0) {
                throw std::runtime_error("Combat actor must have an ID and life generation");
            }
        }

        void validateLife(LifePhase phase, HealthState health)
        {
            if (phase > LifePhase::WaitingRespawn ||
                (phase == LifePhase::Alive) != (health.current > 0)) {
                throw std::runtime_error("Combat life phase is inconsistent with health");
            }
        }

        void validateNpc(const NpcState& npc)
        {
            validateIdentity(npc.ref.id, npc.ref.generation);
            validateLife(npc.phase, npc.health);
            if (npc.definitionId == 0 || npc.facing > Facing::NorthWest || npc.size == 0) {
                throw std::runtime_error("NPC has an invalid archetype, facing or size");
            }
        }

        void validateSkill(CombatSkillState skill)
        {
            if (skill.level == 0 || skill.level > 99) {
                throw std::runtime_error("Combat skill level is out of range");
            }
        }

        void writeSkill(ByteWriter& writer, CombatSkillState skill)
        {
            validateSkill(skill);
            writer.writeU32(skill.experience);
            writer.writeU8(skill.level);
        }

        CombatSkillState readSkill(ByteReader& reader)
        {
            const CombatSkillState skill{reader.readU32(), reader.readU8()};
            validateSkill(skill);
            return skill;
        }

        void writeActor(ByteWriter& writer, CombatActorRef actor)
        {
            validateIdentity(actor.id, actor.generation);
            if (actor.kind > CombatActorKind::Npc) {
                throw std::runtime_error("Unknown combat actor kind");
            }
            writer.writeU8(static_cast<std::uint8_t>(actor.kind));
            writer.writeU32(actor.id);
            writer.writeU32(actor.generation);
        }

        CombatActorRef readActor(ByteReader& reader)
        {
            const CombatActorRef actor{static_cast<CombatActorKind>(reader.readU8()),
                reader.readU32(), reader.readU32()};
            validateIdentity(actor.id, actor.generation);
            if (actor.kind > CombatActorKind::Npc) {
                throw std::runtime_error("Unknown combat actor kind");
            }
            return actor;
        }

        void validateSwing(const MeleeSwing& swing)
        {
            if (swing.serial == 0 || swing.attacker == swing.target ||
                (!swing.accurate && swing.appliedDamage != 0)) {
                throw std::runtime_error("Combat event has an invalid melee swing");
            }
        }

        void writeEvent(ByteWriter& writer, const MeleeSwing& swing)
        {
            validateSwing(swing);
            writer.writeU8(static_cast<std::uint8_t>(CombatEventKind::Swing));
            writer.writeU64(swing.serial);
            writeActor(writer, swing.attacker);
            writeActor(writer, swing.target);
            writer.writeU32(swing.weaponItemId);
            writer.writeU8(swing.accurate ? 1 : 0);
            writer.writeU16(swing.appliedDamage);
            writer.writeU16(swing.targetHealthAfter);
        }

        void writeEvent(ByteWriter& writer, const LifeChanged& life)
        {
            if (life.phase > LifePhase::WaitingRespawn) {
                throw std::runtime_error("Unknown combat life phase");
            }
            writer.writeU8(static_cast<std::uint8_t>(CombatEventKind::Life));
            writeActor(writer, life.actor);
            writer.writeU8(static_cast<std::uint8_t>(life.phase));
            writeTile(writer, life.tile);
        }

        CombatEvent readEvent(ByteReader& reader, std::uint32_t tick)
        {
            switch (static_cast<CombatEventKind>(reader.readU8())) {
                case CombatEventKind::Swing: {
                    const MeleeSwing swing{tick, reader.readU64(), readActor(reader), readActor(reader),
                        reader.readU32(), readFlag(reader), reader.readU16(), reader.readU16()};
                    validateSwing(swing);
                    return swing;
                }
                case CombatEventKind::Life: {
                    const LifeChanged life{tick, readActor(reader),
                        static_cast<LifePhase>(reader.readU8()), readTile(reader)};
                    if (life.phase > LifePhase::WaitingRespawn) {
                        throw std::runtime_error("Unknown combat life phase");
                    }
                    return life;
                }
                default:
                    throw std::runtime_error("Unknown combat event kind");
            }
        }

        void validatePage(const auto& page, std::size_t count)
        {
            if (page.tick == 0 || page.pageCount == 0 || page.pageCount > MaxGameplayPages ||
                page.pageIndex >= page.pageCount || (count == 0 && page.pageCount != 1)) {
                throw std::runtime_error("Combat page has invalid metadata");
            }
        }

        void writePageHeader(ByteWriter& writer, const auto& page, std::size_t minEntryBytes)
        {
            constexpr std::size_t HeaderBytes = 10;
            validatePage(page, page.entries.size());
            if (page.entries.size() > (MaxPacketPayload - HeaderBytes) / minEntryBytes) {
                throw std::length_error("Combat page contains too many entries");
            }
            writer.writeU32(page.tick);
            writer.writeU16(page.pageIndex);
            writer.writeU16(page.pageCount);
            writer.writeU16(static_cast<std::uint16_t>(page.entries.size()));
        }

        std::uint16_t readPageHeader(ByteReader& reader, auto& page, std::size_t minEntryBytes)
        {
            page.tick = reader.readU32();
            page.pageIndex = reader.readU16();
            page.pageCount = reader.readU16();
            const auto count = reader.readU16();
            validatePage(page, count);
            if (count > reader.remaining() / minEntryBytes) {
                throw std::runtime_error("Combat page entry count exceeds its payload");
            }
            page.entries.reserve(count);
            return count;
        }
    }

    std::size_t encodedSize(const CombatEvent& event) noexcept
    {
        return std::holds_alternative<MeleeSwing>(event) ? SwingEventBytes : LifeEventBytes;
    }

    std::vector<std::uint8_t> encode(const CombatOwnerState& state)
    {
        if (state.tick == 0 || (state.owner && state.owner->playerId == 0)) {
            throw std::runtime_error("Combat owner state has an invalid tick or player ID");
        }
        ByteWriter writer;
        writer.writeU32(state.tick);
        writer.writeU8(state.owner.has_value() ? 1 : 0);
        if (const auto& owner = state.owner) {
            writer.writeU32(owner->playerId);
            writer.writeU64(owner->equipmentRevision);
            for (const auto& slot : owner->equipment) {
                if (slot && (slot->itemId == 0 || slot->quantity == 0)) {
                    throw std::runtime_error("Combat equipment slot has an invalid item");
                }
                writer.writeU32(slot ? slot->itemId : 0);
                writer.writeU32(slot ? slot->quantity : 0);
            }
            writeHealth(writer, owner->health);
            writeSkill(writer, owner->attack);
            writeSkill(writer, owner->strength);
            writeSkill(writer, owner->defence);
            writeSkill(writer, owner->hitpoints);
        }
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::CombatOwnerState), writer.data());
    }

    CombatOwnerState decodeCombatOwnerState(const Packet& packet)
    {
        auto reader = readPayload(packet, ServerOpcode::CombatOwnerState);
        CombatOwnerState result{reader.readU32(), std::nullopt};
        if (result.tick == 0) {
            throw std::runtime_error("Combat owner state has no tick");
        }
        if (readFlag(reader)) {
            auto& owner = result.owner.emplace();
            owner.playerId = reader.readU32();
            owner.equipmentRevision = reader.readU64();
            if (owner.playerId == 0) {
                throw std::runtime_error("Combat owner state has no player ID");
            }
            for (auto& slot : owner.equipment) {
                const ItemStackState stack{reader.readU32(), reader.readU32()};
                if ((stack.itemId == 0) != (stack.quantity == 0)) {
                    throw std::runtime_error("Combat equipment slot has an invalid item");
                }
                if (stack.itemId != 0) {
                    slot = stack;
                }
            }
            owner.health = readHealth(reader);
            owner.attack = readSkill(reader);
            owner.strength = readSkill(reader);
            owner.defence = readSkill(reader);
            owner.hitpoints = readSkill(reader);
        }
        requireEnd(reader);
        return result;
    }

    std::vector<std::uint8_t> encode(const VisibleCombatPlayers& state)
    {
        ByteWriter writer;
        writePageHeader(writer, state, encodedSize(CombatPlayerState{}));
        for (const auto& player : state.entries) {
            validateIdentity(player.playerId, player.generation);
            validateLife(player.phase, player.health);
            writer.writeU32(player.playerId);
            writer.writeU32(player.generation);
            writer.writeU32(player.weaponItemId);
            writeHealth(writer, player.health);
            writer.writeU8(static_cast<std::uint8_t>(player.phase));
        }
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::VisibleCombatPlayers), writer.data());
    }

    VisibleCombatPlayers decodeVisibleCombatPlayers(const Packet& packet)
    {
        auto reader = readPayload(packet, ServerOpcode::VisibleCombatPlayers);
        VisibleCombatPlayers result;
        const auto count = readPageHeader(reader, result, encodedSize(CombatPlayerState{}));
        for (std::uint16_t index = 0; index < count; ++index) {
            const CombatPlayerState player{reader.readU32(), reader.readU32(), reader.readU32(),
                readHealth(reader), static_cast<LifePhase>(reader.readU8())};
            validateIdentity(player.playerId, player.generation);
            validateLife(player.phase, player.health);
            result.entries.push_back(player);
        }
        requireEnd(reader);
        return result;
    }

    std::vector<std::uint8_t> encode(const VisibleNpcs& state)
    {
        ByteWriter writer;
        writePageHeader(writer, state, encodedSize(NpcState{}));
        for (const auto& npc : state.entries) {
            validateNpc(npc);
            writer.writeU32(npc.ref.id);
            writer.writeU32(npc.ref.generation);
            writer.writeU32(npc.definitionId);
            writeTile(writer, npc.tile);
            writer.writeU8(static_cast<std::uint8_t>(npc.facing));
            writer.writeU8(npc.size);
            writeHealth(writer, npc.health);
            writer.writeU8(static_cast<std::uint8_t>(npc.phase));
        }
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::VisibleNpcs), writer.data());
    }

    VisibleNpcs decodeVisibleNpcs(const Packet& packet)
    {
        auto reader = readPayload(packet, ServerOpcode::VisibleNpcs);
        VisibleNpcs result;
        const auto count = readPageHeader(reader, result, encodedSize(NpcState{}));
        for (std::uint16_t index = 0; index < count; ++index) {
            const NpcState npc{{reader.readU32(), reader.readU32()}, reader.readU32(), readTile(reader),
                static_cast<Facing>(reader.readU8()), reader.readU8(), readHealth(reader),
                static_cast<LifePhase>(reader.readU8())};
            validateNpc(npc);
            result.entries.push_back(npc);
        }
        requireEnd(reader);
        return result;
    }

    std::vector<std::uint8_t> encode(const CombatEvents& page)
    {
        ByteWriter writer;
        writePageHeader(writer, page, LifeEventBytes);
        for (const auto& event : page.entries) {
            std::visit([&](const auto& entry) {
                if (entry.tick != page.tick) {
                    throw std::runtime_error("Combat event belongs to a different tick");
                }
                writeEvent(writer, entry);
            }, event);
        }
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::CombatEvents), writer.data());
    }

    CombatEvents decodeCombatEvents(const Packet& packet)
    {
        auto reader = readPayload(packet, ServerOpcode::CombatEvents);
        CombatEvents result;
        const auto count = readPageHeader(reader, result, LifeEventBytes);
        for (std::uint16_t index = 0; index < count; ++index) {
            result.entries.push_back(readEvent(reader, result.tick));
        }
        requireEnd(reader);
        return result;
    }
}
