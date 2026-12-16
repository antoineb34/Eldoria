#pragma once

#include <cstdint>
#include <optional>

#include "GameplayTick.h"
#include "apps/content/ProjectContent.h"
#include "PlayerActionPresentation.h"

namespace eld::client
{
    std::optional<eld::client::ConfirmedActionPose> confirmedPlayerWorkPose(
        const protocol::GameplayTick& tick, std::uint32_t playerId,
        const app::content::SkillingAppearance* skilling);
}
