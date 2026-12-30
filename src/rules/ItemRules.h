#pragma once

#include <cstddef>
#include <cstdint>

namespace eld::game
{
    enum class ItemId : std::uint32_t {};

    struct ItemDefinition
    {
        ItemId id{};
        std::uint32_t stackLimit = 1;
    };

    struct ItemStack
    {
        ItemId item{};
        std::uint32_t quantity = 0;

        bool operator==(const ItemStack&) const = default;
    };

    inline constexpr std::size_t InventorySlotCount = 28;

    constexpr bool fitsEmptyInventory(const ItemDefinition& item, std::uint32_t quantity) noexcept
    {
        return item.id != ItemId{} && item.stackLimit != 0 && quantity != 0 &&
               quantity <= (item.stackLimit == 1 ? InventorySlotCount : item.stackLimit);
    }
}
