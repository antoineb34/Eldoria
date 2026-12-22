#include "editor/GameplayItemForm.h"
#include <stdexcept>

using namespace eld::elforge;
using Json = nlohmann::json;

static void require(bool result) {
    if (!result) throw std::runtime_error("Gameplay item Inspector form regression");
}

int main() {
    GameplayItemForm form;
    const auto add = GameplayItemForm::create(7, 8100, true);
    const auto& rule = add.at("rule");
    const auto& visual = add.at("appearance");
    require(rule.at("id") == 7 && visual.at("native") == 8100 && visual.at("ground_model") == true);

    const Json appearance = {{"melee",{{"weapon",5},{"attack",386}}}};
    Json rules = {{"starting_items",Json::array({Json{{"item",1},{"quantity",1}},
        Json{{"item",7},{"quantity",1}},Json{{"item",7},{"quantity",2}}})}};
    form.refresh(rule,visual,rules,appearance,2);
    require(!form.dirty() && form.commands().empty() && form.starter.at("quantity") == 3);
    form.starter["quantity"] = 0;
    const Json clear = {{"type","starter.set"},{"item",7},{"quantity",0}};
    require(form.commands() == Json::array({clear}));

    form.setWeapon(true,386);
    form.item["equipment"]["attack"] = 401;
    form.item["equipment"]["melee_strength"] = 18;
    form.setWeapon(false,386);
    require(form.commands() == Json::array({clear}));
    form.setWeapon(true,386);
    const auto commands = form.commands();
    require(commands.size() == 2 && commands[1] == clear);
    require(commands[0].at("equipment").at("attack") == 401);
    require(commands[0].at("equipment").at("melee_strength") == 18);
    require(!commands[0].at("appearance").contains("attack"));

    auto remote = visual;
    remote["attack"] = 422;
    auto equipment = commands[0].at("equipment");
    equipment.erase("attack");
    equipment["item"] = 7;
    rules["equipment"] = Json::array({equipment});
    form.refresh(rule,remote,rules,appearance,3);
    require(form.stale(3) && form.commands() == commands);
    form.reset(rule,remote,rules,appearance,3);
    require(!form.dirty() && !form.stale(3));
    require(form.item.at("equipment").at("attack") == 422);
    require(!form.item.at("equipment").contains("item"));
    form.setWeapon(false,386);
    require(form.commands().size() == 1 && !form.commands()[0].contains("equipment"));
    require(!form.commands()[0].at("appearance").contains("attack"));
    form.accepted();
    require(!form.dirty());

    rules["equipment"][0]["item"] = 5;
    form.reset(Json{{"id",5}}, Json{{"id",5},{"native",1277}}, rules, appearance, 4);
    require(form.item.at("equipment").at("attack") == 386);
    require(form.starter.at("quantity") == 0);
    form.reset(Json{{"id",1}}, Json{{"id",1},{"native",1351},{"woodcutting_tool",true}},
               rules, appearance, 5);
    form.item["appearance"]["ground_model"] = true;
    form.item["appearance"]["native"] = 8001;
    require(form.commands()[0].at("appearance").at("woodcutting_tool") == true);
    require(form.commands()[0].at("appearance").at("native") == 8001);
    require(form.commands()[0].at("rule").at("id") == 1);
    form.refresh(Json{{"id",1}}, Json{{"id",1},{"native",1351}}, rules, appearance, 6);
    require(form.stale(6) && form.item.at("appearance").at("native") == 8001);
}
