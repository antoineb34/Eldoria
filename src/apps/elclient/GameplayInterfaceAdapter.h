#pragma once

#include <optional>

#include "GameplayTick.h"
#include "interface/GameplayPresentation.h"

namespace eld::client
{
    protocol::GameplayRequest toGameplayRequest(const GameplayIntent& intent);

    // The negotiated content profile binds semantic IDs to this client's cache.
    bool hasMeleeContent(std::uint32_t compatibilityId);
    std::optional<std::uint16_t> nativeGameplayItem(std::uint32_t itemId, bool melee);
    std::optional<std::uint16_t> nativeNpc(std::uint32_t definitionId);
    ConfirmedGameplayUpdate toGameplayUpdate(
        const protocol::GameplayTick& tick,
        bool melee);
}
