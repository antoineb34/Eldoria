#pragma once

#include <map>
#include <optional>

#include "GameplayTick.h"
#include "apps/content/ProjectContent.h"
#include "interface/GameplayPresentation.h"

namespace eld::client
{
    protocol::GameplayRequest toGameplayRequest(const GameplayIntent& intent);

    // The negotiated content profile binds semantic IDs to this client's cache.
    std::optional<std::uint16_t> nativeGameplayItem(const app::content::ProjectContent&, std::uint32_t itemId);
    std::optional<RockTarget> configuredRockTarget(const app::content::ProjectContent&, const protocol::RockState&);
    std::optional<RockTarget> pickConfirmedRock(const app::content::ProjectContent&, const protocol::SkillingView&, ObjectRef);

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
    std::optional<std::uint16_t> nativeNpc(const app::content::ProjectContent&, std::uint32_t definitionId);
    ConfirmedGameplayUpdate toGameplayUpdate(
        const protocol::GameplayTick& tick,
        const app::content::ProjectContent&, SkillingRequests* skilling = nullptr);
}
