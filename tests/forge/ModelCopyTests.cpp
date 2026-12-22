#include <fstream>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "live/DocumentIdentity.h"
#include "model/ModelSession.h"

namespace {
using namespace eld;
using namespace eld::forge;
namespace native = assets::model;
using Json = nlohmann::json;

native::Model triangle(std::uint16_t color) {
    native::Model model;
    model.vertices = {{0,0,0,1},{16,0,0,1},{0,16,0,2}};
    model.faces = {{.a=0,.b=1,.c=2,.color=color,.priority=3,.alpha=12,.skin=5}};
    return model;
}

TEST_CASE("A model copy replays its captured geometry and allocates only on commit",
          "[forge][model-forge][npc-component]") {
    test::CacheFixture fixture;
    REQUIRE(std::ofstream(fixture.root() / ".asset-pipeline-copy"));
    const auto cache = fixture.cache();
    auto config = cache.open(cache::IndexId::Config);
    using archive::hashName;
    constexpr auto raw = binary::CompressionType::None;
    for (unsigned i=0; i<5; ++i) REQUIRE(config.create({{0},raw}) == i);
    const archive::ArchiveWriter metadata{{{hashName("model_version"),{}},{hashName("model_crc"),{}},
                                           {hashName("model_index"),{}}}};
    REQUIRE(config.create({metadata.serialize(),raw}) == 5);
    REQUIRE(config.create({archive::ArchiveWriter{}.serialize(),raw}) == 6);

    native::ModelStore models(cache);
    const auto original = triangle(5432);
    const auto id = models.create(original);
    const auto copy = NewModel::copyOf(*models.read(id));
    const CommandSequence paint{ModelTarget{copy}, {
        ModelCommand{SelectGeometry{"all",std::string("Cache mesh"),ElementKind::Face,AllGeometry{}}},
        ModelCommand{RecolorFaces{"all",{1,1,1}}}
    }};
    CHECK_FALSE(live::nativeDocumentKey(paint.target));
    const auto canonical = CommandWriter{}.write(paint);
    CHECK(Json::parse(canonical).at("target").at("source_native") == nativeModelHex(original));

    // The source changes before replay. No read of the old ID may replace
    // the original snapshot, even on a subsequent undo.
    const auto changed = triangle(9876);
    models.update(id,changed);
    const auto replay = CommandReader{}.read(canonical);
    CHECK(CommandWriter{}.write(replay) == canonical);
    ModelSession session(cache,std::get<ModelTarget>(replay.target));
    CHECK(session.compileWithReport().model == original);
    CHECK_THROWS_AS(session.execute(CommandSequence{ModelTarget{NewModel::copyOf(changed)},paint.commands}),
                    ForgeError);
    CHECK_FALSE(session.undo());
    session.execute(replay);
    auto white = original;
    white.faces.front().color = 127;
    CHECK(session.compileWithReport().model == white);
    REQUIRE(session.undo());
    CHECK(session.compileWithReport().model == original);
    REQUIRE(session.redo());
    CHECK(native::ModelStore(cache).count() == 1);

    const auto created = session.commit();
    REQUIRE(created.created);
    CHECK(created.id != id);
    const native::ModelStore reopened(fixture.cache());
    CHECK(reopened.count() == 2);
    CHECK(*reopened.read(id) == changed);
    CHECK(*reopened.read(created.id) == white);
}

TEST_CASE("Embedded model payloads are bounded native snapshots with strict recipe fields",
          "[forge][model-forge][npc-component]") {
    const auto read = [](const Json& target) {
        return CommandReader{}.read(Json{{"format","eldoria.forge"},{"version",1},{"target",target},
                                         {"commands",Json::array()}}.dump());
    };
    const Json blank{{"type","new_model"}};
    CHECK(Json::parse(CommandWriter{}.write(read(blank))).at("target") == blank);
    auto copy = blank;
    for (const auto& bad : Json::array({nullptr, 5, "", "010", std::string(37,'0'), std::string(36,'X'),
                                        std::string(36,'f'), std::string(2*1024*1024+2,'0')})) {
        copy["source_native"] = bad;
        CHECK_THROWS_AS(read(copy),ForgeError);
    }
    copy["source_native"] = nativeModelHex(triangle(1234));
    copy["id"] = 3;
    CHECK_THROWS_AS(read(copy),ForgeError);
    copy["type"] = "model";
    CHECK_THROWS_AS(read(copy),ForgeError);
}
}
