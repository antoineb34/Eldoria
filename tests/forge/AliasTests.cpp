#include "inspection/AssetAliases.h"

#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>

#include <catch2/catch_test_macros.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "explorer/catalog/AssetCatalog.h"
#include "session/Validation.h"

namespace {
using namespace eld;
using namespace eld::forge;
namespace fs = std::filesystem;
constexpr auto Model = "index/1/file/7";
constexpr auto Npc = "index/0/archive/2/definitions/npc/12";

TEST_CASE("Native identity keys resolve the alias used by the browser", "[unit][specialists][aliases]") {
    test::CacheFixture source;
    const auto cache = source.cache();
    auto index = cache.open(cache::IndexId::Config);
    const archive::ArchiveWriter title{{
        {archive::hashName("index.dat"),{1}}, {archive::hashName("p11_full.dat"),{2}},
        {archive::hashName("title.dat"),{3}}
    }};
    constexpr auto raw = binary::CompressionType::None;
    REQUIRE(index.create({{0},raw}) == 0);
    REQUIRE(index.create({title.serialize(),raw}) == 1);
    CHECK(assetCatalogKey(cache,"title_background",0) == "index/0/archive/1/file/2");
    CHECK(assetCatalogKey(cache,"font",1) == "index/0/archive/1/file/1");
    CHECK(assetCatalogKey(cache,"title_sprite",4) == "index/0/archive/1/sprite/4");
    CHECK(assetCatalogKey(cache,"media_sprite",3) == "index/0/archive/4/sprite/3");
    CHECK(assetCatalogKey(cache,"widget",2) == "index/0/archive/3/interfaces/2");
    CHECK(assetCatalogKey(cache,"texture",0) == "index/0/archive/6/texture/0");
    CHECK(assetCatalogKey(cache,"model",7) == Model);
    CHECK(assetCatalogKey(cache,"frame_set",8) == "index/2/file/8");
    CHECK(assetCatalogKey(cache,"midi",9) == "index/3/midi/9");
    CHECK(assetCatalogKey(cache,"region",20560) == "index/4/region/20560");
    for (const auto& [family,prefix] : std::map<std::string,std::string>{
            {"floor","flo"}, {"location","loc"}, {"item","obj"}, {"identity_kit","idk"},
            {"message","mes"}, {"message_animation","mesanim"}, {"npc","npc"}, {"parameter","param"},
            {"sequence","seq"}, {"spot_animation","spotanim"}, {"varbit","varbit"}, {"varp","varp"}})
        CHECK(assetCatalogKey(cache,family,12) == "index/0/archive/2/definitions/" + prefix + "/12");
}

TEST_CASE("Quoted aliases retain the cache sibling path and refresh across open clients", "[unit][specialists][aliases]") {
    test::TemporaryDirectory dir;
    const auto cache = dir.path() / "source";
    fs::create_directory(cache);
    const auto catalog = AssetAliases::pathFor(cache);
    REQUIRE(catalog == dir.path() / "source.asset-catalog.txt");
    CHECK(AssetAliases::pathFor(cache / "") == catalog);
    fs::create_directory_symlink(cache,dir.path() / "mirror");
    CHECK(AssetAliases::pathFor(dir.path() / "mirror") == dir.path() / "mirror.asset-catalog.txt");

    const std::string legacy = "Dragon's \"tip\" \\ forêt";
    std::ofstream(catalog) << std::quoted(Model) << ' ' << std::quoted(legacy) << '\n';
    elforge::AssetCatalog editor;
    AssetAliases agent;
    editor.open(catalog);
    agent.open(catalog);
    CHECK(agent.alias(Model) == legacy);
    REQUIRE(agent.rename(Model,"Codex",legacy));
    REQUIRE(editor.rename(Npc,"Sentinel",""));
    CHECK(editor.alias(Model) == "Codex");
    agent.open(catalog);
    CHECK(agent.alias(Npc) == "Sentinel");
    CHECK_FALSE(agent.rename(Model,"Codex"));
    CHECK(agent.rename(Model,"", "Codex"));
    editor.open(catalog);
    CHECK(editor.alias(Model).empty());
    CHECK(editor.alias(Npc) == "Sentinel");
    CHECK(AssetAliases::normalize("Sentinel") == "sentinel");
    fs::remove(catalog);
    editor.open(catalog);
    CHECK(editor.entries().empty());
    CHECK(fs::is_empty(cache));
}

TEST_CASE("Concurrent alias edits merge independent keys and reject a stale clear", "[unit][specialists][aliases]") {
    test::TemporaryDirectory dir;
    const auto path = dir.path() / "source.asset-catalog.txt";
    AssetAliases reader;
    reader.open(path);
    REQUIRE(reader.rename(Model,"old"));
    auto save = [&](const char* name) {
        AssetAliases writer;
        writer.open(path);
        writer.rename(std::string("index/1/file/")+name,name);
        try {
            return writer.rename(Model,name,"old");
        } catch (const ForgeError& error) {
            if (error.kind() != ErrorKind::Conflict) throw;
            return false;
        }
    };
    auto first = std::async(std::launch::async,save,"42");
    auto second = std::async(std::launch::async,save,"43");
    const bool won = first.get();
    CHECK(won != second.get());
    CHECK_THROWS_AS(reader.rename(Model,"","old"),ForgeError);
    CHECK(reader.alias(Model) == (won ? "42" : "43"));
    CHECK(reader.alias("index/1/file/42") == "42");
    CHECK(reader.alias("index/1/file/43") == "43");
    CHECK(reader.entries().size() == 3);
}

TEST_CASE("Alias errors preserve the catalog and refuse truncated or redirected input", "[unit][specialists][aliases]") {
    test::TemporaryDirectory dir;
    const auto path = dir.path() / "source.asset-catalog.txt";
    AssetAliases catalog;
    catalog.open(path);
    CHECK_THROWS_AS(catalog.rename("","ignored"),ForgeError);
    CHECK_THROWS_AS(catalog.rename(Model,"first\nsecond"),ForgeError);
    CHECK_THROWS_AS(catalog.rename(Model,std::string(256,'x')),ForgeError);
    CHECK_THROWS_AS(catalog.rename(Model,"\xff"),ForgeError);
    CHECK_FALSE(fs::exists(path));
    REQUIRE(catalog.rename(Model,std::string(255,'x')));
    const std::string malformed = "\"index/1/file/7\" \"missing close";
    std::ofstream(path) << malformed;
    CHECK_THROWS_AS(catalog.rename(Npc,"Shadow"),ForgeError);
    CHECK(fs::file_size(path) == malformed.size());
    const auto other = dir.path() / "other";
    fs::rename(path,other);
    fs::create_symlink(other,path);
    CHECK_THROWS_AS(catalog.rename(Npc,"Shadow"),ForgeError);
    CHECK(fs::is_symlink(path));
    CHECK(fs::file_size(other) == malformed.size());
}
} // namespace
