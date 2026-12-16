#pragma once

#include "apps/content/ProjectContent.h"
#include "game/GameplayContent.h"

namespace eld::world { class World; }

namespace eld::elserver {

game::GameplayContent loadGameplayContent(const app::content::ProjectContent& project, const world::World& world);

}
