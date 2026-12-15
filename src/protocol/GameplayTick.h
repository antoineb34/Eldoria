#pragma once

#include <optional>
#include <vector>

#include "CombatPackets.h"

namespace eld::protocol
{
    inline constexpr std::size_t MaxGameplayTickBytes = 12 * 1024;
    inline constexpr std::size_t MaxGameplayTickFrames = 32;

    struct CombatView
    {
        CombatOwner owner;
        std::vector<CombatPlayerState> players;
        std::vector<NpcState> npcs;

        bool operator==(const CombatView&) const = default;
    };

    struct GameplayTick
    {
        WorldSnapshot world;
        OwnerState owner;
        ActorPoses actors;
        std::vector<WorldObjectState> objects;
        std::vector<GroundItemState> groundItems;
        std::vector<GameplayEvent> events;
        std::optional<CombatView> combat;
        std::vector<CombatEvent> combatEvents;
        std::optional<SkillingView> skilling;
    };

    // A complete bundle carries one recipient's view. Queue only after all frames encode.
    std::vector<std::uint8_t> encodeGameplayTick(const GameplayTick& tick);
    bool sameGameplayState(const GameplayTick& earlier, const GameplayTick& later);

    class GameplayTickDecoder
    {
    public:
        explicit GameplayTickDecoder(bool skilling = false) : skilling_(skilling) {}
        std::optional<GameplayTick> accept(const Packet& packet);

    private:
        enum class Next
        {
            World, Owner, Skilling, Actors, Objects, Ground, CombatOwner, CombatPlayers, Npcs,
            Events, CombatEvents, Complete
        };

        GameplayTick complete(const Packet& packet);
        void requireTick(std::uint32_t tick) const;
        bool acceptPage(std::uint32_t tick, std::uint16_t index, std::uint16_t count);

        bool skilling_;
        GameplayTick current_;
        Next next_ = Next::World;
        std::uint32_t lastTick_ = 0;
        std::uint64_t lastSwingSerial_ = 0;
        std::uint16_t nextPage_ = 0;
        std::uint16_t pageCount_ = 0;
        std::size_t bytes_ = 0;
        std::size_t frames_ = 0;
    };
}
