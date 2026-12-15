#pragma once

#include <cstdint>
#include <optional>

#include "GameplayTick.h"
#include "model/WoodcuttingPresentation.h"

namespace eld::client
{
    std::optional<eld::graphics::ConfirmedChopPose> confirmedPlayerWorkPose(
        const protocol::GameplayTick& tick, std::uint32_t playerId);
}
