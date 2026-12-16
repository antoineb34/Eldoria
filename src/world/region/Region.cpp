#include "world/region/Region.h"

#include <stdexcept>
#include <utility>

#include "world/collision/CollisionBuilder.h"

namespace eld::world {

Region::Region(std::uint16_t regionId)
    : Region(regionId, Terrains{Terrain(0), Terrain(1), Terrain(2), Terrain(3)}) {}

Region::Region(std::uint16_t regionId, Terrains terrains, std::vector<Location> locations)
    : id(regionId), planes_{{
          Plane(0, std::move(terrains[0])), Plane(1, std::move(terrains[1])),
          Plane(2, std::move(terrains[2])), Plane(3, std::move(terrains[3]))
      }} {
    locationAnchors_.reserve(locations.size());
    for (auto& location : locations) {
        const auto position = localPosition({location.tile.x, location.tile.y, location.sourcePlane});
        auto& anchored = planes_.at(location.sourcePlane).terrain_.tile(position).locations;
        location.ordinal = locationAnchors_.size();
        locationAnchors_.push_back({position, location.sourcePlane, anchored.size()});
        anchored.push_back(std::move(location));
    }
    collision = CollisionBuilder::build(*this);
}

TerrainOrigin Region::originFor(std::uint16_t id) {
    return {(id >> 8) * Terrain::Size, (id & 0xff) * Terrain::Size};
}

TerrainLayerPosition Region::layerPosition(std::size_t level, int x, int y) const {
    if (level >= PlaneCount || !Terrain::contains({x, y})) {
        throw std::out_of_range("Local position is outside the region");
    }
    const auto base = origin();
    return {base.x + x, base.y + y, static_cast<int>(level)};
}

bool Region::contains(TerrainLayerPosition position) const {
    const auto base = origin();
    return position.sourcePlane >= 0 && static_cast<std::size_t>(position.sourcePlane) < PlaneCount &&
           position.x >= base.x && position.x < base.x + Terrain::Size &&
           position.y >= base.y && position.y < base.y + Terrain::Size;
}

const Tile& Region::tile(TerrainLayerPosition position) const {
    return plane(position.sourcePlane).terrain().tile(localPosition(position));
}

TerrainCornerHeights Region::cornerHeights(TerrainLayerPosition position) const {
    return plane(position.sourcePlane).terrain().cornerHeights(localPosition(position));
}

float Region::heightAt(TerrainLayerPosition position, TileLocalPosition local) const {
    return plane(position.sourcePlane).terrain().heightAt(localPosition(position), local);
}

const Location& Region::location(std::size_t ordinal) const {
    const auto& anchor = locationAnchors_.at(ordinal);
    return plane(anchor.level).terrain().tile(anchor.position).locations.at(anchor.index);
}

Position Region::localPosition(TerrainLayerPosition position) const {
    const auto base = origin();
    if (position.x < base.x || position.x >= base.x + Terrain::Size ||
        position.y < base.y || position.y >= base.y + Terrain::Size) {
        throw std::out_of_range("Source position is outside the region");
    }
    return {position.x - base.x, position.y - base.y};
}

}
