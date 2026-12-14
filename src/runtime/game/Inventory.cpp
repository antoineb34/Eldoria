#include "Inventory.h"

#include <algorithm>

namespace eld::game
{
    bool Inventory::canAdd(const ItemDefinition& item, std::uint32_t quantity) const noexcept
    {
        if (item.id == ItemId{} || item.stackLimit == 0 || quantity == 0) {
            return false;
        }
        if (item.stackLimit == 1) {
            return std::ranges::count_if(slots_, [](const auto& slot) { return !slot; }) >= quantity;
        }
        for (const auto& slot : slots_) {
            if (slot && slot->item == item.id) {
                return slot->quantity <= item.stackLimit &&
                    quantity <= item.stackLimit - slot->quantity;
            }
        }
        return quantity <= item.stackLimit &&
            std::ranges::any_of(slots_, [](const auto& slot) { return !slot; });
    }

    bool Inventory::add(const ItemDefinition& item, std::uint32_t quantity) noexcept
    {
        if (!canAdd(item, quantity)) {
            return false;
        }
        if (item.stackLimit > 1) {
            const auto existing = std::ranges::find_if(slots_, [&item](const auto& slot) {
                return slot && slot->item == item.id;
            });
            if (existing != slots_.end()) {
                (*existing)->quantity += quantity;
            } else {
                const auto free = std::ranges::find_if(slots_, [](const auto& slot) { return !slot; });
                *free = ItemStack{item.id, quantity};
            }
        } else {
            for (auto& slot : slots_) {
                if (!slot) {
                    slot = ItemStack{item.id, 1};
                    if (--quantity == 0) {
                        break;
                    }
                }
            }
        }
        ++revision_;
        return true;
    }

    std::optional<ItemStack> Inventory::remove(std::size_t index, std::uint32_t quantity) noexcept
    {
        if (index >= slots_.size() || !slots_[index] || quantity == 0 ||
            quantity > slots_[index]->quantity) {
            return std::nullopt;
        }
        auto& slot = slots_[index];
        const ItemStack removed{slot->item, quantity};
        slot->quantity -= quantity;
        if (slot->quantity == 0) {
            slot.reset();
        }
        ++revision_;
        return removed;
    }
}
