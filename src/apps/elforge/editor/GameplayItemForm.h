#pragma once

#include <cstdint>
#include <nlohmann/json.hpp>

namespace eld::elforge {

// One Inspector edit may change a rule, its presentation, a weapon and the
// starting inventory. Keep the two Forge commands in one profile revision.
struct GameplayItemForm {
    using Json = nlohmann::json;
    Json item, starter;
    std::uint64_t revision = 0;

    static Json create(std::uint32_t id, std::uint16_t native, bool groundModel) {
        return {{"type","item.upsert"}, {"rule",{{"id",id},{"stack_limit",1}}},
                {"appearance",{{"id",id},{"native",native},{"ground_model",groundModel}}}};
    }

    bool dirty() const { return item != savedItem_ || starter != savedStarter_; }
    bool stale(std::uint64_t current) const { return revision != current; }

    void reset(const Json& rule, const Json& visual, const Json& rules, const Json& appearance,
               std::uint64_t current) {
        const auto id = rule.at("id").get<std::uint32_t>();
        item = {{"type","item.upsert"},{"rule",rule},{"appearance",visual}};
        // Secondary attack sequences live on item bindings. The original
        // weapon keeps its existing profile-wide melee binding.
        item.at("appearance").erase("attack");
        if (rules.contains("equipment")) for (const auto& row : rules.at("equipment")) {
            if (row.at("item") != id) continue;
            auto& equipment = item["equipment"] = row;
            equipment.erase("item");
            const auto& melee = appearance.at("melee");
            equipment["attack"] = melee.at("weapon") == id ? melee.at("attack") : visual.at("attack");
            break;
        }
        std::int64_t quantity = 0;
        if (rules.contains("starting_items")) for (const auto& row : rules.at("starting_items"))
            if (row.at("item") == id) quantity += row.at("quantity").get<std::int64_t>();
        starter = {{"type","starter.set"},{"item",id},{"quantity",quantity}};
        revision = current;
        heldWeapon_ = nullptr;
        accepted();
    }

    void refresh(const Json& rule, const Json& visual, const Json& rules, const Json& appearance,
                 std::uint64_t current) {
        if (!dirty() && (item.is_null() || stale(current))) reset(rule,visual,rules,appearance,current);
    }

    void setWeapon(bool enabled, std::uint16_t defaultAttack) {
        if (enabled == item.contains("equipment")) return;
        if (!enabled) {
            heldWeapon_ = item.at("equipment");
            item.erase("equipment");
        } else if (!heldWeapon_.is_null()) {
            item["equipment"] = heldWeapon_;
        } else {
            item["equipment"] = {{"required_attack",1},{"stab_attack",0},{"melee_strength",0},
                                 {"crush_defence",0},{"attack_ticks",4},{"attack",defaultAttack}};
        }
    }

    Json commands() const {
        auto commands = Json::array();
        if (item != savedItem_) commands.push_back(item);
        if (starter != savedStarter_) commands.push_back(starter);
        return commands;
    }

    void accepted() {
        savedItem_ = item;
        savedStarter_ = starter;
    }

private:
    Json savedItem_, savedStarter_, heldWeapon_;
};

}
