#include <array>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <string_view>
#include <type_traits>
#include <variant>

#include "Client.h"
#include "network/ClientSession.h"

namespace {

using namespace eld::client;

ConfirmedPlayerView inventoryFixture() {
    constexpr std::array samples{
        InventoryStack{1351, 1},       // Bronze axe
        InventoryStack{1511, 1},       // Logs
        InventoryStack{1521, 1},       // Oak logs
        InventoryStack{1519, 1},       // Willow logs
        InventoryStack{590, 1},        // Tinderbox
        InventoryStack{946, 1},        // Knife
        InventoryStack{380, 48},       // Noted lobster
        InventoryStack{1353, 1},       // Steel axe
        InventoryStack{995, 1},        // Single coin
        InventoryStack{995, 9847},     // Decimal quantity
        InventoryStack{995, 120000},   // K suffix
        InventoryStack{995, 12000000}, // M suffix
        InventoryStack{556, 240},      // Air runes
        InventoryStack{554, 158000},   // Fire runes
        InventoryStack{561, 6200},     // Nature runes
    };

    ConfirmedPlayerView view;
    view.inventoryRevision = 0x1'0000'0001;
    for (std::size_t slot = 0; slot < samples.size(); ++slot) {
        view.inventory[slot] = samples[slot];
    }
    view.woodcuttingLevel = 15;
    view.woodcuttingXpTenths = 27389;
    return view;
}

ConfirmedCombatView combatFixture() {
    ConfirmedCombatView combat;
    combat.equipmentRevision = 0x1'0000'0002;
    combat.equipment[static_cast<std::size_t>(EquipmentSlot::Weapon)] = InventoryStack{1277, 1};
    combat.currentHealth = 7;
    combat.maximumHealth = 10;
    combat.attack = {.level = 1, .xpTenths = 120};
    combat.hitpoints = {.level = 10, .xpTenths = 11579};
    return combat;
}

std::optional<WorldTarget> reviewTree(const WorldScene&, const eld::render::RenderScene& scene,
                                      const eld::world::TerrainOrigin&, InterfacePoint pixel) {
    // A scripted hotspot at the foreground riverside tree in the arrival view.
    // The production Graphics adapter supplies the real target during integration.
    const float x = pixel.x * 512 / scene.camera.viewportWidth;
    const float y = pixel.y * 334 / scene.camera.viewportHeight;
    if (x >= 321 && x < 375 && y >= 145 && y < 212) {
        return LocationTarget{{7, 0x1'0000'0002}, 1278, true};
    }
    return std::nullopt;
}

bool logIntent(const GameplayIntent& intent) {
    std::visit([](const auto& request) {
        using Intent = std::decay_t<decltype(request)>;
        if constexpr (std::is_same_v<Intent, ChopIntent>) {
            std::cout << "Fixture chop object " << request.object.id << '\n';
        } else if constexpr (std::is_same_v<Intent, DropIntent>) {
            std::cout << "Fixture drop " << request.quantity << " from slot "
                      << static_cast<int>(request.slot) << '\n';
        } else if constexpr (std::is_same_v<Intent, TakeIntent>) {
            std::cout << "Fixture take pile " << request.pileId << '\n';
        } else if constexpr (std::is_same_v<Intent, CancelIntent>) {
            std::cout << "Fixture cancel action " << request.initiatingSequence << '\n';
        } else {
            std::cout << "Combat actions require a live melee session.\n";
        }
    }, intent);
    return true;
}

} // namespace

int main() {
    try {
        std::cout << "Eldoria interface review fixture. Offline world, scripted target and sample player state.\n";
        ClientSession session;
        Client client(session, false, "Eldoria Interface Review Fixture", {reviewTree, logIntent});
        auto view = inventoryFixture();
        if (const auto* fixture = std::getenv("ELDORIA_INTERFACE_FIXTURE");
            fixture && std::string_view{fixture} == "melee") {
            std::cout << "Equipment and combat values come from the melee presentation fixture.\n";
            view.combat = combatFixture();
            client.applyGameplayUpdate({1, view, {}});
            return client.run();
        }
        client.applyGameplayUpdate({1, view, {}});
        ++view.inventoryRevision;
        view.woodcuttingLevel = 16;
        view.woodcuttingXpTenths += 250;
        client.applyGameplayUpdate({2, view, {GameplayOutcome::Completed}});
        client.applyGameplayUpdate({3, view, {GameplayOutcome::TargetUnavailable}});
        return client.run();
    } catch (const std::exception& e) {
        std::cerr << "Interface review fixture failed: " << e.what() << '\n';
        return 1;
    }
}
