#pragma once

#include <nlohmann/json_fwd.hpp>

#include "apps/content/ProjectContent.h"
#include "game/GameplayContent.h"

namespace eld::world { class World; }

namespace eld::elserver {

game::GameplayContent loadGameplayContent(const app::content::ProjectContent& project, const world::World& world);

game::GameplayContent loadGameplayContent(const app::content::ProjectContent& project, const world::World& world,
                                          const nlohmann::json& data);

}
