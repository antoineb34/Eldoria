#include <bit>
#include <fstream>
#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveWriter.h"
#include "capture/SceneCapture.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "command/StagedInput.h"
#include "image/ImageSession.h"
#include "image/PngWriter.h"
#include "model/ModelSession.h"

namespace {
using namespace eld;
using namespace eld::forge;
using Json = nlohmann::json;
using Bytes = std::vector<std::uint8_t>;

CommandSequence parseTarget(const Json& target, const Json& commands = Json::array()) {
    return CommandReader{}.read(Json{{"format","eldoria.forge"},{"version",1},{"target",target},
                                     {"commands",commands}}.dump());
}

void writeBytes(const std::filesystem::path& path, const Bytes& bytes) {
    std::ofstream out(path,std::ios::binary);
    REQUIRE(out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
}

void addEmptyTextureArchive(const cache::Cache& cache) {
    auto config = cache.open(cache::IndexId::Config);
    constexpr auto raw = binary::CompressionType::None;
    for (unsigned id = 0; id < 6; ++id) REQUIRE(config.create({{0},raw}) == id);
    REQUIRE(config.create({archive::ArchiveWriter{}.serialize(),raw}) == 6);
}

Bytes triangleGlb() {
    std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
        "nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
        "buffers":[{"byteLength":36}],"bufferViews":[{"buffer":0,"byteLength":36}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}]})";
    while (json.size() % 4) json += ' ';
    Bytes data;
    const auto word = [&](std::uint32_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8)
            data.push_back(static_cast<std::uint8_t>(value >> shift));
    };
    word(0x46546c67);
    word(2);
    word(28 + json.size() + 36);
    word(json.size());
    word(0x4e4f534a);
    data.insert(data.end(),json.begin(),json.end());
    word(36);
    word(0x004e4942);
    for (const float value : {0.f,0.f,0.f,4.f,0.f,0.f,0.f,4.f,0.f}) word(std::bit_cast<std::uint32_t>(value));
    return data;
}

// One grey pixel. Both Huffman tables contain only the zero symbol.
Bytes greyJpeg() {
    Bytes bytes{0xff,0xd8,0xff,0xdb,0,67,0};
    bytes.insert(bytes.end(),64,1);
    bytes.insert(bytes.end(),{0xff,0xc0,0,11,8,0,1,0,1,1,1,0x11,0});
    for (const auto table : {0,16}) {
        bytes.insert(bytes.end(),{0xff,0xc4,0,20,static_cast<std::uint8_t>(table),1});
        bytes.insert(bytes.end(),16,0);
    }
    bytes.insert(bytes.end(),{0xff,0xda,0,8,1,1,0,0,63,0,0x3f,0xff,0xd9});
    return bytes;
}

TEST_CASE("Staged inputs pin canonical bytes and the decoder contract", "[forge][asset-actions][staged-input]") {
    const StagedInput input{"obj",{'a','b','c'}};
    const auto manifest = input.describe();
    CHECK(manifest.at("content_id") == "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(manifest.at("data") == "YWJj");
    CHECK(manifest.at("decoder_version") == 1);
    CHECK(manifest.at("options") == Json::object());
    CHECK(StagedInput::read(manifest) == input);
    for (auto format : {"obj","glb","png","jpeg","webp","terrain","locations","native","recipe"}) {
        const StagedInput binary{format,{0,128,250,255}};
        CHECK(StagedInput::read(binary.describe()) == binary);
    }
    for (const auto& bad : Json::array({Json{{"content_id","wrong"}},Json{{"data","YWJk"}},
        Json{{"data",""}},Json{{"data","@@@@"}},Json{{"data","YWJj\n"}},Json{{"data","abc"}},
        Json{{"file","source.obj"}},Json{{"format","OBJ"}},Json{{"decoder_version",2}},
        Json{{"decoder_version",1.0}},Json{{"options",{{"file","secret"}}}},Json{{"options",nullptr}}})) {
        auto altered = manifest;
        altered.update(bad);
        CHECK_THROWS_AS(StagedInput::read(altered),ForgeError);
    }
    for (const auto& [field,value] : manifest.items()) {
        auto incomplete = manifest;
        incomplete.erase(field);
        CHECK_THROWS_AS(StagedInput::read(incomplete),ForgeError);
    }
    auto padded = StagedInput{"png",{'a'}}.describe();
    REQUIRE(padded.at("data") == "YQ==");
    padded["data"] = "YR==";
    CHECK_THROWS_AS(StagedInput::read(padded),ForgeError);
}

TEST_CASE("Asset staging checks the file and size before allocating input", "[forge][asset-actions][staged-input]") {
    test::TemporaryDirectory directory;
    const auto file = directory.path()/"source.PNG";
    CHECK_THROWS_AS(StagedInput::load(directory.path(),"png"),ForgeError);
    CHECK_THROWS_AS(StagedInput::load(file),ForgeError);
    REQUIRE(std::ofstream(file,std::ios::binary));
    CHECK_THROWS_AS(StagedInput::load(file),ForgeError);
    std::filesystem::resize_file(file,StagedInput::MaxBytes+1);
    CHECK_THROWS_AS(StagedInput::load(file),ForgeError);
    std::filesystem::resize_file(file,StagedInput::MaxBytes);
    auto input = StagedInput::load(file);
    CHECK(input.bytes.size() == StagedInput::MaxBytes);
    const auto link = directory.path()/"link.png";
    std::filesystem::create_symlink(file,link);
    CHECK_THROWS_AS(StagedInput::load(link),ForgeError);
    input.bytes.push_back(1);
    CHECK_THROWS_AS(input.describe(),ForgeError);
    input.format = "recipe";
    CHECK(StagedInput::read(input.describe()) == input);
    input.bytes.resize(16 * 1024 * 1024 + 1);
    CHECK_THROWS_AS(input.describe(),ForgeError);
}

TEST_CASE("Image and model targets reject mixed paths, wrong formats and malformed payloads",
          "[forge][asset-actions][staged-input]") {
    const test::CacheFixture fixture;
    const auto cache = fixture.cache();
    addEmptyTextureArchive(cache);
    for (const auto type : {"import","import_model"}) {
        Json target{{"type",type}};
        CHECK_THROWS_AS(parseTarget(target),ForgeError);
        const bool model = std::string_view(type) == "import_model";
        target["input"] = StagedInput{model?"png":"obj",{1}}.describe();
        CHECK_THROWS_AS(parseTarget(target),ForgeError);
        target["input"] = StagedInput{"recipe",{1}}.describe();
        CHECK_THROWS_AS(parseTarget(target),ForgeError);
        target["input"] = StagedInput{model?"obj":"png",{'#'}}.describe();
        const auto sequence = parseTarget(target);
        if (model) {
            CHECK_THROWS_AS(ModelSession(cache,std::get<ModelTarget>(sequence.target)),ForgeError);
        } else {
            CHECK_THROWS_AS(ImageSession(cache,std::get<ImageTarget>(sequence.target)),ForgeError);
        }
        target["file"] = model?"mesh.obj":"tile.png";
        CHECK_THROWS_AS(parseTarget(target),ForgeError);
        target.erase("input");
        CHECK(Json::parse(CommandWriter{}.write(parseTarget(target))).at("target") == target);
    }
}

TEST_CASE("Staged OBJ and GLB retain geometry after the source is removed", "[forge][asset-actions][staged-input]") {
    test::TemporaryDirectory directory;
    test::CacheFixture fixture;
    const auto cache = fixture.cache();
    addEmptyTextureArchive(cache);
    for (const bool glb : {false,true}) {
        const auto path = directory.path()/(glb?"triangle.glb":"triangle.OBJ");
        const std::string text = "v 0 0 0\nv 4 0 0\nv 0 4 0\nf 1 2 3\n";
        writeBytes(path,glb ? triangleGlb() : Bytes(text.begin(),text.end()));
        const auto input = StagedInput::load(path);
        const Json target{{"type","import_model"},{"input",input.describe()}};
        const auto source = parseTarget(target);
        const auto recipe = directory.path()/"model.json";
        CommandWriter{}.save(recipe,source);
        std::filesystem::remove(path);
        const auto replay = CommandReader{}.load(recipe);
        CHECK(std::get<ModelTarget>(source.target) == std::get<ModelTarget>(replay.target));
        CHECK(recipeFingerprint(source) == recipeFingerprint(replay));
        ModelSession model(cache,std::get<ModelTarget>(replay.target));
        const auto& document = model.draft().document;
        REQUIRE(document.meshes.size() == 1);
        REQUIRE(document.nodes.size() == 1);
        CHECK(document.nodes[0].mesh == document.meshes[0].id);
        const auto& mesh = document.meshes[0];
        REQUIRE(mesh.vertices.size() == 3);
        CHECK(mesh.vertices[1].position.x == 4.f);
        CHECK(mesh.vertices[2].position.y == 4.f);
        REQUIRE(mesh.faces.size() == 1);
        CHECK(mesh.faces.front().corners.at(2).vertex == mesh.vertices[2].id);
        CHECK(Json::parse(CommandWriter{}.write(replay)).at("target") == target);
    }
}

TEST_CASE("Staged images preserve pixels, commands and destination when files change",
          "[forge][asset-actions][staged-input]") {
    test::TemporaryDirectory directory;
    test::CacheFixture fixture;
    const auto cache = fixture.cache();
    for (const bool jpeg : {false,true}) {
        const auto path = directory.path()/(jpeg?"sprite.JPG":"sprite.png");
        const graphics::RgbaImage image = jpeg ? graphics::RgbaImage{1,1,{{128,128,128,255}}}
            : graphics::RgbaImage{2,1,{{11,23,67,255},{77,66,55,111}}};
        writeBytes(path,jpeg ? greyJpeg() : graphics::PngWriter{}.encode(image));
        const auto input = StagedInput::load(path);
        const Json target{{"type","import"},{"input",input.describe()},
            {"destination",{{"type","sprite"},{"archive","media"},{"name","tile"}}}};
        const auto commands = Json::array({{{"type","flip_horizontal"}}});
        const auto source = parseTarget(target,commands);
        CHECK(Json::parse(CommandWriter{}.writeCommands(source)) == commands);
        const auto recipe = directory.path()/"sprite.json";
        CommandWriter{}.save(recipe,source);
        writeBytes(path,{0,0,0});
        const auto replay = CommandReader{}.load(recipe);
        CHECK(recipeFingerprint(source) == recipeFingerprint(replay));
        CHECK(Json::parse(CommandWriter{}.write(replay)).at("target") == target);
        ImageSession imageDraft(cache,std::get<ImageTarget>(replay.target));
        CHECK(imageDraft.draft() == image);
        imageDraft.execute(source);
        CHECK(imageDraft.draft().pixels.front() == image.pixels.back());
        REQUIRE(imageDraft.undo());
        CHECK(imageDraft.draft() == image);
    }
}
}
