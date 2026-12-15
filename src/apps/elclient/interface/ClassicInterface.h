#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>

#include "ClassicMinimap.h"
#include "ContextMenu.h"
#include "DamageHitsplats.h"
#include "ItemIconRenderer.h"
#include "NativeCanvasAssets.h"
#include "assets/AssetManager.h"

namespace eld::client {

struct WorldSelection {
    std::optional<eld::world::TilePosition> ground;
    std::optional<WorldTarget> target;
};

class ClassicInterface {
public:
    using SelectWorld = std::function<WorldSelection(InterfacePoint)>;

    ClassicInterface(const eld::asset::AssetManager& assets, eld::graphics::TextureSystem& textures,
                     const eld::render::TextureManager& textureManager);

    InterfaceAction click(const CanvasTransform& transform, InterfacePoint point, bool primary,
                          bool running, const SelectWorld& selectWorld);
    const ClassicLayout& layout() const { return layout_; }
    bool menuVisible() const { return menu_.visible(); }
    void closeMenu() { menu_.close(); selectedUse_.reset(); }
    void apply(const ConfirmedGameplayUpdate& update);
    bool canSubmit(const MineIntent& mine) const {
        return player_ && player_->skilling && isCurrent(mine, copperRocks_);
    }
    bool canSubmit(const LightLogIntent& light) const { return isCurrent(light, player_); }
    void reset();
    void message(std::string text);

    void invalidateMinimap() { minimap_.invalidate(); }
    void drawFrame(CanvasRenderer& canvas, const CanvasTransform& transform, InterfacePoint pointer,
                   const eld::graphics::ClassicMinimapMap* map,
                   std::optional<ClassicMinimapProjection> projection,
                   std::optional<eld::world::TilePosition> walkingDestination);
    void drawSkillingPreview(CanvasRenderer& canvas, const CanvasTransform& transform,
                             InterfacePoint pointer, const SelectWorld& selectWorld);
    void drawMenu(CanvasRenderer& canvas, const CanvasTransform& transform, InterfacePoint pointer);
    void drawCross(CanvasRenderer& canvas, int x, int y, std::uint16_t frame);
    void drawHitsplats(CanvasRenderer& canvas, const CanvasTransform& transform,
                       const DamageHitsplats::FindDrawableAnchor& findAnchor);

private:
    enum class Tab { Inventory, Skills, Equipment };

    std::vector<MenuEntry> worldEntries(const WorldSelection& selection, bool running) const;
    void appendCancel(std::vector<MenuEntry>& entries) const;
    void openMenu(InterfacePoint anchor, InterfaceRect clip, std::vector<MenuEntry> entries);
    InterfaceAction clickInventory(const CanvasTransform& transform, InterfacePoint point, bool primary);
    InterfaceAction clickEquipment(const CanvasTransform& transform, InterfacePoint point, bool primary);
    void showCombatFeedback(const CombatFeedback& feedback);

    struct EquipmentSlotVisual {
        InterfaceRect bounds;
        const eld::interface::WidgetSpriteSlot* decoration = nullptr;
    };
    const eld::item::ItemData& displayItem(std::uint16_t id) const;
    bool equipmentAvailable() const;
    void drawItem(CanvasRenderer& canvas, const InterfaceRect& slot, const InventoryStack& stack);
    void drawInventory(CanvasRenderer& canvas);
    void drawEquipment(CanvasRenderer& canvas);
    std::optional<ConfirmedSkillView> skill(int cacheSkill) const;
    void drawSkills(CanvasRenderer& canvas, const CanvasTransform& transform, InterfacePoint pointer);
    void drawSkillNode(CanvasRenderer& canvas, const eld::interface::WidgetNode& node,
                       int parentX, int parentY, std::optional<std::uint16_t> hovered);
    void drawMessages(CanvasRenderer& canvas);
    void drawChrome(CanvasRenderer& canvas);

    const eld::asset::AssetManager& assets_;
    const ClassicLayout layout_;
    NativeCanvasAssets native_;
    ClassicMinimap minimap_;
    GLuint minimapTexture_ = 0;
    ItemIconRenderer icons_;
    const eld::interface::WidgetResource& skills_;
    const eld::interface::WidgetResource* equipment_ = nullptr;
    std::array<InterfaceRect, 28> slots_{};
    std::array<EquipmentSlotVisual, static_cast<std::size_t>(EquipmentSlot::Count)> equipmentSlots_{};
    Tab tab_ = Tab::Inventory;
    ContextMenu menu_;
    std::optional<ConfirmedPlayerView> player_;
    std::vector<RockTarget> copperRocks_;
    std::optional<UseItemSelection> selectedUse_;
    std::optional<std::uint32_t> lastTick_;
    DamageHitsplats hitsplats_;
    std::deque<std::string> messages_;
    std::unordered_map<std::uint16_t, GLuint> itemTextures_;
};

} // namespace eld::client
