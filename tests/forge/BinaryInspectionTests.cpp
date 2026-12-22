#include <array>
#include <fstream>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteText.h"
#include "inspection/BinaryInspection.h"
#include "session/Validation.h"

namespace {

using namespace eld;
using namespace eld::forge;
using binary::CompressionType;
using cache::IndexId;
using Json = nlohmann::json;
using Bytes = std::vector<std::uint8_t>;

Bytes readSegments(const test::CacheFixture& fixture, const Json& provenance) {
    std::ifstream data(fixture.dataPath(),std::ios::binary);
    Bytes bytes;
    for (const auto& part : provenance.at("segments")) {
        const auto length = part.at("length").get<std::size_t>();
        const auto start = bytes.size();
        bytes.resize(start + length);
        data.seekg(part.at("physical_offset").get<std::streamoff>());
        data.read(reinterpret_cast<char*>(bytes.data() + start),static_cast<std::streamsize>(length));
        REQUIRE(data.good());
    }
    return bytes;
}

}

TEST_CASE("Binary file listings and physical slices preserve native offsets across sectors",
          "[forge][specialists][binary]") {
    test::CacheFixture fixture;
    auto cache = fixture.cache();
    auto store = cache.open(IndexId::Maps);
    Bytes payload(33 * cache::Sector::DataSize,0);
    payload[511] = 32;
    payload[512] = 65;
    payload[513] = 126;
    payload[514] = 255;
    REQUIRE(store.create({{42}, CompressionType::None}) == 0);
    REQUIRE(store.create({payload,CompressionType::None}) == 1);
    const auto page = inspectBinary(cache,{{"index",4},{"limit",1}});
    REQUIRE(page.at("files").size() == 1);
    CHECK(page.at("files")[0]["id"] == 0);
    CHECK(page.at("next_first") == 1);
    const auto rest = inspectBinary(cache,{{"index",4},{"first",page.at("next_first")}});
    CHECK(rest.at("files")[0]["stored_size"] == payload.size());
    CHECK(rest.at("next_first").is_null());

    const Json args{{"index",4},{"file",1},{"offset",510},{"length",5}};
    const auto result = inspectBinary(cache,args);
    const Bytes slice{0,32,65,126,255};
    CHECK(result.at("bytes") == slice);
    CHECK(result.at("hex") == "00 20 41 7E FF");
    CHECK(result.at("ascii") == ". A~.");
    CHECK(result.at("dump") == "000001FE  00 20 41 7E FF  . A~.\n");
    CHECK(result.at("next_offset") == 515);
    CHECK(result.at("size") == payload.size());
    const auto& physical = result.at("provenance");
    CHECK(physical.at("mapping") == "exact");
    CHECK(physical.at("index_entry").at("offset") == 6);
    CHECK(physical.at("index_entry").at("length") == 6);
    REQUIRE(physical.at("segments").size() == 2);
    CHECK(physical.at("segments")[0].at("length") == 2);
    CHECK(physical.at("segments")[1].at("length") == 3);
    CHECK(readSegments(fixture,physical) == slice);
    CHECK(physical.at("sectors").size() == 32);
    CHECK(physical.at("sector_count") == 33);
    CHECK(physical.at("next_sector") == 32);
    const auto last = inspectBinary(cache,{{"index",4},{"file",1},{"sector_first",32},
                                           {"offset",payload.size()-1}});
    CHECK(last.at("length") == 1);
    CHECK(last.at("next_offset").is_null());
    CHECK(last.at("provenance").at("sectors")[0].at("chunk") == 32);
    CHECK(last.at("provenance").at("next_sector").is_null());

    CHECK(exportBinary(cache,args) == slice);
    CHECK(exportBinary(cache,{{"index",4},{"file",1}}) == payload);
    auto dump = args;
    dump["format"] = "dump";
    const auto text = exportBinary(cache,dump);
    CHECK(std::string(text.begin(),text.end()).ends_with(result.at("dump").get<std::string>()));
}

TEST_CASE("Decoded archive offsets stop at compressed wrappers, bodies and members",
          "[forge][specialists][binary]") {
    test::CacheFixture fixture;
    auto cache = fixture.cache();
    auto store = cache.open(IndexId::Config);
    archive::ArchiveWriter writer;
    const Bytes member(610,68);
    writer.add({12345,{14,255}});
    writer.add({archive::hashName("index.dat"),member});
    using Compression = archive::ArchiveCompression;
    for (auto mode : {Compression::None,Compression::WholeBzip2,Compression::MemberBzip2}) {
        for (auto wrapper : {CompressionType::None,CompressionType::Gzip}) {
            const auto archive = writer.serialize(mode);
            const auto file = store.create({archive,wrapper});
            const auto list = inspectBinary(cache,{{"index",0},{"file",file},{"payload","archive"},{"limit",1}});
            REQUIRE(list.at("member_count") == 2);
            CHECK(list.at("members").size() == 1);
            CHECK(list.at("sections")[1]["name"] == "File table");
            CHECK(list.at("sections")[1]["offset"] == 2);
            const auto dump = exportBinary(cache,{{"index",0},{"file",file},{"payload","archive"},
                                                  {"offset",2},{"length",10},{"format","dump"}});
            const std::string text(dump.begin(),dump.end());
            CHECK(text.find("File table | Offset 0x2 | 20 bytes") != std::string::npos);
            CHECK(text.find("File count") == std::string::npos);
            CHECK(list.at("members")[0].at("name_hash") == 12345);
            CHECK(list.at("members")[0].at("name_hint").is_null());
            CHECK(list.at("next_first") == 1);
            const auto second = inspectBinary(cache,{{"index",0},{"file",file},{"payload","archive"},{"first",1}});
            CHECK(second.at("members")[0].at("name_hint") == "index.dat");
            CHECK(second.at("next_first").is_null());
            CHECK(exportBinary(cache,{{"index",0},{"file",file},{"payload","decoded"}}) == archive);
            const Json args{{"index",0},{"file",file},{"member",1}};
            const auto result = inspectBinary(cache,args);
            CHECK(result.at("size") == member.size());
            CHECK(result.at("length") == 256);
            CHECK(result.at("member_info") == second.at("members")[0]);
            CHECK(exportBinary(cache,args) == member);
            const auto& physical = result.at("provenance");
            if (mode == Compression::None && wrapper == CompressionType::None) {
                CHECK(physical.at("mapping") == "exact");
                CHECK(physical.at("segments")[0].at("stored_offset") == 30);
                CHECK(readSegments(fixture,physical) == Bytes(256,68));
            } else {
                CHECK(physical.at("mapping") == "compressed");
                CHECK(physical.at("segments").empty());
                CHECK_FALSE(physical.at("sectors").empty());
            }
            CHECK_THROWS_AS(inspectBinary(cache,{{"index",0},{"file",file},{"member",2}}),ForgeError);
        }
    }
}

TEST_CASE("Binary inspection rejects bad IDs and ranges and preserves access to malformed stored bytes",
          "[forge][specialists][binary]") {
    test::CacheFixture fixture;
    auto cache = fixture.cache();
    const Bytes invalid{0x1f,0x8b,0x03,0x04};
    const auto file = cache.open(IndexId::Config).create({invalid,CompressionType::None});
    REQUIRE(file == 0);
    CHECK(inspectBinary(cache,{{"index",0},{"file",0}}).at("bytes") == invalid);
    CHECK_THROWS_AS(inspectBinary(cache,{{"index",0},{"file",0},{"payload","decoded"}}),ForgeError);
    CHECK_THROWS_AS(inspectBinary(cache,{{"index",0},{"file",0},{"payload","archive"}}),ForgeError);
    for (const Json& query : std::vector<Json>{
             {{"index",-1}},{{"index",5}},{{"index","0"}},{{"index",true}},
             {{"index",0},{"file",65536}},{{"index",0},{"file",0.01}},{{"index",0},{"file",5}},
             {{"index",0},{"limit",0}},{{"index",0},{"limit",251}},{{"index",0},{"member",0}},
             {{"index",0},{"file",0},{"length",0}},{{"index",0},{"file",0},{"offset",UINT64_MAX}},
             {{"index",0},{"file",0},{"offset",4}},{{"index",0},{"file",0},{"offset",1},{"length",4}},
             {{"index",0},{"file",0},{"sector_first",1}},{{"index",0},{"file",0},{"payload","bad"}},
             {{"index",0},{"file",0},{"member",0},{"payload","stored"}},{{"index",0},{"path","file"}}}) {
        CAPTURE(query);
        CHECK_THROWS_AS(inspectBinary(cache,query),ForgeError);
    }
    CHECK_THROWS_AS(exportBinary(cache,{{"index",0},{"file",0},{"format","obj"}}),ForgeError);
    CHECK_THROWS_AS(exportBinary(cache,{{"index",0},{"file",0},{"output","test.dat"}}),ForgeError);
    // A malformed physical chain must never produce a plausible byte mapping.
    std::filesystem::resize_file(fixture.dataPath(),cache::Sector::TotalSize);
    CHECK_THROWS_AS(inspectBinary(cache,{{"index",0},{"file",0}}),ForgeError);
}

TEST_CASE("Binary byte and expansion limits are checked before returning a prefix or oversized output",
          "[forge][specialists][binary]") {
    archive::ArchiveWriter writer;
    writer.add({1,Bytes(600,1)});
    writer.add({2,Bytes(600,2)});
    const auto encoded = writer.serialize(archive::ArchiveCompression::MemberBzip2);
    CHECK(archive::ArchiveReader{}.read(encoded,1200).count() == 2);
    CHECK_THROWS_AS(archive::ArchiveReader{}.read(encoded,1199),archive::ArchiveReadError);

    test::CacheFixture fixture;
    auto cache = fixture.cache();
    const auto file = cache.open(IndexId::Midi).create({Bytes(6*1024*1024+1,97),CompressionType::Gzip});
    Json args{{"index",3},{"file",file},{"payload","decoded"}};
    CHECK_THROWS_AS(exportBinary(cache,args),ForgeError);
    args["length"] = 4096;
    const auto result = inspectBinary(cache,args);
    CHECK(result.at("length") == 4096);
    CHECK(result.at("provenance").at("mapping") == "compressed");
    args["length"] = 4097;
    CHECK_THROWS_AS(inspectBinary(cache,args),ForgeError);
    CHECK(exportBinary(cache,args).size() == 4097);
    args["format"] = "dump";
    args["length"] = 2*1024*1024;
    CHECK_THROWS_AS(exportBinary(cache,args),ForgeError);
}
