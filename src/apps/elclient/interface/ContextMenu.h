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
    bool running;
    WalkSource source = WalkSource::Viewport;
};

struct ExamineSelection {
    std::string description;
};

using InterfaceAction = std::variant<std::monostate, WalkSelection, ExamineSelection, GameplayIntent>;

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
bool isCurrentEquipment(const EquipIntent& equip, const std::optional<ConfirmedPlayerView>& view);
bool isCurrentEquipment(const UnequipIntent& unequip, const std::optional<ConfirmedPlayerView>& view);

} // namespace eld::client
