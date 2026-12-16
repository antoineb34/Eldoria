#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "ClassicLayout.h"
#include "GameplayPresentation.h"
#include "world/Position.h"

namespace eld::client {

enum class WalkSource { Viewport, Minimap };

struct WalkSelection {
    eld::world::TilePosition destination;
    WalkSource source = WalkSource::Viewport;
};

struct ExamineSelection {
    std::string description;
};

struct UseItemSelection {
    std::uint8_t slot;
    std::uint64_t inventoryRevision;
    std::uint16_t cacheItemId;
};

using InterfaceAction = std::variant<std::monostate, WalkSelection, ExamineSelection,
                                     GameplayIntent, UseItemSelection>;

struct MenuEntry {
    std::string label;
    InterfaceAction action;
    std::string target;
    std::uint32_t targetColor = 0xffffffff;
};

class ContextMenu {
public:
    static constexpr int TitleHeight = 18;
    static constexpr int RowHeight = 15;

    void open(InterfacePoint anchor, InterfaceRect clip, int textWidth, std::vector<MenuEntry> entries);
    bool visible() const { return !entries_.empty(); }
    void close() { entries_.clear(); }
    InterfaceRect bounds() const { return bounds_; }
    InterfaceRect row(std::size_t index) const;
    const std::vector<MenuEntry>& entries() const { return entries_; }

    // A visible menu consumes the click even if it lands outside every row.
    std::optional<InterfaceAction> click(const CanvasTransform& transform,
                                         InterfacePoint point, bool primary);

private:
    InterfaceRect bounds_{};
    std::vector<MenuEntry> entries_;
};

bool isCurrent(const DropIntent& drop, const std::optional<ConfirmedPlayerView>& view);
bool isFiremakingItem(std::optional<std::uint16_t> cacheItemId, const ConfirmedSkillingView& skilling);
bool isCurrent(const UseItemSelection& use, const std::optional<ConfirmedPlayerView>& view);
bool isCurrent(const LightLogIntent& light, const std::optional<ConfirmedPlayerView>& view);
std::optional<LightLogIntent> lightLogWith(const UseItemSelection& first, std::uint8_t secondSlot,
                                           const ConfirmedPlayerView& view);
std::optional<MineIntent> mineIntent(const RockTarget& picked, const std::vector<RockTarget>& confirmed);
bool isCurrent(const MineIntent& mine, const std::vector<RockTarget>& confirmed);
bool isCurrentEquipment(const EquipIntent& equip, const std::optional<ConfirmedPlayerView>& view);
bool isCurrentEquipment(const UnequipIntent& unequip, const std::optional<ConfirmedPlayerView>& view);

} // namespace eld::client
