#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Assets.h"
#include "relationship/AssetRelationships.h"

namespace {

using namespace eld::asset;

using K = AssetKind;
using R = ReferenceRole;
using S = ReferenceStatus;

std::set<std::uint16_t> targets(
    const AssetRelationshipsResult& result,
    K kind,
    R role) {

    std::set<std::uint16_t> ids;

    for (const auto& reference : result.references) {
        if (reference.target.kind == kind &&
            reference.role == role)
            ids.insert(reference.target.id);
    }

    return ids;
}

bool hasReference(
    const AssetRelationshipsResult& result,
    AssetIdentity target,
    R role) {

    return std::ranges::any_of(
        result.references,
        [&](const auto& reference) {
            return reference.target == target &&
                   reference.role == role;
        });
}

}

TEST_CASE("Asset relationships preserve typed identities",
          "[asset-relationships]") {

    const AssetIdentity model{K::Model,7};
    const AssetIdentity npc{K::Npc,7};
    const AssetIdentity frame{K::Frame,7};
    const AssetIdentity set{K::FrameSet,7};
    const AssetIdentity skeleton{K::Skeleton,7};

    const std::set<AssetIdentity> identities{
        model,npc,frame,set,skeleton
    };

    CHECK(identities.size() == 5);

    CHECK(category(K::Npc) == AssetCategory::GameAsset);
    CHECK(category(K::Model) == AssetCategory::Primitive);
    CHECK(category(K::Floor) == AssetCategory::GameData);

    CHECK((AssetIdentity{K::Sprite,7} !=
           AssetIdentity{K::TitleSprite,7}));
}

TEST_CASE("Asset relationships agree with native NPC definitions",
          "[asset-relationships][cache-fixture]") {

    const auto* path = std::getenv("ELDORIA_ASSET_TEST_CACHE");

    if (!path || !*path)
        SKIP("Native review cache required");

    const Assets assets(path);
    const AssetRelationships relationships(assets);

    std::size_t checked = 0;

    for (const auto id : assets.npcs.listIds()) {
        CAPTURE(id);

        const auto definition = assets.npcs.read(id);
        const auto result = relationships.direct({K::Npc,id});

        REQUIRE(result.status == S::Resolved);

        std::set<std::uint16_t> expected(
            definition->modelIds.begin(),
            definition->modelIds.end());

        CHECK(targets(result,K::Model,R::BodyModel) == expected);

        std::size_t bodyCount = 0;

        for (const auto& reference : result.references) {
            CHECK((reference.source == AssetIdentity{K::Npc,id}));
            CHECK(reference.origin == ReferenceOrigin::Native);
            CHECK(reference.status == S::Unchecked);

            if (reference.role == R::BodyModel) {
                REQUIRE(reference.ordinal);
                REQUIRE(*reference.ordinal <
                        definition->modelIds.size());

                CHECK(reference.target.id ==
                      definition->modelIds[*reference.ordinal]);

                ++bodyCount;
            }
        }

        CHECK(bodyCount == definition->modelIds.size());

        if (definition->idleAnimationId)
            CHECK(hasReference(result,
                {K::Sequence,*definition->idleAnimationId},
                R::IdleAnimation));

        if (definition->walkAnimationId)
            CHECK(hasReference(result,
                {K::Sequence,*definition->walkAnimationId},
                R::WalkAnimation));

        ++checked;
    }

    CHECK(checked > 0);
}

TEST_CASE("Asset relationships preserve frame ownership",
          "[asset-relationships][cache-fixture]") {

    const auto* path = std::getenv("ELDORIA_ASSET_TEST_CACHE");

    if (!path || !*path)
        SKIP("Native review cache required");

    const Assets assets(path);
    const AssetRelationships relationships(assets);

    std::size_t checked = 0;

    for (const auto id : assets.frames.listIds()) {
        CAPTURE(id);

        const auto set = assets.frames.read(id);

        const auto result =
            relationships.direct({K::FrameSet,id});

        REQUIRE(result.status == S::Resolved);
        CHECK(result.complete);

        CHECK(hasReference(result,
            {K::Skeleton,id},R::EmbeddedSkeleton));

        CHECK(result.references.size() ==
              set->frames.size()+1);

        for (const auto& frame : set->frames) {
            CHECK(hasReference(result,
                {K::Frame,frame.id},R::ContainedFrame));

            CHECK(assets.frames.owningFrameSet(frame.id) == id);

            const auto owned =
                relationships.direct({K::Frame,frame.id});

            REQUIRE(owned.status == S::Resolved);

            CHECK(hasReference(owned,
                {K::FrameSet,id},R::OwningFrameSet));

            CHECK(hasReference(owned,
                {K::Skeleton,id},R::EmbeddedSkeleton));

            ++checked;
        }
    }

    CHECK(checked > 0);
}

TEST_CASE("Asset relationships normalize native region floor IDs",
          "[asset-relationships][cache-fixture]") {

    const auto* path = std::getenv("ELDORIA_ASSET_TEST_CACHE");

    if (!path || !*path)
        SKIP("Native review cache required");

    const Assets assets(path);
    const AssetRelationships relationships(assets);

    const std::uint16_t id = 13108;

    const auto region = assets.regions.read(id);
    const auto result = relationships.direct({K::Region,id});

    REQUIRE(result.status == S::Resolved);

    std::set<std::uint16_t> locations;
    std::set<std::uint16_t> underlays;
    std::set<std::uint16_t> overlays;

    for (const auto& location : region->locations)
        locations.insert(location.definitionId);

    for (const auto& tile : region->tiles) {
        if (tile.underlay)
            underlays.insert(tile.underlay-1);

        if (tile.overlay)
            overlays.insert(tile.overlay-1);
    }

    CHECK(targets(result,K::Location,R::RegionLocation) ==
          locations);

    CHECK(targets(result,K::Floor,R::UnderlayFloor) ==
          underlays);

    CHECK(targets(result,K::Floor,R::OverlayFloor) ==
          overlays);

    CHECK(result.references.size() ==
          locations.size()+underlays.size()+overlays.size());
}

TEST_CASE("Asset relationships preserve model texture references",
          "[asset-relationships][cache-fixture]") {

    const auto* path = std::getenv("ELDORIA_ASSET_TEST_CACHE");

    if (!path || !*path)
        SKIP("Native review cache required");

    const Assets assets(path);
    const AssetRelationships relationships(assets);

    std::size_t textured = 0;

    for (const auto id : assets.models.listIds()) {
        CAPTURE(id);

        const auto model = assets.models.read(id);
        const auto result = relationships.direct({K::Model,id});

        REQUIRE(result.status == S::Resolved);

        std::set<std::uint16_t> expected;

        for (const auto& face : model->faces) {
            if (face.textureId)
                expected.insert(*face.textureId);
        }

        CHECK(targets(result,K::Texture,R::Texture) == expected);
        CHECK(result.references.size() == expected.size());

        if (!expected.empty())
            ++textured;
    }

    CHECK(textured > 0);
}

TEST_CASE("Asset relationships distinguish missing and invalid targets",
          "[asset-relationships][cache-fixture]") {

    const auto* path = std::getenv("ELDORIA_ASSET_TEST_CACHE");

    if (!path || !*path)
        SKIP("Native review cache required");

    const Assets assets(path);
    const AssetRelationships relationships(assets);

    const auto ids = assets.npcs.listIds();

    REQUIRE(ids.size() < 65536);

    std::uint32_t missing = 0;

    const std::set<std::uint16_t> existing(
        ids.begin(),ids.end());

    while (missing < 65536 &&
           existing.contains(static_cast<std::uint16_t>(missing)))
        ++missing;

    REQUIRE(missing < 65536);

    const AssetIdentity absent{
        K::Npc,static_cast<std::uint16_t>(missing)
    };

    CHECK(relationships.resolve(absent) == S::Missing);

    const auto result = relationships.direct(absent);

    CHECK(result.status == S::Missing);
    CHECK(result.references.empty());
    CHECK_FALSE(result.complete);

    std::string diagnostic;

    CHECK(relationships.resolve(
        {K::InvalidAppearanceSlot,12},
        &diagnostic) == S::Invalid);

    CHECK_FALSE(diagnostic.empty());

    const auto spot = relationships.direct(
        {K::SpotAnimation,0},true);

    REQUIRE(spot.status == S::Resolved);
    REQUIRE_FALSE(spot.references.empty());

    for (const auto& reference : spot.references)
        CHECK(reference.status == S::Resolved);
}
