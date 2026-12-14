#pragma once

#include <functional>
#include <optional>

#include "GameplayTick.h"
#include "interface/GameplayPresentation.h"

namespace eld::client
{
    protocol::GameplayRequest toGameplayRequest(const GameplayIntent& intent);

    // The active content bindings resolve semantic gameplay IDs for the local cache.
    ConfirmedGameplayUpdate toGameplayUpdate(
        const protocol::GameplayTick& tick,
        const std::function<std::optional<std::uint16_t>(std::uint32_t)>& resolveItem);
}
