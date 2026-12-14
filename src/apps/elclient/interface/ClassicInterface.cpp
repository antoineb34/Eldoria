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
constexpr std::uint16_t WoodcuttingHover = 4142;
constexpr std::uint16_t WoodcuttingNextLevelLabel = 4145;
constexpr int WoodcuttingSkill = 8;
constexpr int SlotSize = 32;

constexpr std::uint32_t FrameColor = 0x332e25ff;
constexpr std::uint32_t PanelColor = 0x24251fff;
constexpr std::uint32_t BrassColor = 0x8d7851ff;
constexpr std::uint32_t TextColor = 0xe8dcbcff;
constexpr std::uint32_t AccentColor = 0xffdb69ff;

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
    : assets_(assets), native_(assets.fonts, assets.sprites),
      icons_(assets.items, assets.models, textures, textureManager),
      skills_(assets.widgets.resource(SkillsRoot)) {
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
    if (lastTick_ && update.tick <= *lastTick_) {
        return;
    }
    const auto previous = player_;
    lastTick_ = update.tick;
    player_ = update.player;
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
}

void ClassicInterface::reset() {
    closeMenu();
    player_.reset();
    lastTick_.reset();
}

InterfaceAction ClassicInterface::click(const CanvasTransform& transform, InterfacePoint point,
                                         bool primary, bool running, const SelectWorld& selectWorld) {
    if (auto consumed = menu_.click(transform, point, primary)) {
        if (const auto* intent = std::get_if<GameplayIntent>(&*consumed)) {
            if (const auto* drop = std::get_if<DropIntent>(intent); drop && !isCurrent(*drop, player_)) {
                message("Your inventory has changed.");
                return {};
            }
        }
        return std::move(*consumed);
    }
    if (primary && transform.drawable(layout_.inventoryTab).contains(point)) {
        tab_ = Tab::Inventory;
        return {};
    }
    if (primary && transform.drawable(layout_.skillsTab).contains(point)) {
        tab_ = Tab::Skills;
        return {};
    }
    if (transform.drawable(layout_.sidebar).contains(point)) {
        if (!primary && tab_ == Tab::Inventory) {
            openInventoryMenu(transform, point);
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

void ClassicInterface::openInventoryMenu(const CanvasTransform& transform, InterfacePoint point) {
    if (!player_) {
        return;
    }
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        if (!transform.drawable(slots_[index]).contains(point)) {
            continue;
        }
        const auto& stack = player_->inventory[index];
        if (!stack || stack->quantity == 0) {
            return;
        }
        std::vector<MenuEntry> entries;
        const auto id = stack->cacheItemId;
        const bool known = id && assets_.items.contains(*id);
        const std::string name = known ? displayItem(*id).name : "item";
        entries.push_back({"Drop " + name, GameplayIntent{DropIntent{
            static_cast<std::uint8_t>(index), player_->inventoryRevision, stack->quantity}}});
        entries.push_back({"Examine " + name, ExamineSelection{
            examine(name, known ? displayItem(*id).description : std::string_view{})}});
        appendCancel(entries);
        openMenu(transform.drawableToCanvas(point), layout_.sidebar, std::move(entries));
        return;
    }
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
                    entries.push_back({"Chop down " + name, GameplayIntent{ChopIntent{target.object}}});
                }
                description = MenuEntry{"Examine " + name, ExamineSelection{
                    examine(name, location ? location->description : std::string_view{})}};
            } else {
                const bool known = target.cacheItemId && assets_.items.contains(*target.cacheItemId);
                const std::string name = known ? displayItem(*target.cacheItemId).name : "item";
                entries.push_back({"Take " + name, GameplayIntent{TakeIntent{target.id}}});
                description = MenuEntry{"Examine " + name, ExamineSelection{
                    examine(name, known ? displayItem(*target.cacheItemId).description : std::string_view{})}};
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
        width = std::max(width, native_.textWidth(NativeFace::Bold, entry.label));
    }
    menu_.open(anchor, clip, width, std::move(entries));
}

void ClassicInterface::drawInventory(CanvasRenderer& canvas) {
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        const auto& slot = slots_[index];
        canvas.fill(slot, 0x353228ff);
        canvas.fill({slot.x + 1, slot.y + 1, slot.width - 2, slot.height - 2}, 0x302d24ff);
        if (!player_) {
            continue;
        }
        const auto& stack = player_->inventory[index];
        if (!stack || stack->quantity == 0) {
            continue;
        }

        GLuint texture = 0;
        const bool known = stack->cacheItemId && assets_.items.contains(*stack->cacheItemId);
        if (known) {
            const auto visual = icons_.visualItem(*stack->cacheItemId, stack->quantity);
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
        const auto* item = known ? &assets_.items.data(*stack->cacheItemId) : nullptr;
        if (stack->quantity != 1 || (item && (item->stackable || item->noteTemplateId))) {
            native_.text(canvas, NativeFace::Small, slot.x, slot.y, quantityText(stack->quantity),
                         0xffff00ff, true);
        }
    }
}

void ClassicInterface::drawSkillNode(CanvasRenderer& canvas, const eld::interface::WidgetNode& node,
                                     int parentX, int parentY, bool woodcuttingHovered) {
    const auto& widget = node.data;
    if (widget.hidden && !(woodcuttingHovered && widget.id == WoodcuttingHover)) {
        return;
    }
    const int x = parentX + node.x;
    const int y = parentY + node.y;
    if (widget.type == 5) {
        native_.widgetSprite(canvas, widget.sprite, x, y);
    } else if (widget.type == 3 && widget.filled) {
        canvas.fill({x, y, widget.width, widget.height}, widgetColor(widget.color));
    } else if (widget.type == 4) {
        auto text = widget.text;
        if (!widget.scripts.empty() && !widget.scripts.front().instructions.empty()) {
            const auto& script = widget.scripts.front().instructions;
            const auto opcode = script.front();
            if (script.size() >= 3 && (opcode == 1 || opcode == 2)) {
                text = player_ && script[1] == WoodcuttingSkill ? std::to_string(player_->woodcuttingLevel) : "-";
            } else if (script.size() >= 3 && opcode == 3 && script[1] == WoodcuttingSkill && player_) {
                text = xpText(player_->woodcuttingXpTenths);
            } else {
                text.clear();
            }
        }
        if (!text.empty() && widget.id != WoodcuttingNextLevelLabel) {
            const auto face = static_cast<NativeFace>(std::min<std::uint8_t>(3, widget.fontId));
            const int drawX = widget.centeredText ? x + (widget.width - native_.textWidth(face, text)) / 2 : x;
            native_.text(canvas, face, drawX, y, text, widgetColor(widget.color), widget.textShadow);
        }
    }
    for (const auto& child : node.children) {
        drawSkillNode(canvas, child, x, y, woodcuttingHovered);
    }
}

void ClassicInterface::drawSkills(CanvasRenderer& canvas, const CanvasTransform& transform,
                                  InterfacePoint pointer) {
    const auto& root = skills_.root;
    const auto hover = std::ranges::find_if(root.children, [](const auto& node) {
        return node.data.hoverId == WoodcuttingHover;
    });
    const bool hovered = player_ && hover != root.children.end() &&
        transform.drawable({layout_.sidebar.x + hover->x, layout_.sidebar.y + hover->y,
                            hover->data.width, hover->data.height}).contains(pointer);
    drawSkillNode(canvas, root, layout_.sidebar.x, layout_.sidebar.y, hovered);
    if (player_ && !hovered) {
        native_.text(canvas, NativeFace::Plain, layout_.sidebar.x + 8, layout_.sidebar.y + 235,
                     "Woodcutting XP: " + xpText(player_->woodcuttingXpTenths), TextColor, true);
    }
}

void ClassicInterface::drawMessages(CanvasRenderer& canvas) {
    const auto& chat = layout_.chat;
    canvas.clip(chat);
    int y = chat.y + chat.height - 15;
    for (auto message = messages_.rbegin(); message != messages_.rend() && y >= chat.y; ++message) {
        std::vector<std::string_view> lines;
        std::string_view remaining(*message);
        while (!remaining.empty()) {
            std::size_t count = remaining.size();
            while (count > 1 && native_.textWidth(NativeFace::Plain, remaining.substr(0, count)) > chat.width - 12) {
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
            native_.text(canvas, NativeFace::Plain, chat.x + 6, y, *line, 0x242118ff);
        }
    }
    canvas.clearClip();
}

void ClassicInterface::drawFrame(CanvasRenderer& canvas, const CanvasTransform& transform,
                                 InterfacePoint pointer) {
    canvas.fill({0, 0, ClassicLayout::Width, ClassicLayout::Height}, FrameColor);
    canvas.fill(layout_.chat, 0xc6b799ff);
    canvas.fill(layout_.chatControls, PanelColor);
    canvas.fill(layout_.sidebar, PanelColor);
    canvas.fill(layout_.minimap, PanelColor);
    native_.sprite(canvas, "mapback.dat", 0, layout_.minimap.x, layout_.minimap.y);
    native_.text(canvas, NativeFace::Bold, 527, 474, "Eldoria", TextColor);

    const auto drawTab = [&](InterfaceRect bounds, Tab tab, std::uint16_t frame) {
        const auto color = tab_ == tab ? BrassColor : PanelColor;
        canvas.fill(bounds, color);
        canvas.fill({bounds.x + 2, bounds.y + 2, bounds.width - 4, bounds.height - 4}, PanelColor);
        native_.sprite(canvas, "sideicons.dat", frame, bounds.x + (bounds.width - 30) / 2, bounds.y + 3);
    };
    drawTab(layout_.skillsTab, Tab::Skills, 1);
    drawTab(layout_.inventoryTab, Tab::Inventory, 3);

    canvas.clip(layout_.sidebar);
    if (tab_ == Tab::Inventory) {
        drawInventory(canvas);
    } else {
        drawSkills(canvas, transform, pointer);
    }
    canvas.clearClip();
    drawMessages(canvas);
}

void ClassicInterface::drawMenu(CanvasRenderer& canvas, const CanvasTransform& transform,
                                InterfacePoint pointer) {
    if (!menu_.visible()) {
        return;
    }
    const auto bounds = menu_.bounds();
    canvas.clip(bounds);
    canvas.fill(bounds, BrassColor);
    canvas.fill({bounds.x + 1, bounds.y + 1, bounds.width - 2, bounds.height - 2}, PanelColor);
    canvas.fill({bounds.x + 2, bounds.y + 2, bounds.width - 4, ContextMenu::TitleHeight - 3}, FrameColor);
    native_.text(canvas, NativeFace::Bold, bounds.x + 5, bounds.y + 3, "Choose Option", TextColor);
    for (std::size_t index = 0; index < menu_.entries().size(); ++index) {
        const auto row = menu_.row(index);
        const bool hovered = transform.drawable(row).contains(pointer);
        if (hovered) {
            canvas.fill(row, FrameColor);
        }
        native_.text(canvas, NativeFace::Bold, row.x + 3, row.y + 1, menu_.entries()[index].label,
                     hovered ? AccentColor : TextColor);
    }
    canvas.clearClip();
}

void ClassicInterface::drawCross(CanvasRenderer& canvas, int x, int y, std::uint16_t frame) {
    canvas.clip(layout_.world);
    native_.sprite(canvas, "cross.dat", frame, x - 8, y - 8);
    canvas.clearClip();
}

} // namespace eld::client
