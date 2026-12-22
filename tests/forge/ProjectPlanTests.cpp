#include <fstream>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "image/ImageSession.h"
#include "publication/CacheFingerprint.h"
#include "publication/PublicationPlan.h"

namespace {

using namespace eld::forge;
using Json = nlohmann::json;

void initializeArchives(const eld::test::CacheFixture& fixture) {
    const auto cache = fixture.cache();
    const auto empty = eld::archive::ArchiveWriter({{eld::archive::hashName("index.dat"), {0}}}).serialize();
    auto config = cache.open(eld::cache::IndexId::Config);
    for (int id = 0; id <= 6; ++id)
        REQUIRE(config.create({empty, eld::binary::CompressionType::None}) == id);
    REQUIRE(std::ofstream(fixture.root() / ".asset-pipeline-copy"));
}

Json plan(Json steps) {
    return {{"format", "eldoria.forge.publication"}, {"version", 2}, {"steps", std::move(steps)}};
}

Json step(std::string name, unsigned commit, Json target, Json commands = Json::array()) {
    return {{"name", std::move(name)}, {"commit", commit},
        {"recipe", {{"format", "eldoria.forge"}, {"version", 1}, {"target", std::move(target)},
                    {"commands", std::move(commands)}}}};
}

Json newTexture(std::string name, unsigned commit) {
    return step(std::move(name), commit, {{"type", "new"}, {"width", 2}, {"height", 2},
        {"fill", {255, 0, 0, 255}}, {"destination", {{"type", "texture"}}}});
}

Json recolor(unsigned commit) {
    return step("paint", commit, {{"type", "texture"}, {"id", {{"kind", "texture"}, {"ref", "base"}}}},
        {{{"type", "fill"}, {"selection", "all"}, {"colour", {0, 255, 0, 255}}}});
}

}

TEST_CASE("Project plans require unambiguous commit boundaries and retain legacy rules", "[forge][project-commit]") {
    const auto valid = plan({newTexture("base", 1), newTexture("other", 1), recolor(2)});
    CHECK_NOTHROW(PublicationPlan::readSelfContained(valid.dump()));
    for (auto invalid : {Json(0), Json(-1), Json(2), Json(1.0), Json("1"), Json(nullptr)}) {
        auto input = valid;
        input.at("steps")[0]["commit"] = invalid;
        CHECK_THROWS_AS(PublicationPlan::read(input.dump()), ForgeError);
    }
    auto invalid = valid;
    invalid["steps"][2]["commit"] = 3;
    CHECK_THROWS_AS(PublicationPlan::read(invalid.dump()), ForgeError);
    invalid["steps"][1]["commit"] = 2;
    invalid["steps"][2]["commit"] = 1;
    CHECK_THROWS_AS(PublicationPlan::read(invalid.dump()), ForgeError);
    invalid = valid;
    invalid["steps"][2]["name"] = "base";
    CHECK_THROWS_AS(PublicationPlan::read(invalid.dump()), ForgeError);
    auto legacy = valid;
    legacy["version"] = 1;
    CHECK_THROWS_AS(PublicationPlan::read(legacy.dump()), ForgeError);
    for (auto& item : legacy["steps"]) item.erase("commit");
    const eld::test::CacheFixture fixture;
    initializeArchives(fixture);
    const auto source = cacheFingerprint(fixture.root());
    auto oldPlan = PublicationPlan::read(legacy.dump());
    CHECK_THROWS_AS(oldPlan.publish(fixture.cache()), ForgeError);
    legacy["steps"].erase(2);
    CHECK(PublicationPlan::read(legacy.dump()).validate(fixture.cache()) == source);
    legacy["version"] = 2;
    CHECK_THROWS_AS(PublicationPlan::read(legacy.dump()), ForgeError);
    CHECK(cacheFingerprint(fixture.root()) == source);
}

TEST_CASE("Later commits resolve earlier native IDs and publish the reviewed bytes atomically",
          "[forge][project-commit]") {
    const eld::test::CacheFixture fixture;
    initializeArchives(fixture);
    const auto source = cacheFingerprint(fixture.root());
    const auto prefix = plan({newTexture("base", 1), newTexture("other", 1)});
    const auto prefixPlan = PublicationPlan::readSelfContained(prefix.dump());
    const auto first = prefixPlan.inspect(fixture.cache(), [&](const auto& cold, const auto&) {
        CHECK(ImageSession(cold, TextureTarget{0}).sample({0, 0}) == eld::graphics::Rgba{255, 0, 0, 255});
    });
    const auto sameGroup = plan({newTexture("base", 1), recolor(1)});
    CHECK_THROWS_AS(PublicationPlan::read(sameGroup.dump()).publish(fixture.cache()), ForgeError);
    auto full = prefix;
    full["steps"].push_back(recolor(2));
    auto failed = full;
    failed["steps"][2]["expect_id"] = 9;
    CHECK_THROWS_AS(PublicationPlan::read(failed.dump()).publish(fixture.cache()), ForgeError);
    const auto publish = PublicationPlan::readSelfContained(full.dump());
    // Break the disposable candidate after encoding to prove a failed
    // independent cold reopen cannot alter the previous cache.
    bool reachedCold = false;
    CHECK_THROWS(publish.inspect(fixture.cache(), [&](const auto& cold, const auto&) {
        reachedCold = true;
        const auto directory = cold.list().front().path.parent_path();
        if (directory == fixture.root()) throw std::logic_error("Expected a disposable candidate");
        std::filesystem::remove(directory / "main_file_cache.dat");
        (void)ImageSession(eld::cache::Cache(directory),TextureTarget{0}).sample({0,0});
    }, source));
    CHECK(reachedCold);
    CHECK(cacheFingerprint(fixture.root()) == source);
    const auto reviewed = publish.inspect(fixture.cache(), [](const auto& cold, const auto& result) {
        REQUIRE(result.assets.size() == 3);
        CHECK(std::get<TextureTarget>(result.assets[2].identity).id == 0);
        CHECK(ImageSession(cold, TextureTarget{0}).sample({0, 0}) == eld::graphics::Rgba{0, 255, 0, 255});
        CHECK(ImageSession(cold, TextureTarget{1}).sample({0, 0}) == eld::graphics::Rgba{255, 0, 0, 255});
    }, source);
    CHECK_THROWS_AS(publish.publish(fixture.cache(), source, first.publishedSnapshot), ForgeError);
    CHECK(cacheFingerprint(fixture.root()) == source);
    const auto receipt = publish.publish(fixture.cache(), source, reviewed.publishedSnapshot);
    CHECK(receipt.publishedSnapshot == reviewed.publishedSnapshot);
    CHECK(cacheFingerprint(fixture.root()) == receipt.publishedSnapshot);
}

TEST_CASE("A project commit can update sibling sprite frames but rejects overlapping frame writes",
          "[forge][project-commit]") {
    const eld::test::CacheFixture fixture;
    initializeArchives(fixture);
    const auto source = cacheFingerprint(fixture.root());
    const auto sprite = step("icon", 1, {{"type", "new"}, {"width", 2}, {"height", 2},
        {"fill", {255, 0, 0, 255}}, {"destination", {{"type", "sprite"}, {"archive", "media"}, {"name", "icon.dat"}}}},
        {{{"type", "duplicate_frame"}}});
    const auto paintFrame = [](const char* name, unsigned frame, Json colour) {
        return step(name, 2, {{"type", "sprite"}, {"archive", "media"}, {"frame", frame},
            {"member", {{"kind", "sprite"}, {"ref", "icon"}}}},
            {{{"type", "fill"}, {"selection", "all"}, {"colour", std::move(colour)}}});
    };
    const auto first = paintFrame("first", 0, {0, 255, 0, 255});
    const auto second = paintFrame("second", 1, {0, 0, 255, 255});
    const auto both = plan({sprite, first, second});
    const auto inspect = PublicationPlan::readSelfContained(both.dump());
    inspect.inspect(fixture.cache(), [](const auto& cold, const auto& result) {
        const auto a = std::get<SpriteTarget>(result.assets.at(1).identity);
        const auto b = std::get<SpriteTarget>(result.assets.at(2).identity);
        CHECK(a.member == b.member);
        CHECK(ImageSession(cold, a).sample({0, 0}) == eld::graphics::Rgba{0, 255, 0, 255});
        CHECK(ImageSession(cold, b).sample({0, 0}) == eld::graphics::Rgba{0, 0, 255, 255});
    });
    auto overlap = both;
    overlap["steps"][2]["recipe"]["target"]["frame"] = 0;
    CHECK_THROWS_AS(PublicationPlan::read(overlap.dump()).publish(fixture.cache()), ForgeError);
    overlap["steps"][1]["recipe"]["commands"].push_back({{"type", "duplicate_frame"}});
    overlap["steps"][2]["recipe"]["target"]["frame"] = 2;
    CHECK_THROWS_AS(PublicationPlan::read(overlap.dump()).publish(fixture.cache()), ForgeError);
    CHECK(cacheFingerprint(fixture.root()) == source);
}

TEST_CASE("Publication bounds individual groups without capping project history", "[forge][project-commit]") {
    Json steps = Json::array();
    for (unsigned i = 1; i <= 132; ++i)
        steps.push_back(newTexture("paper-" + std::to_string(i), i));
    CHECK_NOTHROW(PublicationPlan::readSelfContained(plan(steps).dump()));
    for (auto& item : steps) item["commit"] = 1;
    CHECK_THROWS_AS(PublicationPlan::read(plan(steps).dump()), ForgeError);
    for (auto& item : steps) item.erase("commit");
    auto legacy = plan(steps);
    legacy["version"] = 1;
    CHECK_THROWS_AS(PublicationPlan::read(legacy.dump()), ForgeError);
}

TEST_CASE("Incremental staging resolves prior links, rejects stale heads and preserves release bytes",
          "[forge][project-commit]") {
    const eld::test::CacheFixture fixture;
    initializeArchives(fixture);
    const auto source = cacheFingerprint(fixture.root());
    const auto full = PublicationPlan::readSelfContained(plan({newTexture("base", 1), recolor(2)}).dump());
    const auto expected = full.inspect(fixture.cache(), {}, source);
    const auto first = PublicationPlan::readSelfContained(plan({newTexture("base", 1)}).dump());
    const auto next = PublicationPlan::readSelfContained(plan({recolor(1)}).dump());
    const auto head = first.publish(fixture.cache(), source);
    CHECK_THROWS_AS(first.appendCommit(fixture.cache(), head.publishedSnapshot, head.assets), ForgeError);
    CHECK_THROWS_AS(full.appendCommit(fixture.cache(), head.publishedSnapshot, head.assets), ForgeError);
    CHECK_THROWS_AS(next.appendCommit(fixture.cache(), source, head.assets), ForgeError);
    CHECK_THROWS_AS(next.appendCommit(fixture.cache(), head.publishedSnapshot, {}), ForgeError);
    CHECK(cacheFingerprint(fixture.root()) == head.publishedSnapshot);
    const auto actual = next.appendCommit(fixture.cache(), head.publishedSnapshot, head.assets);
    CHECK(actual.publishedSnapshot == expected.publishedSnapshot);
    REQUIRE(actual.assets.size() == 2);
    CHECK(std::get<TextureTarget>(actual.assets.back().identity).id == 0);
}
