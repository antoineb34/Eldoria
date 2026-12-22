#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "DefinitionFixture.h"
#include "animation/FrameEncoder.h"
#include "authoring/definition/DefinitionFieldInput.h"
#include "authoring/definition/DefinitionProperties.h"
#include "command/CommandCatalogue.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "definition/DefinitionFields.h"
#include "definition/DefinitionSession.h"
#include "inspection/AssetInspection.h"

namespace {

using namespace eld;
using namespace eld::forge;
using Json = nlohmann::json;
using Node = elforge::CacheTreeNodeType;

// Independent samples give every advertised field a value different from
// its default. Some fields share a native opcode and must be encoded together.
struct FamilySample {
    Node node;
    std::string_view family;
    std::string_view fields;
};

constexpr FamilySample samples[]{
    {Node::Floor, "floor", R"({
        "name":"Caf\u00e9","rgb":1193046,"textureId":0,"secondaryRgb":7833753,"overlay":true,"occlude":false
    })"},
    {Node::IdentityKit, "identity_kit", R"({
        "bodyPartId":5,"selectable":false,"modelIds":[1,0],"headModelIds":[0,null,null,null,1],
        "recolorSources":[1,null,null,null,null,null,null,null,null,2],
        "recolorDestinations":[3,null,null,null,null,null,null,null,null,4]
    })"},
    {Node::Item, "item", R"({
        "name":"Compass","description":"Points north","inventoryModelId":1,"zoom":2300,
        "rotationX":123,"rotationY":456,"rotationZ":789,"offsetX":-15,"offsetY":21,
        "opcode10Value":42,"stackable":true,"value":4294967295,"membersOnly":true,
        "wearPosition":1,"wearPosition2":7,"wearPosition3":9,
        "groundActions":["Take","","Read","",""],"inventoryActions":["Use","","","","Drop"],
        "recolors":[{"source":65535,"destination":31}],"maleModelIds":[1,0,1],"femaleModelIds":[0,1,0],
        "maleModelOffset":-7,"femaleModelOffset":8,"maleHeadModelIds":[0,1],"femaleHeadModelIds":[1,0],
        "noteItemId":0,"noteTemplateId":0,"stackVariants":[
            {"itemId":0,"amount":5},{"itemId":null,"amount":0},{"itemId":null,"amount":0},
            {"itemId":null,"amount":0},{"itemId":null,"amount":0},{"itemId":null,"amount":0},
            {"itemId":null,"amount":0},{"itemId":null,"amount":0},{"itemId":null,"amount":0},
            {"itemId":0,"amount":100}],
        "scaleX":130,"scaleY":131,"scaleZ":132,"ambient":-8,"contrast":10,"team":3
    })"},
    {Node::Location, "location", R"({
        "name":"Tower","description":"An old watchtower","models":[{"id":0,"type":10}],
        "recolors":[{"source":100,"destination":200}],"width":2,"length":3,
        "solid":false,"impenetrable":false,"contouredGround":true,"nonFlatShading":true,
        "modelClipped":true,"rotated":true,"castsShadow":false,"obstructsGround":true,"hollow":true,
        "interactionType":1,"animationId":0,"decorDisplacement":8,"ambient":-13,"contrast":15,
        "actions":["Climb","","","","Look"],"mapFunctionId":3,"mapSceneId":4,
        "scaleX":91,"scaleY":92,"scaleZ":93,"offsetX":10,"offsetY":-20,"offsetZ":30,
        "surroundings":3,"supportItems":1,"morphVarbitId":0,"morphVarpId":0,
        "morphIds":[0,null],"morphFallbackId":0
    })"},
    {Node::Message, "message", "{}"},
    {Node::MessageAnimation, "message_animation", "{}"},
    {Node::Npc, "npc", R"({
        "name":"Guide","description":"Knows the trails","modelIds":[0,1],"headModelIds":[1],
        "recolors":[{"source":9,"destination":4}],"size":2,"idleAnimationId":0,
        "walkAnimationId":0,"turnAroundAnimationId":0,"turnRightAnimationId":0,"turnLeftAnimationId":0,
        "actions":["Talk","","","","Trade"],"visibleOnMinimap":false,"renderPriority":true,
        "clickable":false,"combatLevel":20,"headIconId":2,"scaleX":160,"scaleY":96,
        "ambient":-2,"contrast":10,"rotationSpeed":64,"additionalModelIds":[1,null,0],
        "morphVarbitId":0,"morphVarpId":0,"morphIds":[0,null,0],"hasMorphFallback":true
    })"},
    {Node::Parameter, "parameter", R"({
        "type":"s","defaultInteger":-2147483648,"defaultString":"\u00ff","autoDisable":false
    })"},
    {Node::Sequence, "sequence", R"({
        "frames":[{"primaryFrameId":9,"secondaryFrameId":9,"duration":3}],"frameStep":1,
        "interleaveOrder":[1,3],"stretches":true,"priority":2,"shieldItemId":256,"weaponItemId":512,
        "maximumLoops":10,"animatingPrecedence":1,"walkingPrecedence":2,"replayMode":1,"packedData":4294967295
    })"},
    {Node::SpotAnimation, "spot_animation", R"({
        "modelId":1,"sequenceId":0,"scaleX":112,"scaleY":132,"rotation":90,"ambient":2,"contrast":10,
        "recolorSources":[1,null,null,null,null,null,null,null,null,2],
        "recolorDestinations":[3,null,null,null,null,null,null,null,null,4]
    })"},
    {Node::Varbit, "varbit", R"({
        "varpId":0,"leastSignificantBit":2,"mostSignificantBit":6,"tracked":true,
        "opcode3Value":1,"opcode4Value":4294967295,"name":"Gate"
    })"},
    {Node::Varp, "varp", R"({
        "opcode1Value":7,"opcode2Value":255,"tracked":true,"persistent":false,"clientCode":31,
        "opcode6Flag":true,"opcode7Value":4294967295,"active":true,"mode":1,"name":"Flag","opcode12Value":16
    })"}
};

TEST_CASE("Each inspector field survives an isolated edit, Forge recipe and native reopen",
          "[forge][specialists][definition-parity]") {
    const test::DefinitionFixture fixture;
    const auto cache = fixture.cache();
    assets::animation::FrameSet frames;
    frames.frames = {{9, 1, {}}};
    REQUIRE(cache.open(cache::IndexId::Animations).create(
        {assets::animation::FrameEncoder{}.encode(frames),binary::CompressionType::None}) == 0);
    const auto schema = Json::parse(CommandCatalogue{}.json()).at("definition_fields");
    REQUIRE(schema.size() == std::size(samples));
    std::size_t total = 0;
    for (const auto& [node,name,text] : samples) {
        CAPTURE(name);
        const auto family = definitionFamily(name);
        const auto fields = Json::parse(text);
        const auto& defaults = schema.at(name);
        REQUIRE(defaults == definitionFields(emptyDefinition(family)));
        REQUIRE(fields.size() == defaults.size());
        const DefinitionTarget target{family,std::nullopt};
        DefinitionSession inspector(cache,target);
        DefinitionSession agent(cache,target);
        const auto before = fixture.nativeConfiguration();
        if (fields.empty()) {
            // These two native records only encode a terminator.
            CHECK_FALSE(elforge::editableDefinitionFamily(node));
            CHECK(elforge::definitionProperties(family).empty());
            CHECK(inspector.nativeEncoding() == std::vector<std::uint8_t>{0});
            CHECK_THROWS_AS(parseDefinitionFields(family,{{"text","unknown"}}),ForgeError);
        } else REQUIRE(elforge::editableDefinitionFamily(node) == family);
        std::set<std::string> visited;
        auto batch = Json::array();
        for (const auto& property : elforge::definitionProperties(family)) {
            const std::string field(property.field);
            CAPTURE(field);
            REQUIRE(visited.insert(field).second);
            const auto& next = fields.at(field);
            REQUIRE(defaults.at(field) != next);
            const elforge::DefinitionFieldInput input(family,field,defaults.at(field));
            REQUIRE(input.read(input.display(next)) == next);
            const Json edit{{field,next}};
            const auto command = parseDefinitionFields(family,edit);
            REQUIRE(command.fields->count() == 1);
            CHECK(definitionFields(command) == edit);
            CHECK(CommandReader{}.readDefinitionEdit(family,edit.dump()) == command);
            const auto previous = definitionFields(inspector.draft());
            inspector.execute(command);
            auto expected = previous;
            expected[field] = next;
            CHECK(definitionFields(inspector.draft()) == expected);
            REQUIRE(inspector.undo());
            CHECK(definitionFields(inspector.draft()) == previous);
            REQUIRE(inspector.redo());
            batch.push_back({{"type","definition.set"},{"fields",edit}});
            ++total;
        }
        REQUIRE(visited.size() == fields.size());
        const auto sequence = CommandReader{}.readCommands(target,batch);
        const auto recipe = CommandWriter{}.write(sequence);
        agent.execute(CommandReader{}.read(recipe));
        REQUIRE(agent.draft() == inspector.draft());
        REQUIRE(definitionFields(agent.draft()) == fields);
        const auto encoded = inspector.nativeEncoding();
        REQUIRE(agent.nativeEncoding() == encoded);
        const auto validation = agent.validate();
        if (!validation.valid()) FAIL(validation.errors.front().message);
        CHECK(fixture.nativeConfiguration() == before);
        const auto created = agent.commit();
        REQUIRE(created.id == 1);
        const DefinitionSession reopened(fixture.cache(),created);
        CHECK(reopened.draft() == inspector.draft());
        CHECK(reopened.nativeEncoding() == encoded);
        CHECK(AssetInspection(fixture.cache()).inspect(name,*created.id).at("fields") == fields);
    }
    CHECK(total == 151);
}

TEST_CASE("Inspector input preserves nullable characters, byte strings and nested field boundaries",
          "[forge][specialists][definition-parity]") {
    using elforge::DefinitionFieldInput;
    const DefinitionFieldInput type(DefinitionFamily::Parameter,"type",nullptr);
    CHECK(type.display(nullptr).empty());
    CHECK(type.read("s") == "s");
    CHECK(type.read("").is_null());
    CHECK_THROWS_AS(type.read("ss"),ForgeError);
    const Json embedded = std::string("A\0B",3);
    const DefinitionFieldInput name(DefinitionFamily::Item,"name",embedded);
    CHECK(name.read(name.display(embedded)) == embedded);
    CHECK(name.display(embedded).find('\0') == std::string::npos);
    const DefinitionFieldInput actions(DefinitionFamily::Location,"actions",Json::array());
    CHECK(actions.read(R"(["Open","","","",""])").at(0) == "Open");
    CHECK_THROWS_AS(actions.read(R"(["Open","","","",""],"solid":false)"),ForgeError);
    const DefinitionFieldInput models(DefinitionFamily::Location,"models",Json::array());
    CHECK_THROWS_AS(models.read(R"([{"id":5,"id":6,"type":10}])"),ForgeError);
    CHECK_THROWS_AS(models.read(R"([{"id":5,"type":10,"unknown":0}])"),ForgeError);
}

TEST_CASE("Malformed definition masks never apply their valid subset",
          "[forge][specialists][definition-parity]") {
    const auto family = DefinitionFamily::Npc;
    auto draft = emptyDefinition(family);
    const auto original = draft;
    auto command = parseDefinitionFields(family,{{"name","Uncommitted"}});
    command.fields->set(63);
    REQUIRE_THROWS_AS(applyDefinitionCommand(draft,command),ForgeError);
    CHECK(draft == original);
}

} // namespace
