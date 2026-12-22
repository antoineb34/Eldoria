#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <span>
#include <set>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "animation/AnimationLibrary.h"
#include "animation/ModelAnimator.h"
#include "capture/DraftCheckpoint.h"
#include "command/CommandCatalogue.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "session/History.h"
#include "definition/location/LocationStore.h"
#include "definition/sequence/SequenceStore.h"
#include "image/texture/TextureStore.h"
#include "model/ModelEncoder.h"
#include "model/ModelLibrary.h"
#include "publication/CacheFingerprint.h"
#include "publication/PublicationPlan.h"
#include "region/RegionStore.h"
#include "render/backend/software/SoftwareRenderer.h"
#include "session/Validation.h"

namespace {
using Json = nlohmann::json;
using namespace eld;
using namespace eld::forge;
namespace fs = std::filesystem;

class PublicationCache {
public:
    explicit PublicationCache(const fs::path& fixture = {}) {
        auto pattern = (fs::temp_directory_path() / "eldoria-plan-XXXXXX").string();
        REQUIRE(::mkdtemp(pattern.data()));
        root = pattern;
        source = root / "cache";
        fs::create_directory(source);
        for (const auto& name : {"main_file_cache.dat", "main_file_cache.idx0", "main_file_cache.idx1",
                                 "main_file_cache.idx2", "main_file_cache.idx3", "main_file_cache.idx4"}) {
            if (fixture.empty()) {
                REQUIRE(std::ofstream(source / name));
            } else {
                fs::copy_file(fixture / name, source / name);
            }
        }
    }

    ~PublicationCache() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    void mark() const { REQUIRE(std::ofstream(source / ".asset-pipeline-copy")); }
    fs::path root;
    fs::path source;
};

Json recipe(Json target, Json commands = Json::array()) {
    return {{"format", "eldoria.forge"}, {"version", 1}, {"target", std::move(target)}, {"commands", std::move(commands)}};
}

Json step(const std::string& name, Json data) {
    return {{"name", name}, {"recipe", std::move(data)}};
}

Json ref(const char* name, const char* kind) {
    return {{"ref", name}, {"kind", kind}};
}

Json frameRef(unsigned index) {
    return {{"ref", "motion"}, {"kind", "frame"}, {"ordinal", index}};
}

PublicationPlan plan(const Json& steps) {
    const Json document{{"format", "eldoria.forge.publication"}, {"version", 1}, {"steps", steps}};
    return PublicationPlan::read(document.dump());
}

Json blueTexture() {
    return step("paint", recipe({{"type", "new"}, {"width", 64}, {"height", 64}, {"fill", {20, 86, 204, 255}},
                                  {"destination", {{"type", "texture"}}}}));
}

Json frameRecipe() {
    return step("motion", recipe({{"type", "frame_set"}}, {
        {{"type", "insert_slot"}, {"slot", 0}, {"transform_type", 1}, {"groups", {0}}},
        {{"type", "create_frame"}, {"id", 42}, {"delay", 2}},
        {{"type", "set_transform"}, {"id", 42}, {"slot", 0}, {"components", {0, 0, 0}}},
        {{"type", "duplicate_frame"}, {"source", 42}, {"id", 43}},
        {{"type", "set_transform"}, {"id", 43}, {"slot", 0}, {"components", {8, 0, 0}}},
    }));
}

Json sequenceRecipe() {
    const Json frame1{{"primaryFrameId", frameRef(0)}, {"secondaryFrameId", frameRef(1)}, {"duration", 4}};
    const Json frame2{{"primaryFrameId", frameRef(1)}, {"secondaryFrameId", nullptr}, {"duration", 0}};
    const Json fields{{"frames", {frame1, frame2}}, {"frameStep", 2}, {"maximumLoops", 3}};
    return step("cycle", recipe({{"type", "new_definition"}, {"family", "sequence"}},
                                 {{{"type", "definition.set"}, {"fields", fields}}}));
}
}

TEST_CASE("Forge publishes dependent assets as one cold-verifiable native cache", "[e2e][native-cache][private-fixtures]") {
    const auto* fixture = std::getenv("ELDORIA_SCENERY_BASE");
    if (!fixture) SKIP("Set ELDORIA_SCENERY_BASE to the World 005 cache");
    const auto fixtureBefore = cacheFingerprint(fixture);
    PublicationCache disposable(fixture);
    const cache::Cache cache(disposable.source);
    const auto sourceBefore = cacheFingerprint(disposable.source);
    const auto oldModel = cache.open(cache::IndexId::Models).get(0).storedBytes();
    const auto readBytes = [](const fs::path& file, std::size_t size) {
        std::vector<char> bytes(size);
        std::ifstream input(file, std::ios::binary);
        REQUIRE(input.read(bytes.data(), bytes.size()));
        return bytes;
    };
    const auto dat = disposable.source / "main_file_cache.dat";
    const auto midi = disposable.source / "main_file_cache.idx3";
    const auto originalData = readBytes(dat, fs::file_size(dat));
    const auto originalMidi = readBytes(midi, fs::file_size(midi));

    const assets::model::Model drafted{
        .vertices = {{-64, 64, 70, 0}, {64, 64, 70, 0}, {0, -64, 70, 0}},
        .faces = {{.a = 0, .b = 1, .c = 2, .color = 0, .textureId = 0, .textureMappingIndex = 0}},
        .textureMappings = {{0, 1, 2}}};
    const auto mesh = disposable.root / "model.bin";
    const auto bytes = assets::model::ModelEncoder{}.encode(drafted);
    REQUIRE(std::ofstream(mesh, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), bytes.size()));

    const Json model{{"name", "marker"}, {"native_model", {{"file", mesh.string()}, {"textures", {
        {{"source", 0}, {"texture", ref("paint", "texture")}}
    }}}}};
    const Json location{{"name", "Oriole marker"}, {"models", {{{"id", ref("marker", "model")}, {"type", nullptr}}}},
                        {"animationId", ref("cycle", "sequence")}, {"interactionType", 0}, {"solid", false},
                        {"impenetrable", false}};
    const auto full = plan({blueTexture(), model, frameRecipe(), sequenceRecipe(),
        step("scenery", recipe({{"type", "new_definition"}, {"family", "location"}},
                               {{{"type", "definition.set"}, {"fields", location}}})),
        step("yard", recipe({{"type", "world"}, {"regions", {20816}}},
                            {{{"type", "place"}, {"definition", ref("scenery", "location")},
                              {"anchor", {5214, 5175, 0}}, {"shape", 10}}})),
        step("icon", recipe({{"type", "new"}, {"width", 2}, {"height", 2}, {"fill", {103, 11, 45, 255}},
                             {"destination", {{"type", "sprite"}, {"archive", "media"}, {"name", "oriole_icon.dat"}}}},
                             {{{"type", "duplicate_frame"}}})),
    });

    CHECK_THROWS_AS(full.publish(cache), ForgeError);
    CHECK(cacheFingerprint(disposable.source) == sourceBefore);
    disposable.mark();
    const auto baseline = full.validate(cache);
    CHECK(baseline == sourceBefore);
    CHECK(cacheFingerprint(disposable.source) == sourceBefore);
    const auto inspection = full.inspect(cache, [&](const cache::Cache& cold, const PublicationResult& result) {
        REQUIRE(result.assets.size() == 7);
        const auto authoredLocation = *std::get<DefinitionTarget>(result.assets[4].identity).id;
        CHECK(std::ranges::any_of(assets::region::RegionStore(cold).read(20816)->locations,
            [&](const auto& placement) { return placement.definitionId == authoredLocation; }));
        CHECK(cacheFingerprint(disposable.source) == sourceBefore);
    }, baseline);
    CHECK(cacheFingerprint(disposable.source) == sourceBefore);
    CHECK_THROWS_AS(full.publish(cache, baseline, std::string(64,'0')), ForgeError);
    CHECK(cacheFingerprint(disposable.source) == sourceBefore);
    const auto published = full.publish(cache, baseline, inspection.publishedSnapshot);
    CHECK(writePublicationResult(published) == writePublicationResult(inspection));
    REQUIRE(published.assets.size() == 7);
    CHECK(published.sourceSnapshot == baseline);
    CHECK(published.publishedSnapshot == cacheFingerprint(disposable.source));
    CHECK(published.publishedSnapshot != baseline);
    const auto texture = std::get<TextureTarget>(published.assets[0].identity);
    const auto modelId = std::get<StoredModel>(published.assets[1].identity).id;
    const auto frames = std::get<assets::animation::CreatedFrameSet>(published.assets[2].identity);
    const auto sequenceId = *std::get<DefinitionTarget>(published.assets[3].identity).id;
    const auto locationId = *std::get<DefinitionTarget>(published.assets[4].identity).id;
    const auto icon = std::get<SpriteTarget>(published.assets[6].identity);
    CHECK((std::get<WorldTarget>(published.assets[5].identity).regions == std::vector<assets::region::RegionId>{20816}));

    const cache::Cache cold(disposable.source);
    const assets::image::TextureStore images(cold);
    graphics::TextureLibrary textures(images);
    const assets::model::ModelStore models(cold);
    graphics::ModelLibrary library(models, textures);
    REQUIRE(models.read(modelId)->faces.front().textureId == texture.id);
    render::RenderScene scene;
    scene.camera = {.viewportWidth = 128, .viewportHeight = 128};
    scene.objects.push_back({library.get(modelId)});
    REQUIRE(scene.objects.front().model->materials.front().texture);
    const auto framebuffer = render::SoftwareRenderer{}.render(scene, {0, 0, 0, 0});
    const auto pixels = std::span(framebuffer.color().data(), 128 * 128);
    CHECK(std::ranges::any_of(pixels, [](const auto& pixel) { return pixel.blue > pixel.red && pixel.alpha == 255; }));
    CHECK(assets::image::SpriteStore(cold, icon.archive).find(icon.member, 1));
    const auto definition = location::LocationStore(cold).read(locationId);
    CHECK(definition->models.front().id == modelId);
    CHECK(definition->animationId == sequenceId);
    CHECK(std::ranges::any_of(assets::region::RegionStore(cold).read(20816)->locations,
                             [&](const auto& location) { return location.definitionId == locationId; }));

    const assets::animation::FrameStore store(cold);
    const sequence::SequenceStore sequences(cold);
    graphics::AnimationLibrary animations(sequences, store);
    const auto animation = animations.get(sequenceId);
    REQUIRE(animation->frames.size() == 2);
    CHECK(animation->frames[0].primary.frame().id == frames.frameIds[0]);
    REQUIRE(animation->frames[0].secondary);
    CHECK(animation->frames[0].secondary->frame().id == frames.frameIds[1]);
    CHECK(animation->frames[0].endMilliseconds == 80);
    CHECK(animation->frames[1].endMilliseconds == 120);
    CHECK(animation->frameStep == 2);
    const auto& moved = animation->frames[1].primary;
    const auto authoredModel = models.read(modelId);
    const auto deformed = graphics::ModelAnimator{}.apply(*authoredModel, moved.frame(), moved.skeleton().slots);
    CHECK(deformed.mesh.vertices.front().x == authoredModel->vertices.front().x + 8);
    CHECK(cold.open(cache::IndexId::Models).get(0).storedBytes() == oldModel);
    CHECK(readBytes(dat, originalData.size()) == originalData);
    CHECK(readBytes(midi, fs::file_size(midi)) == originalMidi);

    const auto update = plan({step("same-motion", recipe({{"type", "frame_set"}, {"id", frames.fileId}},
                  {{{"type", "set_delay"}, {"id", frames.frameIds[1]}, {"delay", 8}}})),
        step("same-cycle", recipe({{"type", "definition"}, {"family", "sequence"}, {"id", sequenceId}},
                                   {{{"type", "definition.set"}, {"fields", {{"maximumLoops", 4}}}}}))});
    const auto updateBaseline = update.validate(cold);
    const auto updated = update.publish(cold, updateBaseline);
    CHECK(std::get<assets::animation::CreatedFrameSet>(updated.assets[0].identity).frameIds == frames.frameIds);
    CHECK(std::get<DefinitionTarget>(updated.assets[1].identity).id == sequenceId);
    CHECK(*sequence::SequenceStore(cold).read(sequenceId) != *sequences.read(sequenceId));
    CHECK(animations.get(sequenceId) == animation);

    const auto now = cacheFingerprint(disposable.source);
    CHECK_THROWS_AS(update.publish(cold, updateBaseline), ForgeError);
    CHECK(cacheFingerprint(disposable.source) == now);
    auto invalidSequence = sequenceRecipe();
    invalidSequence["recipe"]["commands"][0]["fields"]["frames"][0]["primaryFrameId"] = frameRef(99);
    CHECK_THROWS_AS(plan({blueTexture(), frameRecipe(), invalidSequence}).publish(cold), ForgeError);
    CHECK(cacheFingerprint(disposable.source) == now);
    CHECK(cacheFingerprint(fixture) == fixtureBefore);
}

TEST_CASE("Exhausted global frame IDs abort a staged publication plan", "[integration][animation-store]") {
    PublicationCache disposable;
    disposable.mark();
    const cache::Cache cache(disposable.source);
    cache.editStaged([](const auto& stage) {
        assets::animation::FrameStore frames(stage);
        for (unsigned first = 0; first < 65536; first += 10000) {
            assets::animation::FrameSet set;
            for (unsigned id = first; id < std::min(first + 10000, 65536u); ++id) {
                set.frames.push_back({static_cast<std::uint16_t>(id), 1, {}});
            }
            frames.create(set);
        }
    }, [](const auto&) {});
    const auto before = cacheFingerprint(disposable.source);
    CHECK_THROWS_AS(plan({frameRecipe()}).publish(cache), ForgeError);
    CHECK(cacheFingerprint(disposable.source) == before);
}

TEST_CASE("Forge catalogue examples use the authoritative recipe parser and writer", "[unit][forge-catalogue]") {
    const auto catalogue = Json::parse(CommandCatalogue{}.json());
    REQUIRE(catalogue.at("format") == "eldoria.forge.catalogue");
    REQUIRE(catalogue.at("version") == 1);
    std::set<std::pair<std::string, std::string>> names;
    for (const auto& descriptor : catalogue.at("commands")) {
        const auto name = descriptor.at("name").get<std::string>();
        const auto family = descriptor.at("family").get<std::string>();
        CAPTURE(family, name);
        REQUIRE(names.emplace(family, name).second);
        REQUIRE(descriptor.at("effect") == "draft");
        auto example = descriptor.at("example");
        const auto parsed = CommandReader{}.read(example.dump());
        REQUIRE(parsed.commands.size() == 1);
        const auto first = CommandWriter{}.write(parsed);
        const auto repeated = CommandWriter{}.write(CommandReader{}.read(first));
        CHECK(repeated == first);
        example["commands"][0]["unknown_property"] = 1;
        CHECK_THROWS_AS(CommandReader{}.read(example.dump()), ForgeError);
    }
    CHECK(names.contains({"frame_set", "duplicate_frame"}));
    CHECK(names.contains({"image", "duplicate_frame"}));
    CHECK(names.contains({"world", "place"}));
    CHECK(catalogue["actions"]["publish-plan"]["effect"] == "disabled");
    for (const auto name : {"families","asset","world-query","checkpoint-plan","checkpoint-query",
                           "capture-checkpoint","checkpoint-pick","compare-images","inspect-plan"}) {
        CAPTURE(name);
        REQUIRE(catalogue["actions"].contains(name));
        CHECK(catalogue["actions"][name]["parameters"].is_array());
        CHECK(catalogue["actions"][name]["output"].is_string());
    }
}

TEST_CASE("Forge catalogue definition fields round-trip individually", "[unit][forge-catalogue]") {
    const auto catalogue = Json::parse(CommandCatalogue{}.json());
    for (const auto& [family, fields] : catalogue.at("definition_fields").items()) {
        for (const auto& [field, value] : fields.items()) {
            CAPTURE(family, field);
            const Json edit{{"type","definition.set"}, {"fields",{{field,value}}}};
            const Json recipe{{"format","eldoria.forge"}, {"version",1},
                {"target",{{"type","new_definition"}, {"family",family}}},
                {"commands",Json::array({edit})}};
            const auto parsed = CommandReader{}.read(recipe.dump());
            const auto written = Json::parse(CommandWriter{}.write(parsed));
            CHECK(written.at("commands").at(0) == edit);
        }
    }
}

TEST_CASE("Forge history retains the most recent whole-draft undo steps", "[unit]") {
    History<int> history;
    int draft = 0;
    for (; draft != static_cast<int>(History<int>::MaximumSnapshots) + 2; ++draft) history.record(draft);
    for (std::size_t step = 0; step < History<int>::MaximumSnapshots; ++step) REQUIRE(history.undo(draft));
    CHECK(draft == 2);
    CHECK_FALSE(history.undo(draft));
    REQUIRE(history.redo(draft));
    CHECK(draft == 3);
    history.record(draft);
    draft = 99;
    CHECK_FALSE(history.redo(draft));
    CHECK(history.undo(draft));
    CHECK(draft == 3);
}

TEST_CASE("A coordinated checkpoint renders the verified unpublished candidate", "[e2e][native-cache][observation]") {
    const auto* fixture = std::getenv("ELDORIA_SCENERY_BASE");
    if (!fixture) SKIP("Set ELDORIA_SCENERY_BASE to the World 005 cache");
    PublicationCache disposable(fixture);
    disposable.mark();
    const auto path = fs::canonical(disposable.source);
    const cache::Cache cache(path);
    const auto definition = step("camp_sign", recipe({{"type","new_definition"},{"family","location"}},
        {{{"type","definition.set"},{"fields",{{"name","Camp sign"},{"models",{{{"id",0},{"type",nullptr}}}},
            {"interactionType",0},{"solid",false},{"impenetrable",false}}}}}));
    const auto candidate = plan({definition,
        step("floor", recipe({{"type","new_definition"},{"family","floor"}},
            {{{"type","definition.set"},{"fields",{{"rgb",0x446622}}}}})),
        step("yard",recipe({{"type","world"},{"regions",{20816}}}, {
            {{"type","place"},{"definition",ref("camp_sign","location")},{"anchor",{5214,5175,0}},{"shape",10}},
            {{"type","paint_underlay"},{"area",{{"x",5214},{"y",5175},{"width",1},{"height",1}}},
                {"plane",0},{"value",ref("floor","floor")}},
        })),
    });
    const auto inspected = candidate.inspect(cache,{});
    const DraftCheckpoint checkpoint{path.string(),inspected.sourceSnapshot,1,20816,0,"Place original sign",{}, {},
        PlanCheckpoint{disposable.root,path,std::string(candidate.document()),inspected.publishedSnapshot}};
    const auto bytes = writeDraftCheckpoint(checkpoint);
    const auto loaded = readDraftCheckpoint(bytes);
    REQUIRE(loaded.plan);
    CHECK(loaded.plan->document == candidate.document());

    auto invalid = Json::parse(bytes);
    invalid["plan"]["steps"][0]["recipe"]["commands"][0]["fields"]["name"] = "A different sign";
    CHECK_THROWS(readDraftCheckpoint(invalid.dump()));
    invalid = Json::parse(bytes);
    invalid["candidate_revision"] = std::string(64,'0');
    CHECK_THROWS_AS(prepareDraftCheckpoint(path,readDraftCheckpoint(invalid.dump())), ForgeError);

    const auto scene = prepareDraftCheckpoint(path,loaded);
    CHECK(scene.revision == inspected.publishedSnapshot);
    CHECK(cacheFingerprint(path) == inspected.sourceSnapshot);
    const auto expectedLocation = *std::get<DefinitionTarget>(inspected.assets[0].identity).id;
    CHECK(std::ranges::any_of(scene.objects,[&](const CaptureObject& object) {
        return std::ranges::any_of(object.placements,[&](const PlacementRange& placement) {
            return placement.definition == expectedLocation;
        });
    }));
    candidate.publish(cache,inspected.sourceSnapshot,inspected.publishedSnapshot);
    CHECK(cacheFingerprint(path) == inspected.publishedSnapshot);
    const auto floor = *std::get<DefinitionTarget>(inspected.assets[1].identity).id;
    const auto native = assets::region::RegionStore(cache::Cache(path)).read(20816);
    CHECK(native->tile(0,{30,55}).underlay == floor + 1);
    CHECK_THROWS_AS(prepareDraftCheckpoint(path,loaded), ForgeError);
}

TEST_CASE("Forge imports and publishes a textured external model atomically",
          "[e2e][native-cache][model-import][private-fixtures]") {
    const auto* fixture = std::getenv("ELDORIA_SCENERY_BASE");
    const auto* glb = std::getenv("ELDORIA_MODEL_IMPORT_GLB");

    if (!fixture || !glb) {
        SKIP("Set ELDORIA_SCENERY_BASE and ELDORIA_MODEL_IMPORT_GLB");
    }

    PublicationCache disposable(fixture);
    disposable.mark();

    const cache::Cache cache(disposable.source);
    const auto before = cacheFingerprint(disposable.source);
    const auto fixtureBefore = cacheFingerprint(fixture);

    auto imported = step("rock", recipe(
        {{"type", "import_model"}, {"file", glb}},
        {
            {
                {"type", "select_geometry"},
                {"save_as", "geometry"},
                {"mesh", "Closed fractured slate rib"},
                {"element", "vertex"},
                {"query", {{"type", "all"}}}
            },
            {
                {"type", "scale"},
                {"selection", "geometry"},
                {"factors", {128, 128, 128}},
                {"pivot", {0, 0, 0}}
            }
        }));

    imported["options"] = {
        {"quantize_colour", true},
        {"quantize_positions", true},
        {"drop_non_native_attributes", true},
        {"normalize_texture_sampling", true},
        {"allocate_embedded_textures", true},
        {"max_uv_error", 1.5 / 64.0},
        {"embedded_image_options", {{"quantize", false}}}
    };

    auto strict = imported;
    strict["options"]["max_uv_error"] = 0.00001;

    CHECK_THROWS_AS(plan(Json::array({strict})).publish(cache), ForgeError);
    CHECK(cacheFingerprint(disposable.source) == before);

    auto unbound = imported;
    unbound["options"]["allocate_embedded_textures"] = false;
    unbound["options"].erase("embedded_image_options");

    CHECK_THROWS_AS(plan(Json::array({unbound})).publish(cache), ForgeError);
    CHECK(cacheFingerprint(disposable.source) == before);

    const auto publication = plan(Json::array({imported}));
    const auto candidate = publication.inspect(cache, {});
    const auto repeated = publication.inspect(cache, {});

    CHECK(candidate.sourceSnapshot == before);
    CHECK(candidate.publishedSnapshot == repeated.publishedSnapshot);
    CHECK(cacheFingerprint(disposable.source) == before);

    REQUIRE(candidate.assets.size() == 1);
    const auto modelId =
        std::get<StoredModel>(candidate.assets.front().identity).id;

    CHECK_THROWS_AS(
        publication.publish(cache, before, std::string(64, '0')),
        ForgeError);

    CHECK(cacheFingerprint(disposable.source) == before);

    const auto published = publication.publish(
        cache, before, candidate.publishedSnapshot);

    CHECK(published.publishedSnapshot == candidate.publishedSnapshot);
    CHECK(cacheFingerprint(disposable.source) == published.publishedSnapshot);

    const cache::Cache cold(disposable.source);
    const auto model = assets::model::ModelStore(cold).read(modelId);

    REQUIRE_FALSE(model->faces.empty());
    REQUIRE_FALSE(model->textureMappings.empty());

    std::set<assets::image::TextureId> referenced;

    for (const auto& face : model->faces) {
        if (face.textureId) referenced.insert(*face.textureId);
    }

    REQUIRE(referenced.size() == 1);

    REQUIRE(published.assets.front().conversion.has_value());

    const auto& report = *published.assets.front().conversion;
    const auto& geometry = report.geometry;

    CHECK(geometry.vertices == model->vertices.size());
    CHECK(geometry.faces == model->faces.size());
    CHECK(geometry.faces == 116);
    CHECK(geometry.textureMappings == model->textureMappings.size());
    CHECK(geometry.textureMappings == 4);

    CHECK(geometry.maxPositionError > 0);
    CHECK(geometry.maxPositionError < 0.87);

    CHECK(geometry.maxUvError > 0);
    CHECK(geometry.maxUvError * 64.0 <= 1.5);

    CHECK(geometry.normalizedSamplerFaces == 4);

    REQUIRE(report.embeddedTextures.size() == 1);

    const auto& embedded = report.embeddedTextures.front();

    CHECK(embedded.nativeId == *referenced.begin());
    CHECK(embedded.width == 64);
    CHECK(embedded.height == 64);
    CHECK(embedded.originalColours == 6);
    CHECK(embedded.resultingColours == 6);
    CHECK_FALSE(embedded.quantized);
    CHECK(embedded.maxColourError == 0);
    CHECK(embedded.meanColourError == 0);
    CHECK(embedded.transparencyChanges == 0);

    CHECK(writePublicationResult(candidate) ==
          writePublicationResult(repeated));

    CHECK(writePublicationResult(candidate) ==
          writePublicationResult(published));

    const auto receipt = Json::parse(
        writePublicationResult(published));

    CHECK(receipt["assets"][0]["conversion"]["faces"] == 116);
    CHECK(receipt["assets"][0]["conversion"]["embedded_textures"][0]
                 ["native_id"] == embedded.nativeId);

    const assets::image::TextureStore textures(cold);

    for (const auto id : referenced) {
        REQUIRE(textures.contains(id));
        REQUIRE(textures.read(id));
    }

    CHECK(cacheFingerprint(fixture) == fixtureBefore);
}
