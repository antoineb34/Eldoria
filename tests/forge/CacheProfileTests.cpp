#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>

#include "../support/CacheFixture.h"
#include "cache/LayoutProbe.h"
#include "cache/NativeLayout.h"
#include "inspection/CacheProfile.h"
#include "publication/CacheFingerprint.h"

namespace {
using namespace eld;
namespace fs = std::filesystem;

TEST_CASE("The native manifest preserves existing cache identities and excludes project sidecars",
          "[cache-profile][forge]") {
    const test::CacheFixture fixture;
    const auto& root = fixture.root();
    const auto source = fixture.cache();
    const auto empty = forge::cacheFingerprint(root);
    CHECK(empty == "5155c464cf562a2cfb8d5f77fe198011934143e3be13aa2ebfa68c9cd3f2130b");
    const auto layout = cache::probeLayout(root);
    REQUIRE(layout.compatible());
    REQUIRE(layout.files.size() == cache::NativeLayout::files.size());
    REQUIRE(source.list().size() == cache::NativeLayout::indexes.size());
    for (std::size_t i = 0; i < layout.files.size(); ++i) {
        CHECK(layout.files[i].name == cache::NativeLayout::files[i]);
        CHECK(layout.files[i].bytes == 0);
        if (i) CHECK(source.list()[i-1].path == root / layout.files[i].name);
    }

    const auto model = source.open(cache::IndexId::Models);
    REQUIRE(source.open(cache::IndexId::Models).create({{1,2,3},binary::CompressionType::None}) == 0);
    const auto snapshot = forge::cacheFingerprint(root);
    CHECK(snapshot != empty);
    std::ofstream(root / ".asset-pipeline-copy") << "fixture";
    std::ofstream(root / "main_file_cache.idx1.bak") << "old";
    CHECK(forge::cacheFingerprint(root) == snapshot);

    const test::TemporaryDirectory copy("eldoria-native-manifest");
    cache::NativeLayout::copyFiles(root,copy.path());
    CHECK(forge::cacheFingerprint(copy.path()) == snapshot);
    CHECK_FALSE(fs::exists(copy.path() / ".asset-pipeline-copy"));
    CHECK_FALSE(fs::exists(copy.path() / "main_file_cache.idx1.bak"));
    CHECK_THROWS(cache::NativeLayout::copyFiles(root,copy.path()));
    CHECK(model.get(0).storedBytes() == cache::Cache(copy.path()).open(cache::IndexId::Models).get(0).storedBytes());
}

TEST_CASE("An unexpected layout cannot be copied, staged or written through a stale store",
          "[cache-profile][forge]") {
    const test::CacheFixture fixture;
    const auto& root = fixture.root();
    std::ofstream(root / ".asset-pipeline-copy") << "fixture";
    auto source = fixture.cache();
    auto models = source.open(cache::IndexId::Models);
    const cache::FileData payload{{1,2,3},binary::CompressionType::None};
    REQUIRE(models.create(payload) == 0);
    const auto model = models.get(0);
    const auto snapshot = forge::cacheFingerprint(root);
    for (const auto name : {"main_file_cache.idx5","main_file_cache.dat2","main_file_cache.idx00"}) {
        CAPTURE(name);
        std::ofstream(root / name) << "unexpected";
        CHECK_FALSE(cache::probeLayout(root).compatible());
        CHECK_THROWS(fixture.cache());
        CHECK_THROWS(forge::cacheFingerprint(root));
        CHECK_THROWS(models.create(payload));
        CHECK_THROWS(models.update(0,payload));
        CHECK_THROWS(models.replace(model,payload));
        bool edited = false;
        CHECK_THROWS(source.editStaged([&](const auto&) { edited = true; },[](const auto&) {}));
        CHECK_FALSE(edited);
        const test::TemporaryDirectory copy("eldoria-native-refuse");
        CHECK_THROWS(cache::NativeLayout::copyFiles(root,copy.path()));
        CHECK(fs::is_empty(copy.path()));
        REQUIRE(fs::remove(root / name));
        CHECK(forge::cacheFingerprint(root) == snapshot);
    }
#ifdef __linux__
    // Discovering another index during candidate validation must stop the exchange.
    const auto extra = root / "main_file_cache.idx5";
    CHECK_THROWS(source.editStaged([](const auto& working) {
        working.open(cache::IndexId::Models).update(0,{{9,8,7},binary::CompressionType::None});
    },[&](const auto&) { std::ofstream(extra) << "new"; }));
    REQUIRE(fs::remove(extra));
    CHECK(forge::cacheFingerprint(root) == snapshot);
#endif
}

TEST_CASE("A profile describes storage without certifying a revision or decoding records",
          "[cache-profile][forge]") {
    const test::CacheFixture fixture;
    const auto& root = fixture.root();
    REQUIRE(fixture.cache().open(cache::IndexId::Models).create({{9},binary::CompressionType::None}) == 0);
    const auto quick = forge::inspectCacheProfile(root,false);
    CHECK(quick.at("profile") == "317");
    CHECK(quick.at("layout") == "dat");
    CHECK(quick.at("revision").is_null());
    CHECK(quick.at("game").is_null());
    CHECK(quick.at("integrity").is_null());
    CHECK(quick.at("source_snapshot").is_null());
    const auto full = forge::inspectCacheProfile(root,true);
    CHECK(full.at("ok") == true);
    CHECK(full.at("source_snapshot") == forge::cacheFingerprint(root));
    CHECK(full.at("capabilities") == quick.at("capabilities"));
    CHECK(full.at("integrity").at("totals").at("files") == 1);
    CHECK(full.at("integrity").at("indexes").size() == 5);

    fs::resize_file(fixture.dataPath(), 0);
    CHECK(forge::inspectCacheProfile(root,false).at("status") == "compatible");
    const auto bad = forge::inspectCacheProfile(root,true);
    CHECK(bad.at("ok") == false);
    CHECK(bad.at("status") == "corrupt");
    CHECK(bad.at("profile").is_null());
    CHECK(bad.at("capabilities").empty());
    const auto& issue = bad.at("integrity").at("issues").at(0);
    CHECK(issue.at("index") == 1);
    CHECK(issue.at("file") == 0);
    CHECK(issue.at("sector") == 1);
}

} // namespace
