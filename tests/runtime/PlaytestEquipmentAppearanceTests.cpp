#include <catch2/catch_test_macros.hpp>
#include <fstream>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "assets/model/ModelStore.h"
#include "graphics/animation/ModelAnimator.h"
#include "graphics/appearance/ItemAppearanceBuilder.h"

TEST_CASE("Inventory and worn meshes remain distinct while the held part follows hand transforms",
          "[playtest][equipment]") {
    using namespace eld;
    using archive::hashName;
    test::CacheFixture fixture;
    const auto cache = fixture.cache();
    REQUIRE(std::ofstream(fixture.root() / ".asset-pipeline-copy"));
    auto configs = cache.open(cache::IndexId::Config);
    constexpr auto raw = binary::CompressionType::None;
    for (int i = 0; i < 5; ++i) REQUIRE(configs.create({{0}, raw}) == i);
    const archive::ArchiveWriter metadata{{{hashName("model_version"), {}}, {hashName("model_crc"), {}},
                                           {hashName("model_index"), {}}}};
    REQUIRE(configs.create({metadata.serialize(), raw}) == 5);
    REQUIRE(configs.create({archive::ArchiveWriter{}.serialize(), raw}) == 6);

    assets::model::Model body;
    body.vertices = {{-2,2,8,0}, {2,2,8,0}, {0,-2,8,0}};
    body.faces = {{.a=0, .b=1, .c=2, .color=410}};
    assets::model::Model part;
    part.vertices = {{-12,8,9,4}, {12,8,9,4}, {0,-8,9,4}};
    part.faces = {{.a=0, .b=1, .c=2, .color=410}};
    assets::model::ModelStore models(cache);
    item::ItemDefinition weapon;
    weapon.inventoryModelId = models.create(body);
    weapon.maleModelIds[0] = models.create(part);
    weapon.maleModelOffset = -3;
    weapon.recolors = {{410,745}};

    const graphics::ItemAppearanceBuilder builder;
    const auto icon = builder.buildInventory(weapon, models);
    REQUIRE(icon);
    CHECK(icon->vertices == body.vertices);
    CHECK(icon->faces.at(0).color == 745);
    const auto armed = builder.attachWornMale(body, weapon, models);
    REQUIRE(armed);
    REQUIRE(armed->vertices.size() == 6);
    CHECK(armed->vertices.at(3).y == 5);
    CHECK(armed->vertices.at(3).skin == 4);
    CHECK(armed->faces.at(0).color == 410);
    CHECK(armed->faces.at(1).color == 745);

    const assets::animation::Skeleton skeleton{{{assets::animation::TransformType::Translate, {4}}}};
    const auto pose = graphics::ModelAnimator{}.apply(*armed, {0,1,{{0,7,0,0}}}, skeleton.slots);
    CHECK(pose.stats.translatedVertices == 3);
    CHECK(pose.mesh.vertices.at(0) == body.vertices.at(0));
    CHECK(pose.mesh.vertices.at(3).x == -5);
    weapon.maleModelIds[1] = 300;
    CHECK_FALSE(builder.attachWornMale(body, weapon, models));
}
