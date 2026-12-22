#include "explorer/ExplorerPreferences.h"
#include "play/PlaytestRequest.h"
#include "editor/DocumentPresentation.h"
#include "explorer/raw/BinaryLayoutDiff.h"
#include "authoring/transform/TransformGesture.h"
#include "authoring/transform/NpcScaleGesture.h"

#include <sstream>
#include <stdexcept>
#include <limits>

using namespace eld::elforge;

static void require(bool passed) {
    if (!passed) throw std::runtime_error("Editor foundation regression");
}

int main() {
    using eld::world::TilePosition;
    const TilePosition mapTile{5188, 5170, 2}, customTile{4000, 4001, 1};
    require(choosePlaytestSpawn({}, {}, mapTile, true) == mapTile);
    require(choosePlaytestSpawn({}, customTile, mapTile, true) == customTile);
    require(choosePlaytestSpawn(mapTile, customTile, {}, true) == mapTile);
    require(!choosePlaytestSpawn({}, {}, mapTile, false));
    bool missingTile = false;
    try { (void)choosePlaytestSpawn({}, {}, {}, true); }
    catch (const std::runtime_error&) { missingTile = true; }
    require(missingTile);

    const CacheSelection native{.type=CacheTreeNodeType::Npc,.key="npc/9"};
    const CacheSelection model{.type=CacheTreeNodeType::Model,.key="forge/shared-model/test"};
    const CacheSelection region{.type=CacheTreeNodeType::MapRegion,.key="region/1"};
    require(documentPresentation(native,false,false)==DocumentPresentation::Native);
    require(documentPresentation(native,true,false)==DocumentPresentation::ModelDraft);
    require(documentPresentation(model,false,false)==DocumentPresentation::ModelDraft);
    require(documentPresentation(region,false,false)==DocumentPresentation::Native);
    require(documentPresentation(region,false,true)==DocumentPresentation::WorldRegion);
    require(documentPresentation(region,true,true)==DocumentPresentation::ModelDraft);
    require(documentPresentation(native,false,true)==DocumentPresentation::Native);

    ExplorerPreferences preferences;
    preferences.navigation = 330.f;
    preferences.showInspector = false;
    preferences.sections = 5;
    preferences.vertices = true;
    std::stringstream data;
    preferences.write(data);
    ExplorerPreferences recovered;
    require(recovered.read(data));
    require(recovered.navigation == 330.f && !recovered.showInspector &&
        recovered.sections == 5 && recovered.vertices);
    std::stringstream invalid("explorer-v1 1 2 3 0");
    require(!recovered.read(invalid) && recovered.navigation == 330.f);
    std::stringstream legacy("0.2 0.2 0.3 1 1");
    require(!recovered.read(legacy));

    using eld::binary::BinaryLayout;
    const std::vector<std::uint8_t> a{2,65,0,97,0,128,0};
    const std::vector<std::uint8_t> b{2,65,66,0,97,0,128,98,0,160,0};
    BinaryLayout left, right;
    left.opcode(2,"name",0,3);
    left.opcode(97,"scale",3,6);
    left.opcode(0,"end",6,7);
    right.opcode(2,"name",0,4);
    right.opcode(97,"scale",4,7);
    right.opcode(98,"height",7,10);
    right.opcode(0,"end",10,11);
    const auto diff = compareBinaryLayouts(a,left,b,right);
    require(diff.comparable);
    require(diff.original == std::vector<bool>({true,true,true,false,false,false,false}));
    require(diff.draft == std::vector<bool>({true,true,true,true,false,false,false,true,true,true,false}));
    require(!compareBinaryLayouts(a,BinaryLayout{},b,right).comparable);
    const auto unchanged = compareBinaryLayouts(a,left,a,left);
    require(unchanged.original == std::vector<bool>(a.size(),false));

    using namespace transformGesture;
    require(scaleFactor(0.f) == 1.f);
    require(scaleFactor(0.f,true) == 1.f);
    require(scaleFactor(-10000.f,true) > 0.f);
    require(scaleFactor(std::numeric_limits<float>::quiet_NaN()) == 1.f);
    require(translation(5.f,2.f,true) == 8.f);
    require(translation(-5.f,2.f,false) == -10.f);
    require(rotation(22.f,true) == 15.f);
    require(rotation(-23.f,true) == -30.f);
    const auto factor = scaleFactor(std::log(2.f)/.012f);
    auto appearance = scaleNpcAppearance({128,192},false,factor);
    appearance = scaleNpcAppearance(appearance,true,factor);
    require(appearance == NpcScaleValues{256,384});
}
