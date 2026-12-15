#include "GameplayStatePackets.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

#include "Opcodes.h"
#include "PacketFraming.h"

namespace eld::protocol
{
    namespace
    {
        using binary::ByteReader;
        using binary::ByteWriter;

        constexpr std::size_t OwnerStateBytes = 4 + 4 + 8 + InventorySlots * 8 + 4 + 1 + 1 + 1 + 4;
        constexpr std::size_t PageHeaderBytes = 10;

        ByteReader stateReader(const Packet& packet, ServerOpcode opcode, std::size_t minimum)
        {
            if (packet.opcode != static_cast<std::uint8_t>(opcode) ||
                packet.payload.size() < minimum || packet.payload.size() > MaxPacketPayload) {
                throw std::runtime_error("Gameplay state has invalid opcode or length");
            }
            return ByteReader(packet.payload);
        }

        void requireEnd(const ByteReader& reader)
        {
            if (!reader.atEnd()) {
                throw std::runtime_error("Gameplay state has trailing bytes");
            }
        }

        void validateTick(std::uint32_t tick)
        {
            if (tick == 0) {
                throw std::runtime_error("Gameplay state tick must be nonzero");
            }
        }

        void validateStack(const ItemStackState& stack)
        {
            if (stack.itemId == 0 || stack.quantity == 0) {
                throw std::runtime_error("Item stack has no item or quantity");
            }
        }

        void writeStack(ByteWriter& writer, const ItemStackState& stack)
        {
            writer.writeU32(stack.itemId);
            writer.writeU32(stack.quantity);
        }

        ItemStackState readStack(ByteReader& reader)
        {
            return {reader.readU32(), reader.readU32()};
        }

        void validateAction(const ActionStatus& action)
        {
            const bool idle = action.phase == ActionPhase::Idle;
            if (action.phase > ActionPhase::Working || action.kind > ActionKind::Attack ||
                idle != (action.kind == ActionKind::None) || idle != (action.sequence == 0)) {
                throw std::runtime_error("OwnerState has invalid action status");
            }
        }

        void validateOwner(const OwnerState& state)
        {
            validateTick(state.tick);
            validateAction(state.action);
            if (state.playerId == 0 || state.woodcuttingLevel == 0 || state.woodcuttingLevel > 99) {
                throw std::runtime_error("OwnerState has invalid player identity or Woodcutting level");
            }
        }

        void validatePose(const ActorPose& pose, const ActorPoses& packet, std::uint32_t previousId)
        {
            if (pose.playerId <= previousId || pose.kind > ActorPoseKind::Chop ||
                (pose.kind == ActorPoseKind::Chop) != pose.chop.has_value()) {
                throw std::runtime_error("ActorPoses has invalid identity or kind");
            }
            if (pose.chop &&
                (pose.chop->axeItemId == 0 || pose.chop->actionSequence == 0 ||
                 pose.chop->startTick == 0 || pose.chop->startTick > packet.tick)) {
                throw std::runtime_error("ActorPoses has invalid chop pose");
            }
        }

        void validatePage(const auto& page, std::size_t count)
        {
            validateTick(page.tick);
            if (page.pageCount == 0 || page.pageCount > MaxGameplayPages ||
                page.pageIndex >= page.pageCount || (count == 0 && page.pageCount != 1) ||
                count > std::numeric_limits<std::uint16_t>::max()) {
                throw std::runtime_error("Gameplay visibility has invalid page metadata");
            }
        }

        void writePageHeader(ByteWriter& writer, const auto& page)
        {
            validatePage(page, page.entries.size());
            writer.writeU32(page.tick);
            writer.writeU16(page.pageIndex);
            writer.writeU16(page.pageCount);
            writer.writeU16(static_cast<std::uint16_t>(page.entries.size()));
        }

        std::uint16_t readPageHeader(ByteReader& reader, auto& page, std::size_t minimumEntryBytes)
        {
            page.tick = reader.readU32();
            page.pageIndex = reader.readU16();
            page.pageCount = reader.readU16();
            const auto count = reader.readU16();
            validatePage(page, count);
            if (count > reader.remaining() / minimumEntryBytes) {
                throw std::runtime_error("Gameplay visibility count does not fit payload");
            }
            page.entries.reserve(count);
            return count;
        }

        void validateObject(const WorldObjectState& object, std::uint32_t previousId)
        {
            if (object.ref.id <= previousId || object.treeId == 0 ||
                object.placementKey.empty() || object.placementKey.size() > MaxPlacementKeyBytes ||
                object.placementKey.find('\0') != std::string::npos ||
                object.width == 0 || object.length == 0 || object.stage > ObjectStage::Depleted) {
                throw std::runtime_error("VisibleObjects contains an invalid object");
            }
        }

        constexpr std::size_t SkillingHeaderBytes = 24;
        constexpr std::size_t RockHeaderBytes = 25;
        constexpr std::size_t WorkPoseBytes = 17;
        constexpr std::size_t FireStateBytes = 21;

        void validateSkillingView(std::uint32_t tick, const SkillingView& view)
        {
            validateTick(tick);
            if (view.ownerId == 0 || view.miningLevel == 0 || view.miningLevel > 99 ||
                view.firemakingLevel == 0 || view.firemakingLevel > 99) {
                throw std::runtime_error("SkillingState has invalid owner state");
            }
            std::size_t bytes = SkillingHeaderBytes;
            const auto addBytes = [&bytes](std::size_t size) {
                if (size > MaxPacketPayload - bytes) {
                    throw std::length_error("SkillingState exceeds its frame budget");
                }
                bytes += size;
            };
            std::uint32_t previous = 0;
            for (const auto& rock : view.rocks) {
                if (rock.ref.id <= previous || rock.definitionId == 0 ||
                    rock.width == 0 || rock.length == 0 || rock.stage > ObjectStage::Depleted ||
                    rock.anchor.plane > 3 || rock.placementKey.empty() ||
                    rock.placementKey.size() > MaxPlacementKeyBytes ||
                    rock.placementKey.find('\0') != std::string::npos) {
                    throw std::runtime_error("SkillingState contains an invalid rock");
                }
                addBytes(RockHeaderBytes + rock.placementKey.size());
                previous = rock.ref.id;
            }
            previous = 0;
            for (const auto& pose : view.poses) {
                if (pose.playerId <= previous || pose.kind > WorkKind::LightLog ||
                    pose.actionSequence == 0 || pose.toolItemId == 0 ||
                    pose.poseStartTick == 0 || pose.poseStartTick > tick) {
                    throw std::runtime_error("SkillingState contains an invalid work pose");
                }
                addBytes(WorkPoseBytes);
                previous = pose.playerId;
            }
            previous = 0;
            for (const auto& fire : view.fires) {
                if (fire.id <= previous || fire.tile.plane > 3 ||
                    fire.startTick == 0 || fire.startTick > tick || fire.expiryTick <= tick) {
                    throw std::runtime_error("SkillingState contains an invalid fire");
                }
                addBytes(FireStateBytes);
                previous = fire.id;
            }
        }

        std::uint16_t readSkillingCount(ByteReader& reader, std::size_t minimumEntryBytes)
        {
            const auto count = reader.readU16();
            if (count > reader.remaining() / minimumEntryBytes) {
                throw std::runtime_error("SkillingState count does not fit payload");
            }
            return count;
        }

        void validatePile(const GroundItemState& pile, std::uint32_t previousId)
        {
            if (pile.groundItemId <= previousId) {
                throw std::runtime_error("VisibleGroundItems contains an invalid pile ID");
            }
            validateStack(pile.stack);
        }
    }

    std::vector<std::uint8_t> encode(const OwnerState& state)
    {
        validateOwner(state);
        ByteWriter writer(OwnerStateBytes);
        writer.writeU32(state.tick);
        writer.writeU32(state.playerId);
        writer.writeU64(state.inventoryRevision);
        for (const auto& slot : state.inventory) {
            if (slot) {
                validateStack(*slot);
            }
            writeStack(writer, slot.value_or(ItemStackState{}));
        }
        writer.writeU32(state.woodcuttingExperience);
        writer.writeU8(state.woodcuttingLevel);
        writer.writeU8(static_cast<std::uint8_t>(state.action.kind));
        writer.writeU8(static_cast<std::uint8_t>(state.action.phase));
        writer.writeU32(state.action.sequence);
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::OwnerState), writer.data());
    }

    OwnerState decodeOwnerState(const Packet& packet)
    {
        auto reader = stateReader(packet, ServerOpcode::OwnerState, OwnerStateBytes);
        OwnerState result;
        result.tick = reader.readU32();
        result.playerId = reader.readU32();
        result.inventoryRevision = reader.readU64();
        for (auto& slot : result.inventory) {
            const auto stack = readStack(reader);
            if (stack.itemId != 0 || stack.quantity != 0) {
                validateStack(stack);
                slot = stack;
            }
        }
        result.woodcuttingExperience = reader.readU32();
        result.woodcuttingLevel = reader.readU8();
        result.action.kind = static_cast<ActionKind>(reader.readU8());
        result.action.phase = static_cast<ActionPhase>(reader.readU8());
        result.action.sequence = reader.readU32();
        validateOwner(result);
        requireEnd(reader);
        return result;
    }

    std::vector<std::uint8_t> encode(const ActorPoses& state)
    {
        validateTick(state.tick);
        if (state.entries.size() > (MaxPacketPayload - 6) / 5) {
            throw std::runtime_error("ActorPoses count does not fit payload");
        }
        ByteWriter writer;
        writer.writeU32(state.tick);
        writer.writeU16(static_cast<std::uint16_t>(state.entries.size()));
        std::uint32_t previousId = 0;
        for (const auto& pose : state.entries) {
            validatePose(pose, state, previousId);
            writer.writeU32(pose.playerId);
            writer.writeU8(static_cast<std::uint8_t>(pose.kind));
            if (pose.chop) {
                writer.writeU32(pose.chop->actionSequence);
                writer.writeU32(pose.chop->axeItemId);
                writer.writeU32(pose.chop->startTick);
            }
            previousId = pose.playerId;
        }
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::ActorPoses), writer.data());
    }

    ActorPoses decodeActorPoses(const Packet& packet)
    {
        auto reader = stateReader(packet, ServerOpcode::ActorPoses, 6);
        ActorPoses result;
        result.tick = reader.readU32();
        validateTick(result.tick);
        const auto count = reader.readU16();
        if (count > reader.remaining() / 5) {
            throw std::runtime_error("ActorPoses count does not fit payload");
        }
        result.entries.reserve(count);
        std::uint32_t previousId = 0;
        for (std::uint16_t index = 0; index < count; ++index) {
            ActorPose pose{reader.readU32(), static_cast<ActorPoseKind>(reader.readU8()), {}};
            if (pose.kind == ActorPoseKind::Chop) {
                if (!reader.canRead(12)) {
                    throw std::runtime_error("ActorPoses chop pose is truncated");
                }
                pose.chop = ChopPose{reader.readU32(), reader.readU32(), reader.readU32()};
            }
            validatePose(pose, result, previousId);
            previousId = pose.playerId;
            result.entries.push_back(pose);
        }
        requireEnd(reader);
        return result;
    }

    std::vector<std::uint8_t> encode(const VisibleObjects& state)
    {
        ByteWriter writer;
        writePageHeader(writer, state);
        std::uint32_t previousId = 0;
        for (const auto& object : state.entries) {
            validateObject(object, previousId);
            writer.writeU32(object.ref.id);
            writer.writeU64(object.ref.revision);
            writer.writeU32(object.treeId);
            writeTile(writer, object.anchor);
            writer.writeU8(object.width);
            writer.writeU8(object.length);
            writer.writeU8(static_cast<std::uint8_t>(object.stage));
            writer.writeU8(static_cast<std::uint8_t>(object.placementKey.size()));
            writer.writeBytes(std::span(
                reinterpret_cast<const std::uint8_t*>(object.placementKey.data()),
                object.placementKey.size()));
            previousId = object.ref.id;
        }
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::VisibleObjects), writer.data());
    }

    VisibleObjects decodeVisibleObjects(const Packet& packet)
    {
        auto reader = stateReader(packet, ServerOpcode::VisibleObjects, PageHeaderBytes);
        VisibleObjects result;
        const auto count = readPageHeader(reader, result, 26);
        std::uint32_t previousId = 0;
        for (std::uint16_t index = 0; index < count; ++index) {
            if (!reader.canRead(25)) {
                throw std::runtime_error("VisibleObjects record is truncated");
            }
            WorldObjectState object;
            object.ref = {reader.readU32(), reader.readU64()};
            object.treeId = reader.readU32();
            object.anchor = readTile(reader);
            object.width = reader.readU8();
            object.length = reader.readU8();
            object.stage = static_cast<ObjectStage>(reader.readU8());
            const auto keyBytes = reader.readU8();
            if (keyBytes > MaxPlacementKeyBytes || !reader.canRead(keyBytes)) {
                throw std::runtime_error("VisibleObjects has an invalid placement key length");
            }
            const auto key = reader.readSpan(keyBytes);
            object.placementKey.assign(key.begin(), key.end());
            validateObject(object, previousId);
            previousId = object.ref.id;
            result.entries.push_back(std::move(object));
        }
        requireEnd(reader);
        return result;
    }

    std::vector<std::uint8_t> encode(const VisibleGroundItems& state)
    {
        ByteWriter writer;
        writePageHeader(writer, state);
        std::uint32_t previousId = 0;
        for (const auto& pile : state.entries) {
            validatePile(pile, previousId);
            writer.writeU32(pile.groundItemId);
            writeStack(writer, pile.stack);
            writeTile(writer, pile.tile);
            previousId = pile.groundItemId;
        }
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::VisibleGroundItems), writer.data());
    }

    VisibleGroundItems decodeVisibleGroundItems(const Packet& packet)
    {
        auto reader = stateReader(packet, ServerOpcode::VisibleGroundItems, PageHeaderBytes);
        VisibleGroundItems result;
        const auto count = readPageHeader(reader, result, 17);
        std::uint32_t previousId = 0;
        for (std::uint16_t index = 0; index < count; ++index) {
            const GroundItemState pile{reader.readU32(), readStack(reader), readTile(reader)};
            validatePile(pile, previousId);
            previousId = pile.groundItemId;
            result.entries.push_back(pile);
        }
        requireEnd(reader);
        return result;
    }

    std::vector<std::uint8_t> encodeSkillingView(std::uint32_t tick, const SkillingView& view)
    {
        validateSkillingView(tick, view);
        ByteWriter writer;
        writer.writeU32(tick);
        writer.writeU32(view.ownerId);
        writer.writeU32(view.miningExperience);
        writer.writeU8(view.miningLevel);
        writer.writeU32(view.firemakingExperience);
        writer.writeU8(view.firemakingLevel);
        writer.writeU16(static_cast<std::uint16_t>(view.rocks.size()));
        for (const auto& rock : view.rocks) {
            writer.writeU32(rock.ref.id);
            writer.writeU64(rock.ref.revision);
            writer.writeU32(rock.definitionId);
            writeTile(writer, rock.anchor);
            writer.writeU8(rock.width);
            writer.writeU8(rock.length);
            writer.writeU8(static_cast<std::uint8_t>(rock.stage));
            writer.writeU8(static_cast<std::uint8_t>(rock.placementKey.size()));
            writer.writeBytes(std::span(
                reinterpret_cast<const std::uint8_t*>(rock.placementKey.data()), rock.placementKey.size()));
        }
        writer.writeU16(static_cast<std::uint16_t>(view.poses.size()));
        for (const auto& pose : view.poses) {
            writer.writeU32(pose.playerId);
            writer.writeU8(static_cast<std::uint8_t>(pose.kind));
            writer.writeU32(pose.actionSequence);
            writer.writeU32(pose.toolItemId);
            writer.writeU32(pose.poseStartTick);
        }
        writer.writeU16(static_cast<std::uint16_t>(view.fires.size()));
        for (const auto& fire : view.fires) {
            writer.writeU32(fire.id);
            writeTile(writer, fire.tile);
            writer.writeU32(fire.startTick);
            writer.writeU64(fire.expiryTick);
        }
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::SkillingState), writer.data());
    }

    std::pair<std::uint32_t, SkillingView> decodeSkillingView(const Packet& packet)
    {
        auto reader = stateReader(packet, ServerOpcode::SkillingState, SkillingHeaderBytes);
        const auto tick = reader.readU32();
        SkillingView view;
        view.ownerId = reader.readU32();
        view.miningExperience = reader.readU32();
        view.miningLevel = reader.readU8();
        view.firemakingExperience = reader.readU32();
        view.firemakingLevel = reader.readU8();
        const auto rocks = readSkillingCount(reader, RockHeaderBytes + 1);
        for (std::uint16_t i = 0; i < rocks; ++i) {
            RockState rock;
            rock.ref = {reader.readU32(), reader.readU64()};
            rock.definitionId = reader.readU32();
            rock.anchor = readTile(reader);
            rock.width = reader.readU8();
            rock.length = reader.readU8();
            rock.stage = static_cast<ObjectStage>(reader.readU8());
            const auto size = reader.readU8();
            if (size == 0 || size > MaxPlacementKeyBytes) {
                throw std::runtime_error("SkillingState has an invalid placement key length");
            }
            const auto key = reader.readSpan(size);
            rock.placementKey.assign(key.begin(), key.end());
            view.rocks.push_back(std::move(rock));
        }
        const auto poses = readSkillingCount(reader, WorkPoseBytes);
        for (std::uint16_t i = 0; i < poses; ++i) {
            view.poses.push_back({reader.readU32(), static_cast<WorkKind>(reader.readU8()),
                reader.readU32(), reader.readU32(), reader.readU32()});
        }
        const auto fires = readSkillingCount(reader, FireStateBytes);
        for (std::uint16_t i = 0; i < fires; ++i) {
            view.fires.push_back({reader.readU32(), readTile(reader), reader.readU32(), reader.readU64()});
        }
        requireEnd(reader);
        validateSkillingView(tick, view);
        return {tick, std::move(view)};
    }

    std::vector<std::uint8_t> encode(const TickComplete& state)
    {
        validateTick(state.tick);
        ByteWriter writer;
        writer.writeU32(state.tick);
        return framePacket(static_cast<std::uint8_t>(ServerOpcode::TickComplete), writer.data());
    }

    TickComplete decodeTickComplete(const Packet& packet)
    {
        auto reader = stateReader(packet, ServerOpcode::TickComplete, 4);
        const TickComplete result{reader.readU32()};
        validateTick(result.tick);
        requireEnd(reader);
        return result;
    }
}
