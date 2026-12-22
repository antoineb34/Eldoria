#include <algorithm>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "inspection/AssetInspection.h"
#include "inspection/WidgetDump.h"
#include "live/ProjectInspection.h"
#include "publication/CacheFingerprint.h"
#include "session/Validation.h"
#include "widget/WidgetStore.h"

namespace {

using namespace eld;
using namespace eld::forge;
using binary::CompressionType;
using Bytes = std::vector<std::uint8_t>;
using nlohmann::json;

json project(const cache::Cache& cache, const json& arguments, std::string_view query = "asset") {
    return live::inspectProjectAssets(cache,{{"query",query},{"arguments",arguments}});
}

void makeFonts(const cache::Cache& cache) {
    Bytes index(5);
    for (int i = 0; i < 256; ++i) {
        const Bytes glyph = i == 65 ? Bytes{0,1,0,2,0,2,1} : Bytes{0,0,0,0,0,0,0};
        index.insert(index.end(),glyph.begin(),glyph.end());
    }
    // The two real font files are members 1 and 3, not client font slots.
    const archive::ArchiveWriter title{{
        {archive::hashName("index.dat"),index},
        {archive::hashName("b12_full.dat"),{0,0,1,0,1,0}},
        {archive::hashName("logo.dat"),{0}},
        {archive::hashName("p11_full.dat"),{0,0,0,1,0,1}}
    }};
    auto config = cache.open(cache::IndexId::Config);
    REQUIRE(config.create({{0},CompressionType::None}) == 0);
    REQUIRE(config.create({title.serialize(archive::ArchiveCompression::None),CompressionType::None}) == 1);
}

void makeWidgets(const cache::Cache& cache) {
    auto config = cache.open(cache::IndexId::Config);
    for (int i = 0; i < 3; ++i) REQUIRE(config.create({{0},CompressionType::None}) == i);
    const archive::ArchiveWriter source{{{archive::hashName("data"),{0,0}}}};
    REQUIRE(config.create({source.serialize(archive::ArchiveCompression::None),CompressionType::None}) == 3);
    interface::WidgetStore store(cache);
    // Self-link and missing child stay inspectable without tree traversal.
    REQUIRE(store.create({.type=0,.width=100,.height=40,.scrollHeight=120,.hidden=true,
                          .children={{1,-8,12},{0,0,0},{99,20,8}}}) == 0);
    REQUIRE(store.create({.parentId=0,.type=4,.actionType=1,.hoverId=2,.fontId=0,.textShadow=true,
                          .text="Caf\xe9",.secondaryText="Alt",.color=123,.tooltip="Ok"}) == 1);
    REQUIRE(store.create({.parentId=0,.type=6,.modelId=4,.secondaryModelId=4,.animationId=7,
                          .secondaryAnimationId=8,.modelZoom=100}) == 2);
    REQUIRE(store.create({.parentId=0,.type=2,.inventorySwap=true,.inventoryPaddingY=3,
                          .inventorySprites={{4,5,-3,"test,3"}},.actions={"Use","","","",""},
                          .spellName="Cast"}) == 3);
    REQUIRE(store.create({.parentId=0,.type=8,.text=std::string(4097,'a')}) == 4);
}

Bytes makeSong() {
    // A long metadata event in track 0, two short note events in track 1.
    Bytes song{'M','T','h','d',0,0,0,6,0,1,0,2,0,96,
               'M','T','r','k',0,0,1,13,0,0xff,1,0x82,4};
    song.insert(song.end(),260,'a');
    const Bytes tail{0,0xff,0x2f,0,'M','T','r','k',0,0,0,12,0,0x90,60,80,12,0x80,60,0,0,0xff,0x2f,0};
    song.insert(song.end(),tail.begin(),tail.end());
    return song;
}

} // namespace

TEST_CASE("Title fonts use member IDs and page normalized row-major glyph alpha", "[forge][specialists]") {
    const test::CacheFixture fixture;
    const auto cache = fixture.cache();
    makeFonts(cache);
    const auto before = cacheFingerprint(fixture.root());
    const AssetInspection assets(cache);
    const auto families = assets.families();
    for (const auto family : {"font","widget","midi"}) CHECK(std::ranges::count(families,family) == 1);
    const auto list = assets.list({"font",0,65535,1});
    CHECK(list["next_first"] == 3);
    CHECK(list["assets"][0]["id"] == 1);
    CHECK(list["assets"][0]["name"] == "b12_full.dat");
    CHECK(project(cache,{{"family","font"},{"name","P11"}},"list")["assets"][0]["id"] == 3);

    const auto args = json{{"family","font"},{"id",1}};
    const auto info = project(cache,args);
    CHECK(assets.inspect("font",1) == info);
    CHECK(info["line_height"] == 2);
    CHECK(info["glyph_count"] == 256);
    CHECK(info["next_offset"] == 100);
    const auto alpha = assets.inspect("font",1,{.limit=2,.glyph=65});
    CHECK(alpha["glyph"]["character"] == 65);
    CHECK(alpha["glyph"]["alpha"] == json::array({255,255}));
    CHECK(alpha["next_offset"] == 2);
    const auto tail = project(cache,{{"family","font"},{"id",1},{"glyph",65},{"offset",2}});
    CHECK(tail["glyph"]["alpha"] == json::array({0,0}));
    CHECK(tail["next_offset"] == nullptr);
    CHECK(assets.inspect("font",1,{.glyph=0})["glyph"]["alpha"].empty());
    CHECK(assets.inspect("font",1,{.offset=UINT32_MAX})["glyphs"].empty());
    CHECK_THROWS_AS(assets.inspect("font",2),ForgeError);
    CHECK(cacheFingerprint(fixture.root()) == before);
}

TEST_CASE("Widget layout exposes bounded references, native text and child offsets", "[forge][specialists]") {
    const test::CacheFixture fixture;
    const auto cache = fixture.cache();
    makeWidgets(cache);
    const auto before = cacheFingerprint(fixture.root());
    const AssetInspection assets(cache);
    const auto parent = assets.inspect("widget",0,{.limit=2});
    CHECK(parent["hidden"] == true);
    CHECK(parent["next_offset"] == 2);
    CHECK(parent["children"][0]["x"] == -8);
    CHECK(parent["children"][1]["id"] == 0);
    const auto tail = project(cache,{{"family","widget"},{"id",0},{"offset",2}});
    CHECK(tail["children"][0]["present"] == false);
    CHECK_FALSE(tail.contains("dump"));
    const auto dump = project(cache,{{"family","widget"},{"id",0},{"dump",true}}).at("dump").get<std::string>();
    CHECK(dump.find("[cycle id=0]") != std::string::npos);
    CHECK(dump.find("missing-child id=99") != std::string::npos);
    CHECK(dump.find("Caf\xc3\xa9") != std::string::npos);
    CHECK(dump.find("pos=-8,12") != std::string::npos);
    CHECK(tail["next_offset"] == nullptr);

    const auto text = assets.inspect("widget",1);
    CHECK(text["text"] == "Caf\xc3\xa9");
    CHECK(text["secondary_text"] == "Alt");
    CHECK(text["font_slot"] == 0);
    CHECK(text["parent"] == 0);
    CHECK(text["hover"] == 2);
    CHECK(text["tooltip"] == "Ok");
    CHECK(json::parse(text.dump()) == text);
    CHECK(assets.list({"widget",0,4,1,"CAF"})["assets"][0]["name"] == text["text"]);
    CHECK(assets.inspect("widget",4)["text_truncated"] == true);
    const auto inventory = assets.inspect("widget",3);
    CHECK(inventory["inventory"]["sprites"][0]["y"] == -3);
    CHECK(inventory["actions"][0] == "Use");
    CHECK(inventory["spell"]["name"] == "Cast");

    const auto usage = assets.usages("widget",0,{"widget",0,4,1});
    CHECK(usage["usages"][0]["fields"] == json::array({"children"}));
    CHECK(usage["next_first"] == 1);
    const auto model = project(cache,{{"family","model"},{"id",4},{"search_family","widget"}},"uses");
    CHECK(model["usages"][0]["fields"] == json::array({"model","secondary_model"}));
    CHECK(assets.usages("sequence",8,{"widget",2,2})["usages"][0]["fields"] == json::array({"secondary_sequence"}));
    CHECK_THROWS_AS(assets.usages("font",0,{"widget",0,4}),ForgeError);
    CHECK_THROWS_AS(assets.inspect("widget",99),ForgeError);
    CHECK(cacheFingerprint(fixture.root()) == before);
}

TEST_CASE("MIDI queries page tracks and absolute tick events without unbounded messages", "[forge][specialists]") {
    const test::CacheFixture fixture;
    const auto cache = fixture.cache();
    auto store = cache.open(cache::IndexId::Midi);
    const auto song = makeSong();
    REQUIRE(store.create({song,CompressionType::None}) == 0);
    REQUIRE(store.create({{0},CompressionType::None}) == 1);
    const auto before = cacheFingerprint(fixture.root());
    const AssetInspection assets(cache);
    CHECK(assets.list({"midi",0,1,1})["next_first"] == 1);
    const auto info = assets.inspect("midi",0);
    CHECK(info["division"] == 96);
    CHECK(info["total_ticks"] == 12);
    CHECK(info["normalized_bytes"] == song.size());
    CHECK(info["track_count"] == 2);
    CHECK(info["tracks"][1]["event_count"] == 3);
    const auto meta = assets.inspect("midi",0,{.limit=1,.track=0});
    CHECK(meta["events"][0]["message"].size() == 256);
    CHECK(meta["events"][0]["truncated"] == true);
    CHECK(meta["next_offset"] == 1);
    const auto event = project(cache,{{"family","midi"},{"id",0},{"track",1},{"offset",1},{"limit",1}});
    CHECK(event["events"][0]["tick"] == 12);
    CHECK(event["events"][0]["message"] == json::array({0x80,60,0}));
    CHECK(event["next_offset"] == 2);
    CHECK_THROWS_AS(assets.inspect("midi",0,{.track=2}),ForgeError);
    CHECK_THROWS_AS(assets.inspect("midi",1),std::runtime_error);
    CHECK(cacheFingerprint(fixture.root()) == before);
}

TEST_CASE("Project specialist inspection rejects crossed, invalid and unsupported selectors", "[forge][specialists]") {
    const test::CacheFixture fixture;
    const auto cache = fixture.cache();
    const json invalid{{"track",0},{"glyph",256},{"limit",251},{"offset",-1},{"typo",0}};
    for (const auto& [key,value] : invalid.items()) {
        CHECK_THROWS_AS(project(cache,{{"family","font"},{"id",0},{key,value}}),ForgeError);
    }
    CHECK_THROWS_AS(project(cache,{{"family","widget"},{"id",0},{"glyph",0}}),ForgeError);
    CHECK_THROWS_AS(project(cache,{{"family","model"},{"id",0},{"offset",1}}),ForgeError);
    CHECK_THROWS_AS(project(cache,{{"family","widget"},{"id",0},{"limit",0}}),ForgeError);
    CHECK_THROWS_AS(project(cache,{{"family","midi"},{"id",0},{"offset",UINT64_MAX}}),ForgeError);
    CHECK_THROWS_AS(project(cache,{{"family","widget"},{"id",0},{"dump",1}}),ForgeError);
    CHECK_THROWS_AS(project(cache,{{"family","midi"},{"id",0},{"dump",true}}),ForgeError);
}

TEST_CASE("Interface dumps cap repeated children even when individual records are valid", "[forge][specialists]") {
    const test::CacheFixture fixture;
    const auto cache = fixture.cache();
    makeWidgets(cache);
    interface::WidgetStore store(cache);
    interface::WidgetDefinition parent{.type=0};
    parent.children.resize(32,{4,0,0});
    const auto id = store.create(parent);
    const auto dump = AssetInspection(cache).inspect("widget",id,{.dump=true}).at("dump").get<std::string>();
    CHECK(dump.size() == WidgetDumpBytes);
    CHECK(dump.ends_with("[truncated at byte limit]\n"));
}
