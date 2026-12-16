#include "ContextMenu.h"

#include <algorithm>
#include <utility>

namespace eld::client {

void ContextMenu::open(InterfacePoint anchor, InterfaceRect clip, int textWidth,
                       std::vector<MenuEntry> entries) {
    const int width = std::min(textWidth + 8, clip.width);
    const int height = TitleHeight + RowHeight * static_cast<int>(entries.size()) + 4;
    const int left = static_cast<int>(anchor.x) - width / 2;
    bounds_ = {
        std::clamp(left, clip.x, clip.x + clip.width - width),
        std::clamp(static_cast<int>(anchor.y), clip.y, std::max(clip.y, clip.y + clip.height - height)),
        width, height
    };
    entries_ = std::move(entries);
}

InterfaceRect ContextMenu::row(std::size_t index) const {
    return {bounds_.x + 2, bounds_.y + TitleHeight + static_cast<int>(index) * RowHeight,
            bounds_.width - 4, RowHeight};
}

std::optional<InterfaceAction> ContextMenu::click(const CanvasTransform& transform,
                                                  InterfacePoint point, bool primary) {
    if (!visible()) {
        return std::nullopt;
    }

    InterfaceAction action;
    if (primary) {
        for (std::size_t index = 0; index < entries_.size(); ++index) {
            if (transform.drawable(row(index)).contains(point)) {
                action = std::move(entries_[index].action);
                break;
            }
        }
    }
    close();
    return action;
}

bool isCurrent(const DropIntent& drop, const std::optional<ConfirmedPlayerView>& view) {
    if (!view || drop.inventoryRevision != view->inventoryRevision ||
        drop.slot >= view->inventory.size() || drop.quantity == 0) {
        return false;
    }
    const auto& item = view->inventory[drop.slot];
    return item && drop.quantity <= item->quantity;
}

bool isCurrentEquipment(const EquipIntent& equip, const std::optional<ConfirmedPlayerView>& view) {
    if (!view || !view->combat || equip.inventoryRevision != view->inventoryRevision ||
        equip.equipmentRevision != view->combat->equipmentRevision ||
        equip.slot >= view->inventory.size()) {
        return false;
    }
    const auto& item = view->inventory[equip.slot];
    return item && item->quantity != 0 && item->canWield;
}

bool isCurrentEquipment(const UnequipIntent& unequip, const std::optional<ConfirmedPlayerView>& view) {
    if (!view || !view->combat || unequip.inventoryRevision != view->inventoryRevision ||
        unequip.equipmentRevision != view->combat->equipmentRevision ||
        unequip.slot != EquipmentSlot::Weapon) {
        return false;
    }
    const auto& item = view->combat->equipment[static_cast<std::size_t>(unequip.slot)];
    return item && item->quantity != 0;
}

namespace {
bool containsItem(const ConfirmedPlayerView& view, std::uint8_t slot, std::uint16_t cacheItemId) {
    return slot < view.inventory.size() && view.inventory[slot] &&
           view.inventory[slot]->quantity != 0 && view.inventory[slot]->cacheItemId == cacheItemId;
}
}

bool isFiremakingItem(std::optional<std::uint16_t> cacheItemId, const ConfirmedSkillingView& skilling) {
    return skilling.firemakingItems &&
           (cacheItemId == skilling.firemakingItems->ignition || cacheItemId == skilling.firemakingItems->fuel);
}

bool isCurrent(const UseItemSelection& use, const std::optional<ConfirmedPlayerView>& view) {
    return view && view->skilling && use.inventoryRevision == view->inventoryRevision &&
           isFiremakingItem(use.cacheItemId, *view->skilling) && containsItem(*view, use.slot, use.cacheItemId);
}

bool isCurrent(const LightLogIntent& light, const std::optional<ConfirmedPlayerView>& view) {
    return view && view->skilling && view->skilling->firemakingItems && light.inventoryRevision == view->inventoryRevision &&
           light.tinderboxSlot != light.logSlot && containsItem(*view, light.tinderboxSlot, view->skilling->firemakingItems->ignition) &&
           containsItem(*view, light.logSlot, view->skilling->firemakingItems->fuel);
}

std::optional<LightLogIntent> lightLogWith(const UseItemSelection& first, std::uint8_t secondSlot,
                                           const ConfirmedPlayerView& view) {
    if (!view.skilling || first.inventoryRevision != view.inventoryRevision || first.slot == secondSlot ||
        !isFiremakingItem(first.cacheItemId, *view.skilling) || !containsItem(view, first.slot, first.cacheItemId)) {
        return std::nullopt;
    }
    const auto& items = *view.skilling->firemakingItems;
    const auto other = first.cacheItemId == items.ignition ? items.fuel : items.ignition;
    if (!containsItem(view, secondSlot, other)) {
        return std::nullopt;
    }
    return first.cacheItemId == items.ignition
        ? LightLogIntent{first.slot, secondSlot, view.inventoryRevision}
        : LightLogIntent{secondSlot, first.slot, view.inventoryRevision};
}

bool isCurrent(const MineIntent& mine, const std::vector<RockTarget>& confirmed) {
    return std::ranges::any_of(confirmed, [&mine](const RockTarget& rock) {
        return rock.ready && rock.object.id == mine.rock.id && rock.object.revision == mine.rock.revision;
    });
}

std::optional<MineIntent> mineIntent(const RockTarget& picked, const std::vector<RockTarget>& confirmed) {
    const MineIntent mine{picked.object};
    if (!picked.ready || !isCurrent(mine, confirmed)) {
        return std::nullopt;
    }
    return mine;
}

} // namespace eld::client
