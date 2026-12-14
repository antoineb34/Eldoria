#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string_view>

#include "world/Region.h"

namespace eld::app::oakwatch {

inline constexpr std::uint32_t CompatibilityId = 0x4f414b01; // Oakwatch gameplay catalog, revision 1.
inline constexpr std::uint32_t Tree = 1;
inline constexpr std::uint32_t BronzeAxe = 1;
inline constexpr std::uint32_t IronAxe = 2;
inline constexpr std::uint32_t SteelAxe = 3;
inline constexpr std::uint32_t Logs = 4;

inline constexpr std::uint16_t RegionId = 12850;
inline constexpr world::TilePosition TreeAnchor{3235, 3230, 0};
inline constexpr std::string_view TreePlacementKey = "oakwatch.east-road.tree";
inline constexpr int TreeWidth = 2;
inline constexpr int TreeLength = 2;
inline constexpr std::uint16_t ReadyLocation = 1278;
inline constexpr std::uint16_t StumpLocation = 1342;

struct NativeItemBinding {
    std::uint32_t item;
    std::uint16_t nativeItem;
};

inline constexpr std::array NativeAxes{
    NativeItemBinding{BronzeAxe, 1351},
    NativeItemBinding{IronAxe, 1349},
    NativeItemBinding{SteelAxe, 1353},
};
inline constexpr NativeItemBinding NativeLogs{Logs, 1511};

inline std::optional<std::uint16_t> nativeItem(std::uint32_t item)
{
    for (const auto& axe : NativeAxes) {
        if (axe.item == item) {
            return axe.nativeItem;
        }
    }
    return item == NativeLogs.item ? std::optional{NativeLogs.nativeItem} : std::nullopt;
}

// Resolve this cache's decoded ordinal from the authored tile, definition and rotation.
inline std::size_t treePlacement(const world::Region& region)
{
    std::optional<std::size_t> match;
    for (std::size_t index = 0; index < region.locations.size(); ++index) {
        const auto& location = region.locations[index];
        if (location.id == ReadyLocation && location.tile == TreeAnchor && location.shape == 10
            && location.rotation == world::QuarterTurn::One && location.solid
            && location.footprintWidth == TreeWidth && location.footprintLength == TreeLength) {
            if (match) {
                throw std::runtime_error("Oakwatch tree placement is ambiguous");
            }
            match = index;
        }
    }
    if (region.id != RegionId || !match) {
        throw std::runtime_error("Oakwatch tree placement missing at (3235,3230,0)");
    }
    return *match;
}

}
