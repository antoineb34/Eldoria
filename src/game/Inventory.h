#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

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

    class Inventory
    {
    public:
        static constexpr std::size_t SlotCount = 28;
        using Slots = std::array<std::optional<ItemStack>, SlotCount>;

        const Slots& slots() const noexcept { return slots_; }
        std::uint64_t revision() const noexcept { return revision_; }

        static constexpr bool canFitEmpty(const ItemDefinition& item, std::uint32_t quantity) noexcept {
            return item.id != ItemId{} && item.stackLimit != 0 && quantity != 0 &&
                quantity <= (item.stackLimit == 1 ? SlotCount : item.stackLimit);
        }
        bool canAdd(const ItemDefinition& item, std::uint32_t quantity) const noexcept;
        bool add(const ItemDefinition& item, std::uint32_t quantity) noexcept;
        std::optional<ItemStack> remove(std::size_t slot, std::uint32_t quantity) noexcept;

    private:
        Slots slots_{};
        std::uint64_t revision_ = 0;
    };
}
