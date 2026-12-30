#pragma once

#include "rules/ItemRules.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace eld::game
{
    class Inventory
    {
    public:
        static constexpr std::size_t SlotCount = InventorySlotCount;
        using Slots = std::array<std::optional<ItemStack>, SlotCount>;

        const Slots& slots() const noexcept { return slots_; }
        std::uint64_t revision() const noexcept { return revision_; }

        static constexpr bool canFitEmpty(const ItemDefinition& item, std::uint32_t quantity) noexcept {
            return fitsEmptyInventory(item, quantity);
        }
        bool canAdd(const ItemDefinition& item, std::uint32_t quantity) const noexcept;
        bool add(const ItemDefinition& item, std::uint32_t quantity) noexcept;
        std::optional<ItemStack> remove(std::size_t slot, std::uint32_t quantity) noexcept;

    private:
        Slots slots_{};
        std::uint64_t revision_ = 0;
    };
}
