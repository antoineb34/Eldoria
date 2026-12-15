#pragma once

#include <map>
#include <optional>

#include "GameplayTick.h"
#include "interface/GameplayPresentation.h"

namespace eld::client
{
    protocol::GameplayRequest toGameplayRequest(const GameplayIntent& intent);

    // The negotiated content profile binds semantic IDs to this client's cache.
    bool hasMeleeContent(std::uint32_t compatibilityId);
    std::optional<std::uint16_t> nativeGameplayItem(std::uint32_t itemId, bool melee, bool skilling = false);
    inline constexpr auto CopperPlacementKey = "varrock-southeast-copper";
    std::optional<RockTarget> copperRockTarget(const protocol::RockState& state);
    std::optional<RockTarget> pickConfirmedRock(const protocol::SkillingView& view, ObjectRef picked);

    // The draft suppresses new kinds in OwnerState; retain the accepted sequence until its terminal.
    struct SkillingRequests {
        struct Request {
            std::optional<GameplayOutcome> acceptedFeedback;
            bool hasTerminal = false;
            bool accepted = false;
        };
        std::map<std::uint32_t, Request> requests;
        std::optional<std::uint32_t> active;
        std::uint32_t lastTick = 0;

        void sent(std::uint32_t sequence, const GameplayIntent& intent);
    };
    std::optional<std::uint16_t> nativeNpc(std::uint32_t definitionId);
    ConfirmedGameplayUpdate toGameplayUpdate(
        const protocol::GameplayTick& tick,
        bool melee, SkillingRequests* skilling = nullptr);
}
