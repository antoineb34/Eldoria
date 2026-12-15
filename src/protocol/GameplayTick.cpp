#include "GameplayTick.h"

#include <algorithm>
#include <iterator>
#include <span>
#include <stdexcept>
#include <utility>

#include "Opcodes.h"

namespace eld::protocol
{
    namespace
    {
        bool ownerIsInRoster(const GameplayTick& tick)
        {
            return std::ranges::find(tick.world.players, tick.owner.playerId,
                                    &PlayerState::playerId) != tick.world.players.end();
        }

        void validateSkillingRecipient(const GameplayTick& tick)
        {
            if (!tick.skilling) {
                return;
            }
            const auto owner = std::ranges::find(tick.world.players, tick.owner.playerId, &PlayerState::playerId);
            const auto& view = *tick.skilling;
            if (view.ownerId != tick.owner.playerId || owner == tick.world.players.end()) {
                throw std::runtime_error("SkillingState owner does not match the tick recipient");
            }
            for (const auto& pose : view.poses) {
                const auto actor = std::ranges::find(tick.world.players, pose.playerId, &PlayerState::playerId);
                if (actor == tick.world.players.end() || actor->tile.plane != owner->tile.plane) {
                    throw std::runtime_error("SkillingState pose is outside the recipient plane or roster");
                }
            }
            if (std::ranges::any_of(view.rocks, [&](const auto& rock) {
                    return rock.anchor.plane != owner->tile.plane;
                }) || std::ranges::any_of(view.fires, [&](const auto& fire) {
                    return fire.tile.plane != owner->tile.plane;
                })) {
                throw std::runtime_error("SkillingState visibility is outside the recipient plane");
            }
        }

        bool actorIdsMatch(const GameplayTick& tick)
        {
            return std::ranges::equal(tick.world.players, tick.actors.entries,
                                      {}, &PlayerState::playerId, &ActorPose::playerId);
        }

        void requireOrderedNpcs(const std::vector<NpcState>& npcs)
        {
            const auto id = [](const NpcState& npc) { return npc.ref.id; };
            if (!std::ranges::is_sorted(npcs, {}, id) ||
                std::ranges::adjacent_find(npcs, {}, id) != npcs.end()) {
                throw std::runtime_error("NPC visibility IDs must increase");
            }
        }

        void validateCombatView(const GameplayTick& tick)
        {
            if (!tick.combat) {
                if (!tick.combatEvents.empty() || tick.owner.action.kind == ActionKind::Attack) {
                    throw std::runtime_error("Combat event or attack has no combat view");
                }
                return;
            }
            const auto& combat = *tick.combat;
            if (combat.owner.playerId != tick.owner.playerId ||
                !std::ranges::equal(tick.world.players, combat.players, {},
                                    &PlayerState::playerId, &CombatPlayerState::playerId)) {
                throw std::runtime_error("Combat view does not match the gameplay roster and owner");
            }
            const auto player = std::ranges::find(
                combat.players, combat.owner.playerId, &CombatPlayerState::playerId);
            const auto& weapon = combat.owner.equipment[static_cast<std::size_t>(EquipmentSlot::Weapon)];
            if (player->health != combat.owner.health ||
                player->weaponItemId != (weapon ? weapon->itemId : 0)) {
                throw std::runtime_error("Combat owner health or equipment does not match public state");
            }
            requireOrderedNpcs(combat.npcs);
        }

        std::uint64_t validateSwingOrder(std::span<const CombatEvent> events, std::uint64_t last)
        {
            for (const auto& event : events) {
                if (const auto* swing = std::get_if<MeleeSwing>(&event)) {
                    if (swing->serial <= last) {
                        throw std::runtime_error("Melee swing serials must increase");
                    }
                    last = swing->serial;
                }
            }
            return last;
        }

        template <typename Page, typename Entry>
        void encodePages(std::uint32_t tick, std::span<const Entry> entries, const auto& emit)
        {
            constexpr std::size_t PageHeaderBytes = 10;
            std::vector<std::span<const Entry>> pages;
            do {
                if (pages.size() == MaxGameplayPages) {
                    throw std::length_error("Gameplay visibility exceeds the page count");
                }
                std::size_t bytes = PageHeaderBytes;
                std::size_t count = 0;
                for (const auto& entry : entries) {
                    const auto entryBytes = encodedSize(entry);
                    if (entryBytes > MaxPacketPayload - PageHeaderBytes) {
                        throw std::length_error("Gameplay visibility record exceeds one frame");
                    }
                    if (entryBytes > MaxPacketPayload - bytes) {
                        break;
                    }
                    bytes += entryBytes;
                    ++count;
                }
                pages.push_back(entries.first(count));
                entries = entries.subspan(count);
            } while (!entries.empty());

            const auto count = static_cast<std::uint16_t>(pages.size());
            for (std::uint16_t index = 0; index < count; ++index) {
                const auto page = pages[index];
                emit(encode(Page{tick, index, count, {page.begin(), page.end()}}));
            }
        }

        template <typename Entry>
        void appendPage(std::vector<Entry>& destination, std::vector<Entry>& entries, const auto& id)
        {
            if (!destination.empty() && !entries.empty() &&
                id(destination.back()) >= id(entries.front())) {
                throw std::runtime_error("Gameplay visibility IDs are unordered across pages");
            }
            destination.insert(destination.end(), std::make_move_iterator(entries.begin()),
                               std::make_move_iterator(entries.end()));
        }
    }

    std::vector<std::uint8_t> encodeGameplayTick(const GameplayTick& tick)
    {
        const auto tickNumber = tick.world.tick;
        if (tick.owner.tick != tickNumber || tick.actors.tick != tickNumber ||
            !ownerIsInRoster(tick) || !actorIdsMatch(tick)) {
            throw std::runtime_error("Gameplay state does not match its world snapshot");
        }
        if (!std::ranges::is_sorted(tick.objects, {},
                [](const auto& object) { return object.ref.id; }) ||
            !std::ranges::is_sorted(tick.groundItems, {}, &GroundItemState::groundItemId) ||
            std::ranges::adjacent_find(tick.objects, {},
                [](const auto& object) { return object.ref.id; }) != tick.objects.end() ||
            std::ranges::adjacent_find(tick.groundItems, {}, &GroundItemState::groundItemId) !=
                tick.groundItems.end()) {
            throw std::runtime_error("Gameplay visibility IDs must increase");
        }

        validateCombatView(tick);
        validateSkillingRecipient(tick);
        validateSwingOrder(tick.combatEvents, 0);

        std::vector<std::uint8_t> bytes;
        std::size_t frameCount = 0;
        const auto emit = [&bytes, &frameCount](const std::vector<std::uint8_t>& frame) {
            if (frameCount == MaxGameplayTickFrames ||
                frame.size() > MaxGameplayTickBytes - bytes.size()) {
                throw std::length_error("Gameplay state exceeds its tick budget");
            }
            ++frameCount;
            bytes.insert(bytes.end(), frame.begin(), frame.end());
        };
        emit(encode(tick.world));
        emit(encode(tick.owner));
        if (tick.skilling) {
            emit(encodeSkillingView(tickNumber, *tick.skilling));
        }
        emit(encode(tick.actors));
        encodePages<VisibleObjects>(tickNumber, std::span(tick.objects), emit);
        encodePages<VisibleGroundItems>(tickNumber, std::span(tick.groundItems), emit);
        CombatOwnerState combatOwner{tickNumber, std::nullopt};
        if (tick.combat) {
            combatOwner.owner = tick.combat->owner;
        }
        emit(encode(combatOwner));
        if (tick.combat) {
            encodePages<VisibleCombatPlayers>(tickNumber, std::span(tick.combat->players), emit);
            encodePages<VisibleNpcs>(tickNumber, std::span(tick.combat->npcs), emit);
        }
        for (const auto& event : tick.events) {
            std::visit([tickNumber, &emit](const auto& outcome) {
                if (outcome.tick != tickNumber) {
                    throw std::runtime_error("Gameplay outcome belongs to a different tick");
                }
                emit(encode(outcome));
            }, event);
        }
        if (tick.combat) {
            encodePages<CombatEvents>(tickNumber, std::span(tick.combatEvents), emit);
        }
        emit(encode(TickComplete{tickNumber}));
        return bytes;
    }

    bool sameGameplayState(const GameplayTick& earlier, const GameplayTick& later)
    {
        return earlier.events.empty() && later.events.empty() &&
            earlier.combatEvents.empty() && later.combatEvents.empty() &&
            earlier.combat == later.combat &&
            earlier.skilling == later.skilling &&
            earlier.world.players == later.world.players &&
            earlier.world.lastWalkSequence == later.world.lastWalkSequence &&
            earlier.world.walkOutcome == later.world.walkOutcome &&
            earlier.world.stepsTaken == later.world.stepsTaken &&
            earlier.owner.playerId == later.owner.playerId &&
            earlier.owner.inventoryRevision == later.owner.inventoryRevision &&
            earlier.owner.inventory == later.owner.inventory &&
            earlier.owner.woodcuttingExperience == later.owner.woodcuttingExperience &&
            earlier.owner.woodcuttingLevel == later.owner.woodcuttingLevel &&
            earlier.owner.action == later.owner.action &&
            earlier.actors.entries == later.actors.entries &&
            earlier.objects == later.objects && earlier.groundItems == later.groundItems;
    }

    void GameplayTickDecoder::requireTick(std::uint32_t tick) const
    {
        if (tick != current_.world.tick) {
            throw std::runtime_error("Gameplay frame belongs to a different tick");
        }
    }

    bool GameplayTickDecoder::acceptPage(std::uint32_t tick, std::uint16_t index, std::uint16_t count)
    {
        requireTick(tick);
        if (index != nextPage_ || (index != 0 && count != pageCount_)) {
            throw std::runtime_error("Unexpected gameplay visibility page");
        }
        pageCount_ = count;
        if (++nextPage_ == pageCount_) {
            nextPage_ = 0;
            pageCount_ = 0;
            return true;
        }
        return false;
    }

    std::optional<GameplayTick> GameplayTickDecoder::accept(const Packet& packet)
    {
        if (frames_ == MaxGameplayTickFrames || bytes_ + 3 > MaxGameplayTickBytes ||
            packet.payload.size() > MaxGameplayTickBytes - bytes_ - 3) {
            throw std::runtime_error("Gameplay tick exceeds its receive budget");
        }
        ++frames_;
        bytes_ += packet.payload.size() + 3;

        switch (next_) {
            case Next::World:
                current_.world = decodeWorldSnapshot(packet);
                if (current_.world.tick <= lastTick_) {
                    throw std::runtime_error("Gameplay tick must increase");
                }
                next_ = Next::Owner;
                break;
            case Next::Owner:
                current_.owner = decodeOwnerState(packet);
                requireTick(current_.owner.tick);
                if (!ownerIsInRoster(current_)) {
                    throw std::runtime_error("OwnerState player is absent from WorldSnapshot");
                }
                next_ = skilling_ ? Next::Skilling : Next::Actors;
                break;
            case Next::Skilling: {
                auto [tick, view] = decodeSkillingView(packet);
                requireTick(tick);
                current_.skilling = std::move(view);
                validateSkillingRecipient(current_);
                next_ = Next::Actors;
                break;
            }
            case Next::Actors:
                current_.actors = decodeActorPoses(packet);
                requireTick(current_.actors.tick);
                if (!actorIdsMatch(current_)) {
                    throw std::runtime_error("ActorPoses roster does not match WorldSnapshot");
                }
                next_ = Next::Objects;
                break;
            case Next::Objects: {
                auto page = decodeVisibleObjects(packet);
                const bool finished = acceptPage(page.tick, page.pageIndex, page.pageCount);
                appendPage(current_.objects, page.entries,
                           [](const auto& entry) { return entry.ref.id; });
                if (finished) {
                    next_ = Next::Ground;
                }
                break;
            }
            case Next::Ground: {
                auto page = decodeVisibleGroundItems(packet);
                const bool finished = acceptPage(page.tick, page.pageIndex, page.pageCount);
                appendPage(current_.groundItems, page.entries,
                           [](const auto& entry) { return entry.groundItemId; });
                if (finished) {
                    next_ = Next::CombatOwner;
                }
                break;
            }
            case Next::CombatOwner: {
                auto state = decodeCombatOwnerState(packet);
                requireTick(state.tick);
                if (state.owner) {
                    current_.combat.emplace();
                    current_.combat->owner = std::move(*state.owner);
                    next_ = Next::CombatPlayers;
                } else {
                    next_ = Next::Events;
                }
                break;
            }
            case Next::CombatPlayers: {
                auto page = decodeVisibleCombatPlayers(packet);
                const bool finished = acceptPage(page.tick, page.pageIndex, page.pageCount);
                appendPage(current_.combat->players, page.entries,
                           [](const auto& player) { return player.playerId; });
                if (finished) {
                    next_ = Next::Npcs;
                }
                break;
            }
            case Next::Npcs: {
                auto page = decodeVisibleNpcs(packet);
                const bool finished = acceptPage(page.tick, page.pageIndex, page.pageCount);
                appendPage(current_.combat->npcs, page.entries,
                           [](const auto& npc) { return npc.ref.id; });
                if (finished) {
                    next_ = Next::Events;
                }
                break;
            }
            case Next::Events: {
                switch (static_cast<ServerOpcode>(packet.opcode)) {
                    case ServerOpcode::CommandReceipt: {
                        auto receipt = decodeCommandReceipt(packet);
                        requireTick(receipt.tick);
                        current_.events.push_back(receipt);
                        break;
                    }
                    case ServerOpcode::ActionOutcome: {
                        auto outcome = decodeActionOutcome(packet);
                        requireTick(outcome.tick);
                        current_.events.push_back(outcome);
                        break;
                    }
                    case ServerOpcode::CombatEvents: {
                        if (!current_.combat) {
                            throw std::runtime_error("Combat events have no combat view");
                        }
                        auto page = decodeCombatEvents(packet);
                        const bool finished = acceptPage(page.tick, page.pageIndex, page.pageCount);
                        current_.combatEvents = std::move(page.entries);
                        next_ = finished ? Next::Complete : Next::CombatEvents;
                        break;
                    }
                    case ServerOpcode::TickComplete:
                        if (current_.combat) {
                            throw std::runtime_error("Combat tick omits its event stream");
                        }
                        return complete(packet);
                    default:
                        throw std::runtime_error("Unexpected gameplay tick frame");
                }
                break;
            }
            case Next::CombatEvents: {
                auto page = decodeCombatEvents(packet);
                const bool finished = acceptPage(page.tick, page.pageIndex, page.pageCount);
                current_.combatEvents.insert(current_.combatEvents.end(),
                    std::make_move_iterator(page.entries.begin()),
                    std::make_move_iterator(page.entries.end()));
                if (finished) {
                    next_ = Next::Complete;
                }
                break;
            }
            case Next::Complete:
                return complete(packet);
        }
        return std::nullopt;
    }

    GameplayTick GameplayTickDecoder::complete(const Packet& packet)
    {
        requireTick(decodeTickComplete(packet).tick);
        validateCombatView(current_);
        lastSwingSerial_ = validateSwingOrder(current_.combatEvents, lastSwingSerial_);
        lastTick_ = current_.world.tick;
        next_ = Next::World;
        bytes_ = 0;
        frames_ = 0;
        return std::exchange(current_, GameplayTick{});
    }
}
