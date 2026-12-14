#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Inventory.h"

namespace eld::game
{
    enum class EquipmentSlot : std::uint8_t
    {
        Head, Cape, Neck, Weapon, Torso, Shield, Legs, Hands, Feet, Ring, Ammunition, Count
    };

    struct EquipmentDefinition
    {
        ItemId item{};
        std::uint8_t requiredAttack = 1;
        std::int16_t stabAttack = 0;
        std::int16_t meleeStrength = 0;
        std::int16_t crushDefence = 0;
        std::uint16_t attackTicks = 0;
    };

    class Equipment
    {
    public:
        using Slots = std::array<std::optional<ItemStack>, static_cast<std::size_t>(EquipmentSlot::Count)>;

        const Slots& slots() const noexcept { return slots_; }
        const std::optional<ItemStack>& weapon() const noexcept
        {
            return slots_[static_cast<std::size_t>(EquipmentSlot::Weapon)];
        }
        std::uint64_t revision() const noexcept { return revision_; }

    private:
        friend class GameWorld;

        void setWeapon(std::optional<ItemStack> item) noexcept
        {
            slots_[static_cast<std::size_t>(EquipmentSlot::Weapon)] = item;
            ++revision_;
        }

        Slots slots_{};
        std::uint64_t revision_ = 0;
    };
}
