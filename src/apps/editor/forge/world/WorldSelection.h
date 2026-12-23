#pragma once

#include "world/WorldSession.h"

namespace eld::forge {

// Authoring selections use native anchors, unlike inspection queries which
// include any intersecting footprint. Callers verify target membership.
std::vector<assets::region::RegionId> regionsInArea(const WorldArea& area);
void appendLocationAnchors(std::vector<PlacementId>& result, const WorldSession& session,
                           assets::region::RegionId region, const WorldArea& area,
                           std::optional<std::uint16_t> definition);

}
