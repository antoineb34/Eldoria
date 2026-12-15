#include "ClassicInterface.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace eld::client {
namespace {

constexpr std::uint16_t InventoryRoot = 3213;
constexpr std::uint16_t InventoryGrid = 3214;
constexpr std::uint16_t SkillsRoot = 3917;
constexpr std::uint16_t EquipmentRoot = 1644;
constexpr std::uint16_t EquipmentGrid = 1688;
constexpr int SlotSize = 32;
constexpr InterfaceRect PreviewCopperButton{12, 12, 103, 21};

// Equipment uses the gameplay slot order with holes in the native 3x5 widget.
constexpr std::array<std::uint8_t, static_cast<std::size_t>(EquipmentSlot::Count)> EquipmentSlots{
    0, 1, 2, 3, 4, 5, 7, 9, 10, 12, 13
};
enum CacheSkill { Attack = 0, Defence = 1, Strength = 2, Hitpoints = 3, Woodcutting = 8, Firemaking = 11, Mining = 14 };
struct SkillHover {
    CacheSkill skill;
    std::uint16_t root;
    std::uint16_t nextLevelLabel;
};
constexpr std::array SkillHovers{
    SkillHover{Attack, 4040, 4043},
    SkillHover{Strength, 4046, 4049},
    SkillHover{Defence, 4052, 4055},
    SkillHover{Hitpoints, 4076, 4079},
    SkillHover{Woodcutting, 4142, 4145}
};

constexpr std::uint32_t DarkStone = 0x262824ff;
constexpr std::uint32_t RailTint = 0xa8b5a9ff;
constexpr std::uint32_t BrassEdge = 0x85724fff;
constexpr std::uint32_t TextColor = 0xe8dcbcff;
constexpr std::uint32_t MenuStone = 0x5d5447ff;
constexpr std::uint32_t Black = 0x000000ff;
constexpr std::uint32_t White = 0xffffffff;
constexpr std::uint32_t Yellow = 0xffff00ff;
constexpr std::uint32_t LocationNameColor = 0x00ffffff;
constexpr std::uint32_t ItemNameColor = 0xff9040ff;
constexpr auto WeaponSlotIndex = static_cast<std::size_t>(EquipmentSlot::Weapon);

std::string quantityText(std::uint32_t quantity) {
    if (quantity >= 10'000'000) {
        return std::to_string(quantity / 1'000'000) + "M";
    }
    if (quantity >= 100'000) {
        return std::to_string(quantity / 1'000) + "K";
    }
    return std::to_string(quantity);
}

std::string xpText(std::uint32_t tenths) {
    auto amount = std::to_string(tenths / 10);
    if (tenths % 10 != 0) {
        amount += '.' + std::to_string(tenths % 10);
    }
    return amount;
}

std::string examine(std::string_view name, std::string_view description) {
    return description.empty() ? "It's " + std::string(name) + "." : std::string(description);
}

std::string_view outcomeText(GameplayOutcome outcome) {
    switch (outcome) {
    case GameplayOutcome::Accepted:
    case GameplayOutcome::AlreadyActive:
    case GameplayOutcome::Duplicate:
    case GameplayOutcome::Replaced: return {};
    case GameplayOutcome::Completed: return "Action completed.";
    case GameplayOutcome::InvalidSequence:
    case GameplayOutcome::UnknownPlayer: return "That action was rejected.";
    case GameplayOutcome::InvalidWalk: return "I can't walk there.";
    case GameplayOutcome::StaleTarget:
    case GameplayOutcome::TargetUnavailable: return "That target is no longer available.";
    case GameplayOutcome::WrongPlane: return "You can't reach that from this level.";
    case GameplayOutcome::NoRoute: return "I can't reach that.";
    case GameplayOutcome::InterruptedRoute: return "Your movement was interrupted.";
    case GameplayOutcome::TreeLevelRequired: return "Your Woodcutting level is too low.";
    case GameplayOutcome::AxeRequired: return "You need an axe to chop this tree.";
    case GameplayOutcome::AxeLevelRequired: return "Your Woodcutting level is too low for that axe.";
    case GameplayOutcome::InventoryFull: return "Your inventory is full.";
    case GameplayOutcome::StaleInventory:
    case GameplayOutcome::InvalidSlot: return "Your inventory has changed.";
    case GameplayOutcome::InvalidQuantity: return "That quantity isn't available.";
    case GameplayOutcome::GroundCapacity: return "You can't drop any more items here.";
    case GameplayOutcome::Cancelled: return "Action cancelled.";
    case GameplayOutcome::StaleEquipment: return "Your equipment has changed.";
    case GameplayOutcome::NotEquippable: return "You can't equip that item.";
    case GameplayOutcome::EquipmentLevelRequired: return "Your level is too low to equip that item.";
    case GameplayOutcome::WeaponRequired: return "You need a weapon to attack.";
    case GameplayOutcome::ActorDead: return "You can't do that while defeated.";
    case GameplayOutcome::InterruptedByCombat: return "Combat interrupted your action.";
    case GameplayOutcome::MiningLevelRequired: return "Your Mining level is too low.";
    case GameplayOutcome::PickaxeRequired: return "You need a pickaxe to mine this rock.";
    case GameplayOutcome::PickaxeLevelRequired: return "Your Mining level is too low for that pickaxe.";
    case GameplayOutcome::FiremakingLevelRequired: return "Your Firemaking level is too low.";
    case GameplayOutcome::InvalidFiremakingItems: return "You need a tinderbox and logs.";
    case GameplayOutcome::FiremakingTileUnavailable: return "Use clear ground in a Firemaking area.";
    case GameplayOutcome::FireCapacity: return "No more fires can be lit right now.";
    case GameplayOutcome::MiningAccepted: return "You begin mining the rock.";
    case GameplayOutcome::FiremakingAccepted: return "You attempt to light the logs.";
    }
    return {};
}

std::uint32_t widgetColor(std::uint32_t rgb) {
    return (rgb << 8) | 0xff;
}

} // namespace

ClassicInterface::ClassicInterface(const eld::asset::AssetManager& assets,
                                   eld::graphics::TextureSystem& textures,
                                   const eld::render::TextureManager& textureManager)
    : assets_(assets), native_(assets.fonts, assets.sprites), minimap_(assets.sprites),
      icons_(assets.items, assets.models, textures, textureManager),
      skills_(assets.widgets.resource(SkillsRoot)) {
    if (assets.widgets.contains(EquipmentRoot)) {
        equipment_ = &assets.widgets.resource(EquipmentRoot);
        for (const auto& child : equipment_->root.children) {
            const auto& widget = child.data;
            if (widget.id != EquipmentGrid || widget.type != 2 || widget.width == 0) {
                continue;
            }
            for (std::size_t index = 0; index < EquipmentSlots.size(); ++index) {
                const auto nativeSlot = EquipmentSlots[index];
                const auto decoration = std::ranges::find(widget.inventorySprites, nativeSlot,
                                                          &eld::interface::WidgetSpriteSlot::slot);
                if (decoration == widget.inventorySprites.end()) {
                    continue;
                }
                const int x = layout_.sidebar.x + child.x
                    + (nativeSlot % widget.width) * (SlotSize + widget.inventoryPaddingX) + decoration->x;
                const int y = layout_.sidebar.y + child.y
                    + (nativeSlot / widget.width) * (SlotSize + widget.inventoryPaddingY) + decoration->y;
                equipmentSlots_[index] = {{x, y, SlotSize, SlotSize}, &*decoration};
            }
            break;
        }
    }
    const auto& children = assets.widgets.resource(InventoryRoot).root.children;
    const auto grid = std::ranges::find_if(children, [](const auto& node) {
        return node.data.id == InventoryGrid && node.data.type == 2;
    });
    if (grid == children.end() || grid->data.width == 0 ||
        static_cast<std::size_t>(grid->data.width) * grid->data.height != slots_.size()) {
        throw std::runtime_error("Classic Inventory definition does not describe 28 slots");
    }
    for (std::size_t slot = 0; slot < slots_.size(); ++slot) {
        const int column = slot % grid->data.width;
        const int row = slot / grid->data.width;
        slots_[slot] = {
            layout_.sidebar.x + grid->x + column * (SlotSize + grid->data.inventoryPaddingX),
            layout_.sidebar.y + grid->y + row * (SlotSize + grid->data.inventoryPaddingY),
            SlotSize, SlotSize
        };
    }
    for (const auto& sprite : grid->data.inventorySprites) {
        if (sprite.slot < slots_.size()) {
            slots_[sprite.slot].x += sprite.x;
            slots_[sprite.slot].y += sprite.y;
        }
    }
}

void ClassicInterface::message(std::string text) {
    constexpr std::size_t HistoryLimit = 100;
    if (messages_.size() == HistoryLimit) {
        messages_.pop_front();
    }
    messages_.push_back(std::move(text));
}

void ClassicInterface::apply(const ConfirmedGameplayUpdate& update) {
    const auto previous = player_;
    if (!acceptGameplayState(update, lastTick_, player_, copperRocks_)) {
        return;
    }
    hitsplats_.add(update.damage, DamageHitsplats::Clock::now());
    if (tab_ == Tab::Equipment && !equipmentAvailable()) {
        tab_ = Tab::Inventory;
    }
    for (const auto outcome : update.outcomes) {
        if (const auto text = outcomeText(outcome); !text.empty()) {
            message(std::string(text));
        }
    }
    if (previous && player_->woodcuttingXpTenths > previous->woodcuttingXpTenths) {
        message("You gain " + xpText(player_->woodcuttingXpTenths - previous->woodcuttingXpTenths) +
                " Woodcutting XP.");
    }
    if (previous && player_->woodcuttingLevel > previous->woodcuttingLevel) {
        message("Your Woodcutting level is now " + std::to_string(player_->woodcuttingLevel) + ".");
    }
    for (const auto& feedback : update.combatFeedback) {
        showCombatFeedback(feedback);
    }
    const auto skillChange = [this](std::string name, ConfirmedSkillView oldSkill, ConfirmedSkillView newSkill) {
        if (newSkill.xpTenths > oldSkill.xpTenths) {
            message("You gain " + xpText(newSkill.xpTenths - oldSkill.xpTenths) + " " + name + " XP.");
        }
        if (newSkill.level > oldSkill.level) {
            message("Your " + name + " level is now " + std::to_string(newSkill.level) + ".");
        }
    };
    if (previous && previous->skilling && player_->skilling) {
        skillChange("Mining", previous->skilling->mining, player_->skilling->mining);
        skillChange("Firemaking", previous->skilling->firemaking, player_->skilling->firemaking);
    }
    if (!previous || !previous->combat || !player_->combat) {
        return;
    }

    const auto& before = *previous->combat;
    const auto& after = *player_->combat;
    const auto weapon = [](const auto& combat) -> std::optional<std::uint16_t> {
        const auto& stack = combat.equipment[WeaponSlotIndex];
        return stack ? stack->cacheItemId : std::nullopt;
    };
    const auto oldWeapon = weapon(before);
    const auto newWeapon = weapon(after);
    if (oldWeapon != newWeapon) {
        if (newWeapon && assets_.items.contains(*newWeapon)) {
            message("You wield the " + displayItem(*newWeapon).name + ".");
        } else if (oldWeapon && assets_.items.contains(*oldWeapon)) {
            message("You remove the " + displayItem(*oldWeapon).name + ".");
        }
    }
    skillChange("Attack", before.attack, after.attack);
    skillChange("Strength", before.strength, after.strength);
    skillChange("Defence", before.defence, after.defence);
    skillChange("Hitpoints", before.hitpoints, after.hitpoints);
}

void ClassicInterface::showCombatFeedback(const CombatFeedback& feedback) {
    const auto npc = feedback.npcDefinition ? assets_.npcs.find(*feedback.npcDefinition) : std::nullopt;
    const std::string target = npc ? "the " + npc->name : "your opponent";
    const auto damage = std::to_string(feedback.damage);
    using Kind = CombatFeedback::Kind;
    switch (feedback.kind) {
    case Kind::Hit: message("You hit " + target + " for " + damage + "."); break;
    case Kind::Miss: message("You miss " + target + "."); break;
    case Kind::Damaged:
        message(npc ? "The " + npc->name + " hits you for " + damage + "." : "You take " + damage + " damage.");
        break;
    case Kind::Avoided: message(npc ? "The " + npc->name + " misses you." : "Your opponent misses you."); break;
    case Kind::DefeatedNpc: message("You defeat " + target + "."); break;
    case Kind::PlayerDefeated: closeMenu(); message("Oh dear, you are dead!"); break;
    case Kind::PlayerRespawned: closeMenu(); message("You have respawned."); break;
    }

}

void ClassicInterface::reset() {
    closeMenu();
    invalidateMinimap();
    player_.reset();
    copperRocks_.clear();
    lastTick_.reset();
    hitsplats_ = {};
    if (tab_ == Tab::Equipment) {
        tab_ = Tab::Inventory;
    }
}

InterfaceAction ClassicInterface::click(const CanvasTransform& transform, InterfacePoint point,
                                         bool primary, bool running, const SelectWorld& selectWorld) {
    if (auto consumed = menu_.click(transform, point, primary)) {
        if (const auto* use = std::get_if<UseItemSelection>(&*consumed)) {
            if (isCurrent(*use, player_)) {
                selectedUse_ = *use;
            } else {
                selectedUse_.reset();
                message("Your inventory has changed.");
            }
            return {};
        }
        selectedUse_.reset();
        if (const auto* intent = std::get_if<GameplayIntent>(&*consumed)) {
            if (const auto* drop = std::get_if<DropIntent>(intent); drop && !isCurrent(*drop, player_)) {
                message("Your inventory has changed.");
                return {};
            }
            const auto* equip = std::get_if<EquipIntent>(intent);
            const auto* unequip = std::get_if<UnequipIntent>(intent);
            if ((equip && !isCurrentEquipment(*equip, player_)) || (unequip && !isCurrentEquipment(*unequip, player_))) {
                message("Your inventory or equipment has changed.");
                return {};
            }
        }
        return std::move(*consumed);
    }
    if (tab_ != Tab::Inventory || !transform.drawable(layout_.sidebar).contains(point)) {
        selectedUse_.reset();
    }
    if (primary && transform.drawable(layout_.inventoryTab).contains(point)) {
        tab_ = Tab::Inventory;
        return {};
    }
    if (primary && transform.drawable(layout_.skillsTab).contains(point)) {
        tab_ = Tab::Skills;
        return {};
    }
    if (primary && equipmentAvailable() && transform.drawable(layout_.equipmentTab).contains(point)) {
        tab_ = Tab::Equipment;
        return {};
    }
    if (transform.drawable(layout_.sidebar).contains(point)) {
        if (tab_ == Tab::Inventory) {
            return clickInventory(transform, point, primary);
        }
        if (tab_ == Tab::Equipment) {
            return clickEquipment(transform, point, primary);
        }
        return {};
    }

    const auto mapBounds = transform.drawable(layout_.minimap);
    if (mapBounds.contains(point)) {
        if (primary) {
            if (const auto destination = minimap_.destination(point, mapBounds)) {
                return WalkSelection{*destination, running, WalkSource::Minimap};
            }
        }
        return {};
    }

    if (player_ && player_->skilling && !copperRocks_.empty() &&
        transform.drawable(PreviewCopperButton).contains(point)) {
        const auto& rock = copperRocks_.front();
        WorldSelection selection;
        selection.target = rock;
        auto entries = worldEntries(selection, running);
        if (primary) {
            if (const auto mine = mineIntent(rock, copperRocks_)) {
                return GameplayIntent{*mine};
            }
            message("Wait for the Copper rock to replenish.");
        } else {
            appendCancel(entries);
            openMenu(transform.drawableToCanvas(point), layout_.world, std::move(entries));
        }
        return {};
    }
    if (const auto pixel = transform.viewportPixel(layout_.world, point)) {
        auto entries = worldEntries(selectWorld(*pixel), running);
        if (primary) {
            if (!entries.empty()) {
                return std::move(entries.front().action);
            }
        } else {
            appendCancel(entries);
            openMenu(transform.drawableToCanvas(point), layout_.world, std::move(entries));
        }
    }
    return {};
}

const eld::item::ItemData& ClassicInterface::displayItem(std::uint16_t id) const {
    const auto& item = assets_.items.data(id);
    return item.noteTemplateId && item.noteItemId ? assets_.items.data(*item.noteItemId) : item;
}

InterfaceAction ClassicInterface::clickInventory(const CanvasTransform& transform,
                                                   InterfacePoint point, bool primary) {
    if (!player_) {
        return {};
    }
    const auto selected = std::exchange(selectedUse_, std::nullopt);
    if (selected && primary && !isCurrent(*selected, player_)) {
        message("Your inventory has changed.");
        return {};
    }
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        if (!transform.drawable(slots_[index]).contains(point)) {
            continue;
        }
        const auto slot = static_cast<std::uint8_t>(index);
        if (selected && primary) {
            if (const auto light = lightLogWith(*selected, slot, *player_)) {
                return GameplayIntent{*light};
            }
            message("Use a tinderbox with logs.");
            return {};
        }
        const auto& stack = player_->inventory[index];
        if (!stack || stack->quantity == 0) {
            break;
        }
        std::optional<EquipIntent> equip;
        if (player_->combat && stack->canWield) {
            equip = EquipIntent{slot, player_->inventoryRevision, player_->combat->equipmentRevision};
        }
        if (primary) {
            if (equip) {
                return GameplayIntent{*equip};
            }
            break;
        }
        std::vector<MenuEntry> entries;
        const auto id = stack->cacheItemId;
        const bool known = id && assets_.items.contains(*id);
        const std::string name = known ? displayItem(*id).name : "item";
        if (equip) {
            entries.push_back({"Wield", GameplayIntent{*equip}, name, ItemNameColor});
        }
        if (player_->skilling && isFiremakingItem(id)) {
            entries.push_back({"Use", UseItemSelection{slot, player_->inventoryRevision, *id},
                               name, ItemNameColor});
        }
        entries.push_back({"Drop", GameplayIntent{DropIntent{slot, player_->inventoryRevision, stack->quantity}},
                           name, ItemNameColor});
        entries.push_back({"Examine", ExamineSelection{
            examine(name, known ? displayItem(*id).description : std::string_view{})},
            name, ItemNameColor});
        appendCancel(entries);
        openMenu(transform.drawableToCanvas(point), layout_.sidebar, std::move(entries));
        break;
    }
    return {};
}

InterfaceAction ClassicInterface::clickEquipment(const CanvasTransform& transform,
                                                   InterfacePoint point, bool primary) {
    if (!equipmentAvailable() ||
        !transform.drawable(equipmentSlots_[WeaponSlotIndex].bounds).contains(point)) {
        return {};
    }
    const auto& stack = player_->combat->equipment[WeaponSlotIndex];
    if (!stack || stack->quantity == 0) {
        return {};
    }
    const UnequipIntent remove{EquipmentSlot::Weapon, player_->inventoryRevision,
                               player_->combat->equipmentRevision};
    if (primary) {
        return GameplayIntent{remove};
    }
    const auto id = stack->cacheItemId;
    const bool known = id && assets_.items.contains(*id);
    const std::string name = known ? displayItem(*id).name : "item";
    std::vector<MenuEntry> entries{
        {"Remove", GameplayIntent{remove}, name, ItemNameColor},
        {"Examine", ExamineSelection{examine(name, known ? displayItem(*id).description : std::string_view{})},
         name, ItemNameColor}
    };
    appendCancel(entries);
    openMenu(transform.drawableToCanvas(point), layout_.sidebar, std::move(entries));
    return {};
}

std::vector<MenuEntry> ClassicInterface::worldEntries(const WorldSelection& selection, bool running) const {
    std::vector<MenuEntry> entries;
    std::optional<MenuEntry> description;
    if (selection.target) {
        std::visit([&](const auto& target) {
            using Target = std::decay_t<decltype(target)>;
            if constexpr (std::is_same_v<Target, LocationTarget>) {
                const auto location = target.cacheDefinitionId
                    ? assets_.locations.find(*target.cacheDefinitionId) : std::nullopt;
                const std::string name = location ? location->name : "object";
                if (target.canChop) {
                    entries.push_back({"Chop down", GameplayIntent{ChopIntent{target.object}},
                                       name, LocationNameColor});
                }
                description = MenuEntry{"Examine", ExamineSelection{
                    examine(name, location ? location->description : std::string_view{})},
                    name, LocationNameColor};
            } else if constexpr (std::is_same_v<Target, RockTarget>) {
                const auto location = assets_.locations.find(target.cacheDefinitionId);
                const std::string name = location ? location->name : "Copper rock";
                if (player_ && player_->skilling) {
                    if (const auto mine = mineIntent(target, copperRocks_)) {
                        entries.push_back({"Mine", GameplayIntent{*mine}, name, LocationNameColor});
                    }
                }
                description = MenuEntry{"Examine", ExamineSelection{
                    examine(name, location ? location->description : std::string_view{})},
                    name, LocationNameColor};
            } else if constexpr (std::is_same_v<Target, PileTarget>) {
                const bool known = target.cacheItemId && assets_.items.contains(*target.cacheItemId);
                const std::string name = known ? displayItem(*target.cacheItemId).name : "item";
                entries.push_back({"Take", GameplayIntent{TakeIntent{target.id}}, name, ItemNameColor});
                description = MenuEntry{"Examine", ExamineSelection{
                    examine(name, known ? displayItem(*target.cacheItemId).description : std::string_view{})},
                    name, ItemNameColor};
            } else {
                const auto npc = assets_.npcs.find(target.cacheDefinitionId);
                const std::string name = npc ? npc->name : "NPC";
                const auto targetName = npc && npc->combatLevel
                    ? name + " (level-" + std::to_string(*npc->combatLevel) + ")" : name;
                entries.push_back({"Attack", GameplayIntent{AttackIntent{target.npc}}, targetName, Yellow});
                description = MenuEntry{"Examine", ExamineSelection{
                    examine(name, npc ? npc->description : std::string_view{})}, name, Yellow};
            }
        }, *selection.target);
    }
    if (selection.ground) {
        entries.push_back({"Walk here", WalkSelection{*selection.ground, running}});
    }
    if (description) {
        entries.push_back(std::move(*description));
    }
    return entries;
}

void ClassicInterface::appendCancel(std::vector<MenuEntry>& entries) const {
    if (player_ && player_->activeInteraction) {
        entries.push_back({"Cancel", GameplayIntent{CancelIntent{*player_->activeInteraction}}});
    } else {
        entries.push_back({"Cancel", std::monostate{}});
    }
}

void ClassicInterface::openMenu(InterfacePoint anchor, InterfaceRect clip, std::vector<MenuEntry> entries) {
    int width = native_.textWidth(NativeFace::Bold, "Choose Option");
    for (const auto& entry : entries) {
        const auto line = entry.target.empty() ? entry.label : entry.label + " " + entry.target;
        width = std::max(width, native_.textWidth(NativeFace::Bold, line));
    }
    menu_.open(anchor, clip, width, std::move(entries));
}

bool ClassicInterface::equipmentAvailable() const {
    return equipment_ && player_ && player_->combat.has_value();
}

void ClassicInterface::drawItem(CanvasRenderer& canvas, const InterfaceRect& slot,
                                const InventoryStack& stack) {
    GLuint texture = 0;
    const bool known = stack.cacheItemId && assets_.items.contains(*stack.cacheItemId);
    if (known) {
        const auto visual = icons_.visualItem(*stack.cacheItemId, stack.quantity);
        auto found = itemTextures_.find(visual);
        if (found == itemTextures_.end()) {
            GLuint uploaded = 0;
            try {
                uploaded = canvas.upload(icons_.render(visual));
            } catch (const std::exception& error) {
                std::cerr << "Inventory icon " << visual << ": " << error.what() << '\n';
            }
            found = itemTextures_.emplace(visual, uploaded).first;
        }
        texture = found->second;
    }
    if (texture != 0) {
        canvas.draw(slot, texture);
    } else {
        native_.text(canvas, NativeFace::Bold, slot.x + 13, slot.y + 10, "?", TextColor);
    }
    const auto* item = known ? &assets_.items.data(*stack.cacheItemId) : nullptr;
    if (stack.quantity != 1 || (item && (item->stackable || item->noteTemplateId))) {
        const int top = slot.y + 9 - native_.lineHeight(NativeFace::Small);
        native_.text(canvas, NativeFace::Small, slot.x, top, quantityText(stack.quantity),
                     Yellow, true);
    }
}

void ClassicInterface::drawInventory(CanvasRenderer& canvas) {
    if (!player_) {
        return;
    }
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        const auto& stack = player_->inventory[index];
        if (stack && stack->quantity != 0) {
            drawItem(canvas, slots_[index], *stack);
            if (selectedUse_ && selectedUse_->slot == index && isCurrent(*selectedUse_, player_)) {
                const auto& bounds = slots_[index];
                canvas.fill({bounds.x, bounds.y + bounds.height - 1, bounds.width, 1}, Yellow);
            }
        }
    }
}

void ClassicInterface::drawEquipment(CanvasRenderer& canvas) {
    if (!equipmentAvailable()) {
        return;
    }
    const auto& equipment = player_->combat->equipment;
    for (const auto& child : equipment_->root.children) {
        const auto& widget = child.data;
        const int x = layout_.sidebar.x + child.x;
        const int y = layout_.sidebar.y + child.y;
        if (widget.type == 5) {
            native_.widgetSprite(canvas, widget.sprite, x, y);
        }
    }
    for (std::size_t index = 0; index < equipmentSlots_.size(); ++index) {
        const auto& slot = equipmentSlots_[index];
        if (!slot.decoration) {
            continue;
        }
        if (const auto& stack = equipment[index]; stack && stack->quantity != 0) {
            drawItem(canvas, slot.bounds, *stack);
        } else {
            native_.widgetSprite(canvas, slot.decoration->sprite, slot.bounds.x, slot.bounds.y);
        }
    }
}

std::optional<ConfirmedSkillView> ClassicInterface::skill(int cacheSkill) const {
    if (!player_) {
        return std::nullopt;
    }
    if (cacheSkill == Woodcutting) {
        return ConfirmedSkillView{player_->woodcuttingLevel, player_->woodcuttingXpTenths};
    }
    if (player_->skilling) {
        if (cacheSkill == Mining) {
            return player_->skilling->mining;
        }
        if (cacheSkill == Firemaking) {
            return player_->skilling->firemaking;
        }
    }
    if (!player_->combat) {
        return std::nullopt;
    }
    switch (cacheSkill) {
        case Attack: return player_->combat->attack;
        case Strength: return player_->combat->strength;
        case Defence: return player_->combat->defence;
        case Hitpoints: return player_->combat->hitpoints;
    }
    return std::nullopt;
}

void ClassicInterface::drawSkillNode(CanvasRenderer& canvas, const eld::interface::WidgetNode& node,
                                     int parentX, int parentY, std::optional<std::uint16_t> hovered) {
    const auto& widget = node.data;
    if (widget.hidden && hovered != widget.id) {
        return;
    }
    const int x = parentX + node.x;
    const int y = parentY + node.y;
    if (widget.type == 5) {
        native_.widgetSprite(canvas, widget.sprite, x, y);
    } else if (widget.type == 3 && widget.width > 0 && widget.height > 0) {
        const auto alpha = widget.opacity == 0 ? 255u : 256u - widget.opacity;
        const auto color = (widget.color << 8) | alpha;
        if (widget.filled) {
            canvas.fill({x, y, widget.width, widget.height}, color);
        } else {
            canvas.fill({x, y, widget.width, 1}, color);
            canvas.fill({x, y + widget.height - 1, widget.width, 1}, color);
            canvas.fill({x, y + 1, 1, widget.height - 2}, color);
            canvas.fill({x + widget.width - 1, y + 1, 1, widget.height - 2}, color);
        }
    } else if (widget.type == 4) {
        auto text = widget.text;
        if (!widget.scripts.empty() && !widget.scripts.front().instructions.empty()) {
            const auto& script = widget.scripts.front().instructions;
            if (script.size() >= 3 && script[0] >= 1 && script[0] <= 3) {
                const auto view = skill(script[1]);
                if (script[0] == 3) {
                    text = view ? xpText(view->xpTenths) : "";
                } else if (view && script[0] == 1 && script[1] == Hitpoints) {
                    text = std::to_string(player_->combat->currentHealth);
                } else {
                    text = view ? std::to_string(view->level) : "-";
                }
            } else {
                text.clear();
            }
        }
        const auto label = std::ranges::find(SkillHovers, widget.id, &SkillHover::nextLevelLabel);
        if (label != SkillHovers.end()) {
            if (label->skill == Hitpoints && player_ && player_->combat) {
                const auto& combat = *player_->combat;
                text = "Health: " + std::to_string(combat.currentHealth) + "/" +
                    std::to_string(combat.maximumHealth);
            } else {
                text.clear();
            }
        }
        if (!text.empty()) {
            const auto face = static_cast<NativeFace>(std::min<std::uint8_t>(3, widget.fontId));
            const int drawX = widget.centeredText ? x + (widget.width - native_.textWidth(face, text)) / 2 : x;
            native_.text(canvas, face, drawX, y, text, widgetColor(widget.color), widget.textShadow);
        }
    }
    for (const auto& child : node.children) {
        drawSkillNode(canvas, child, x, y, hovered);
    }
}

void ClassicInterface::drawSkills(CanvasRenderer& canvas, const CanvasTransform& transform,
                                  InterfacePoint pointer) {
    const auto& root = skills_.root;
    std::optional<std::uint16_t> hovered;
    for (const auto& binding : SkillHovers) {
        if (!skill(binding.skill)) {
            continue;
        }
        const auto cell = std::ranges::find_if(root.children, [&binding](const auto& node) {
            return node.data.hoverId == binding.root;
        });
        if (cell != root.children.end() &&
            transform.drawable({layout_.sidebar.x + cell->x, layout_.sidebar.y + cell->y,
                                cell->data.width, cell->data.height}).contains(pointer)) {
            hovered = binding.root;
            break;
        }
    }
    drawSkillNode(canvas, root, layout_.sidebar.x, layout_.sidebar.y, hovered);
}

void ClassicInterface::drawMessages(CanvasRenderer& canvas) {
    const auto& chat = layout_.chat;
    // The bottom rule reserves the original composer line.
    const InterfaceRect history{chat.x, chat.y, chat.width - 17, 77};
    canvas.clip(history);
    int y = history.y + 70 - native_.lineHeight(NativeFace::Plain);
    for (auto message = messages_.rbegin(); message != messages_.rend() && y >= chat.y; ++message) {
        std::vector<std::string_view> lines;
        std::string_view remaining(*message);
        while (!remaining.empty()) {
            std::size_t count = remaining.size();
            while (count > 1 && native_.textWidth(NativeFace::Plain, remaining.substr(0, count)) > history.width - 8) {
                --count;
            }
            if (count < remaining.size()) {
                const auto space = remaining.rfind(' ', count);
                if (space != std::string_view::npos && space > 0) {
                    count = space;
                }
            }
            lines.push_back(remaining.substr(0, count));
            remaining.remove_prefix(count);
            if (remaining.starts_with(' ')) {
                remaining.remove_prefix(1);
            }
        }
        for (auto line = lines.rbegin(); line != lines.rend() && y >= chat.y; ++line, y -= 14) {
            native_.text(canvas, NativeFace::Plain, chat.x + 4, y, *line, Black);
        }
    }
    canvas.clearClip();
    if (tab_ == Tab::Inventory && selectedUse_ && isCurrent(*selectedUse_, player_)) {
        canvas.clip({chat.x, chat.y + 78, chat.width - 17, chat.height - 78});
        native_.text(canvas, NativeFace::Plain, chat.x + 4, chat.y + 80,
                     "Click the other item to use the tinderbox with the logs.", Black);
        canvas.clearClip();
    }
}

void ClassicInterface::drawChrome(CanvasRenderer& canvas) {
    canvas.fill({0, 0, ClassicLayout::Width, ClassicLayout::Height}, DarkStone);
    native_.sprite(canvas, "backtop1.dat", 0, 0, 0, RailTint);
    native_.sprite(canvas, "backleft1.dat", 0, 0, 4, RailTint);
    native_.sprite(canvas, "backleft2.dat", 0, 0, 357, RailTint);
    native_.sprite(canvas, "backright1.dat", 0, 722, 4, RailTint);
    native_.sprite(canvas, "backright2.dat", 0, 743, 205, RailTint);
    native_.sprite(canvas, "backvmid1.dat", 0, 516, 4, RailTint);
    native_.sprite(canvas, "backvmid2.dat", 0, 516, 205, RailTint);
    native_.sprite(canvas, "backvmid3.dat", 0, 496, 357, RailTint);
    native_.sprite(canvas, "backhmid2.dat", 0, 0, 338, RailTint);

    // The inscribed rail joins the viewport and the chat panel.
    canvas.fill({0, 338, 516, 2}, BrassEdge);
    canvas.fill({176, 338, 164, 15}, DarkStone);
    canvas.fill({176, 352, 164, 1}, BrassEdge);
    native_.text(canvas, NativeFace::Bold, 258 - native_.textWidth(NativeFace::Bold, "Eldoria") / 2,
                 339, "Eldoria", TextColor, true);
    canvas.fill({516, 4, 1, 334}, BrassEdge);

    native_.sprite(canvas, "chatback.dat", 0, layout_.chat.x, layout_.chat.y);
    native_.sprite(canvas, "backbase1.dat", 0, layout_.chatControls.x, layout_.chatControls.y, RailTint);
    struct ChatLabel {
        int center;
        int baseline;
        std::string_view label;
    };
    constexpr std::array<ChatLabel, 4> chatLabels{{
        {55, 28, "Public chat"}, {184, 28, "Private chat"},
        {324, 28, "Trade/compete"}, {458, 33, "Report abuse"}
    }};
    for (const auto& [center, baseline, label] : chatLabels) {
        const int x = layout_.chatControls.x + center - native_.textWidth(NativeFace::Plain, label) / 2;
        const int y = layout_.chatControls.y + baseline - native_.lineHeight(NativeFace::Plain);
        native_.text(canvas, NativeFace::Plain, x, y, label, 0xb4aa96ff, true);
    }
    native_.sprite(canvas, "invback.dat", 0, layout_.sidebar.x, layout_.sidebar.y);
    canvas.fill(layout_.minimap, DarkStone);
    canvas.draw(layout_.minimap, minimapTexture_);
    native_.sprite(canvas, "mapback.dat", 0, layout_.minimap.x, layout_.minimap.y);
    canvas.fill({layout_.chat.x + 1, layout_.chat.y + 77, layout_.chat.width - 2, 1}, 0x75654dff);

    constexpr InterfaceRect scrollTrack{480, 373, 16, 45};
    canvas.fill(scrollTrack, 0x23201bff);
    canvas.fill({scrollTrack.x + 1, scrollTrack.y + 1, 14, 43}, 0x4d4231ff);
    canvas.fill({scrollTrack.x + 2, scrollTrack.y + 2, 1, 41}, 0x72614aff);
    native_.sprite(canvas, "scrollbar.dat", 0, scrollTrack.x, scrollTrack.y - 16);
    native_.sprite(canvas, "scrollbar.dat", 1, scrollTrack.x, scrollTrack.y + scrollTrack.height);

    native_.sprite(canvas, "backhmid1.dat", 0, 516, 160, RailTint);
    native_.sprite(canvas, "backbase2.dat", 0, 496, 466, RailTint);
    if (tab_ == Tab::Skills) {
        native_.sprite(canvas, "redstone2.dat", 0, 570, 168);
    } else if (tab_ == Tab::Equipment) {
        native_.sprite(canvas, "redstone2.dat", 0, 669, 168, White, true);
    } else {
        native_.sprite(canvas, "redstone3.dat", 0, 626, 168);
    }

    constexpr std::array<InterfacePoint, 13> icons{{
        {545, 173}, {569, 171}, {598, 171}, {631, 172}, {669, 173}, {696, 171}, {724, 173},
        {570, 468}, {598, 469}, {633, 470}, {670, 468}, {697, 468}, {722, 468}
    }};
    for (std::uint16_t frame = 0; frame < icons.size(); ++frame) {
        const bool available = frame == 1 || frame == 3 || (frame == 4 && equipmentAvailable());
        native_.sprite(canvas, "sideicons.dat", frame, static_cast<int>(icons[frame].x),
                       static_cast<int>(icons[frame].y), available ? White : 0xb5b5aaff);
    }
}

void ClassicInterface::drawFrame(CanvasRenderer& canvas, const CanvasTransform& transform,
                                 InterfacePoint pointer, const eld::graphics::ClassicMinimapMap* map,
                                 std::optional<ClassicMinimapProjection> projection,
                                 std::optional<eld::world::TilePosition> walkingDestination) {
    if (minimap_.prepare(map, projection, transform.drawable(layout_.minimap), walkingDestination)) {
        if (minimapTexture_ == 0) {
            minimapTexture_ = canvas.upload(minimap_.image());
        } else {
            canvas.updatePixels(minimapTexture_, minimap_.image());
        }
    }
    drawChrome(canvas);
    canvas.clip(layout_.sidebar);
    switch (tab_) {
    case Tab::Inventory: drawInventory(canvas); break;
    case Tab::Equipment: drawEquipment(canvas); break;
    case Tab::Skills: drawSkills(canvas, transform, pointer); break;
    }
    canvas.clearClip();
    drawMessages(canvas);
}

void ClassicInterface::drawSkillingPreview(CanvasRenderer& canvas, const CanvasTransform& transform,
                                            InterfacePoint pointer, const SelectWorld& selectWorld) {
    if (!player_ || !player_->skilling || copperRocks_.empty()) {
        return;
    }
    const auto& box = PreviewCopperButton;
    const auto ready = copperRocks_.front().ready;
    canvas.fill(box, BrassEdge);
    canvas.fill({box.x + 1, box.y + 1, box.width - 2, box.height - 2}, DarkStone);
    native_.text(canvas, NativeFace::Bold, box.x + 8, box.y + 4,
                 ready ? "Mine Copper" : "Copper depleted", ready ? TextColor : RailTint);

    if (menu_.visible() || transform.drawable(box).contains(pointer)) {
        return;
    }
    const auto pixel = transform.viewportPixel(layout_.world, pointer);
    if (!pixel) {
        return;
    }
    const auto selection = selectWorld(*pixel);
    const auto* rock = selection.target ? std::get_if<RockTarget>(&*selection.target) : nullptr;
    if (!rock) {
        return;
    }

    const bool canMine = mineIntent(*rock, copperRocks_).has_value();
    if (rock->ready && !canMine) {
        return;
    }
    canvas.clip(layout_.world);
    native_.text(canvas, NativeFace::Bold, box.x + box.width + 8, box.y + 4,
                 canMine ? "Mine Copper rock" : "Copper rock depleted",
                 canMine ? Yellow : RailTint, true);
    canvas.clearClip();
}

void ClassicInterface::drawMenu(CanvasRenderer& canvas, const CanvasTransform& transform,
                                InterfacePoint pointer) {
    if (!menu_.visible()) {
        return;
    }
    const auto bounds = menu_.bounds();
    canvas.clip(bounds);
    canvas.fill(bounds, MenuStone);
    canvas.fill({bounds.x + 1, bounds.y + 1, bounds.width - 2, 16}, Black);
    canvas.fill({bounds.x + 1, bounds.y + ContextMenu::TitleHeight, bounds.width - 2, 1}, Black);
    canvas.fill({bounds.x + 1, bounds.y + bounds.height - 2, bounds.width - 2, 1}, Black);
    canvas.fill({bounds.x + 1, bounds.y + ContextMenu::TitleHeight + 1,
                 1, bounds.height - ContextMenu::TitleHeight - 3}, Black);
    canvas.fill({bounds.x + bounds.width - 2, bounds.y + ContextMenu::TitleHeight + 1,
                 1, bounds.height - ContextMenu::TitleHeight - 3}, Black);
    const int fontHeight = native_.lineHeight(NativeFace::Bold);
    native_.text(canvas, NativeFace::Bold, bounds.x + 3, bounds.y + 14 - fontHeight,
                 "Choose Option", MenuStone);
    for (std::size_t index = 0; index < menu_.entries().size(); ++index) {
        const auto row = menu_.row(index);
        const auto& entry = menu_.entries()[index];
        const int x = bounds.x + 3;
        const int y = row.y + 13 - fontHeight;
        const auto color = transform.drawable(row).contains(pointer) ? Yellow : White;
        native_.text(canvas, NativeFace::Bold, x, y, entry.label, color, true);
        if (!entry.target.empty()) {
            const int targetX = x + native_.textWidth(NativeFace::Bold, entry.label + " ");
            native_.text(canvas, NativeFace::Bold, targetX, y, entry.target, entry.targetColor, true);
        }
    }
    canvas.clearClip();
}

void ClassicInterface::drawHitsplats(CanvasRenderer& canvas, const CanvasTransform& transform,
                                     const DamageHitsplats::FindDrawableAnchor& findAnchor) {
    if (hitsplats_.empty()) {
        return;
    }
    const auto numbers = hitsplats_.present(DamageHitsplats::Clock::now(), transform, layout_.world,
                                           findAnchor);
    if (numbers.empty()) {
        return;
    }
    canvas.clip(layout_.world);
    for (const auto& number : numbers) {
        const auto text = std::to_string(number.damage);
        const int x = static_cast<int>(number.point.x) - native_.textWidth(NativeFace::Bold, text) / 2;
        const int y = static_cast<int>(number.point.y) - native_.lineHeight(NativeFace::Bold);
        native_.text(canvas, NativeFace::Bold, x, y, text, Yellow, true);
    }
    canvas.clearClip();
}

void ClassicInterface::drawCross(CanvasRenderer& canvas, int x, int y, std::uint16_t frame) {
    canvas.clip(layout_.world);
    native_.sprite(canvas, "cross.dat", frame, x - 8, y - 8);
    canvas.clearClip();
}

} // namespace eld::client
