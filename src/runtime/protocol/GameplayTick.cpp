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

        bool actorIdsMatch(const GameplayTick& tick)
        {
            return std::ranges::equal(tick.world.players, tick.actors.entries,
                                      {}, &PlayerState::playerId, &ActorPose::playerId);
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
        emit(encode(tick.actors));
        encodePages<VisibleObjects>(tickNumber, std::span(tick.objects), emit);
        encodePages<VisibleGroundItems>(tickNumber, std::span(tick.groundItems), emit);
        for (const auto& event : tick.events) {
            std::visit([tickNumber, &emit](const auto& outcome) {
                if (outcome.tick != tickNumber) {
                    throw std::runtime_error("Gameplay outcome belongs to a different tick");
                }
                emit(encode(outcome));
            }, event);
        }
        emit(encode(TickComplete{tickNumber}));
        return bytes;
    }

    bool sameGameplayState(const GameplayTick& earlier, const GameplayTick& later)
    {
        return earlier.events.empty() && later.events.empty() &&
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
                next_ = Next::Actors;
                break;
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
                    case ServerOpcode::TickComplete:
                        requireTick(decodeTickComplete(packet).tick);
                        lastTick_ = current_.world.tick;
                        next_ = Next::World;
                        bytes_ = 0;
                        frames_ = 0;
                        return std::exchange(current_, GameplayTick{});
                    default:
                        throw std::runtime_error("Unexpected gameplay tick frame");
                }
                break;
            }
        }
        return std::nullopt;
    }
}
