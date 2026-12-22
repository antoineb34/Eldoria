#include "editor/GameplayNpcForm.h"
#include <stdexcept>

using namespace eld::elforge;
using Json=nlohmann::json;
static void require(bool result) {
    if (!result) throw std::runtime_error("Gameplay Inspector form regression");
}
int main() {
    GameplayNpcForm form;
    Json rule={{"id",2},{"health",50},{"loot",{{"item",6},{"quantity",1}}}};
    Json appearance={{"id",2},{"native",2266},{"attack",2197}};
    form.refresh(rule,appearance,4);
    require(!form.dirty() && !form.stale(4));
    form.rule["health"]=60;
    require(form.dirty() && form.command().at("rule").at("health")==60);
    require(form.command().at("appearance")==appearance);
    auto remote=rule; remote["health"]=70;
    form.refresh(remote,appearance,5);
    require(form.stale(5) && form.rule.at("health")==60 && form.revision==4);
    form.reset(remote,appearance,5);
    require(!form.dirty() && form.rule.at("health")==70);
    form.appearance.erase("attack");
    require(form.dirty());
    require(!form.command().at("appearance").contains("attack"));
    form.accepted();
    require(!form.dirty());
    form.refresh(remote,form.appearance,6);
    require(!form.stale(6));
    GameplayConfirmation confirmation{"eldoria/melee/","commit",6,0};
    require(confirmation.matches("eldoria/melee/","commit",6));
    require(!confirmation.matches("eldoria/oakwatch/","commit",6));
    require(!confirmation.matches("eldoria/melee/","commit",7));
    require(!confirmation.matches("eldoria/melee/","revert",6));
    GameplayConfirmation removal{"eldoria/melee/2266","remove",6,2};
    require(!removal.matches("eldoria/melee/2266","remove",6,3));
}
