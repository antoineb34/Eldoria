#pragma once

#include "appearance/ComponentFit.h"
#include "assets/model/ModelStore.h"
#include "command/RecipeJson.h"
#include "definition/item/ItemStore.h"
#include "model/ModelTarget.h"

namespace eld::forge::live {

// Resolve both inputs from one committed view. A normal native model copy
// keeps this draft independent of subsequent changes to either asset.
inline nlohmann::json heldWeaponRecipe(const cache::Cache& cache, const nlohmann::json& args) {
    recipe::keys(args, {"family", "held_from", "reference_item", "gender", "scale_percent", "project_revision"});
    if (!args.contains("reference_item")) recipe::bad("Supply reference_item for a held weapon");
    const auto source = recipe::number<assets::model::ModelId>(args.at("held_from"));
    const auto reference = recipe::number<std::uint16_t>(args.at("reference_item"));
    const auto gender = args.value("gender", "male");
    if (gender != "male" && gender != "female") recipe::bad("Choose gender=male or gender=female");
    const auto percent = args.contains("scale_percent") ? recipe::number<unsigned>(args.at("scale_percent")) : 100u;
    const auto item = item::ItemStore(cache).find(reference);
    if (!item || (item->wearPosition && *item->wearPosition != item::ItemWearPosition::RightHand))
        throw ForgeError(ErrorKind::Target, "Choose a committed right-hand weapon as reference_item");
    const auto& ids = gender == "male" ? item->maleModelIds : item->femaleModelIds;
    const auto offset = gender == "male" ? item->maleModelOffset : item->femaleModelOffset;
    if (!ids[0] || ids[1] || ids[2])
        throw ForgeError(ErrorKind::Target, "Choose a reference weapon with one worn model for this gender");

    const assets::model::ModelStore models(cache);
    const auto donor = models.find(source), worn = models.find(*ids[0]);
    if (!donor || !worn)
        throw ForgeError(ErrorKind::Target, "Both donor and reference weapon models must be committed");
    try {
        const auto fitted = graphics::fitRigidWeapon(*donor, *worn, offset, percent);
        return {{"target", {{"type","new_model"}, {"source_native",nativeModelHex(fitted)}}},
                {"commands", nlohmann::json::array()}};
    } catch (const std::invalid_argument& e) {
        throw ForgeError(ErrorKind::Target, e.what());
    }
}

}
