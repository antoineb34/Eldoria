#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <limits>
#include <ranges>

#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "image/ImageBuilder.h"
#include "image/IndexedImageEncoder.h"
#include "image/ImageSession.h"
#include "image/PngReader.h"
#include "image/PngWriter.h"
#include "live/WorkingAssets.h"
#include "render/model/RenderModel.h"
#include "render/scene/RenderObject.h"
#include "texture/TextureLibrary.h"

namespace {

using namespace eld::forge;
using namespace eld::assets::image;
using namespace eld::graphics;
namespace fs = std::filesystem;

constexpr Rgba Red{255, 0, 0, 255}, Green{0, 255, 0, 255}, Blue{0, 0, 255, 255};
constexpr std::array Names{"main_file_cache.dat", "main_file_cache.idx0", "main_file_cache.idx1",
                           "main_file_cache.idx2", "main_file_cache.idx3", "main_file_cache.idx4"};
constexpr auto Raw = eld::binary::CompressionType::None;

struct Fixture {
    fs::path root;
    Fixture() {
        auto pattern = (fs::temp_directory_path() / "eldoria-forge-XXXXXX").string();
        const auto* directory = ::mkdtemp(pattern.data());
        REQUIRE(directory);
        root = directory;
        for (auto name : Names) REQUIRE(std::ofstream(root / name, std::ios::binary));
        auto store = config();
        for (int i = 0; i < 7; ++i) REQUIRE(store.create({{9}, Raw}) == i);
        const RgbaImage raster{2, 2, {Red, Red, Green, {}}};
        auto indexed = ImageCompiler{}.compile(raster).image;
        const auto single = IndexedImageEncoder{}.encode(indexed);
        indexed.frames.push_back(indexed.frames.front());
        const auto group = IndexedImageEncoder{}.encode(indexed);
        for (int archive : {1, 4, 6}) {
            const auto& record = archive == 6 ? single : group;
            const auto hash = eld::archive::hashName(archive == 6 ? "42.dat" : "logo.dat");
            const eld::archive::ArchiveWriter archiveWriter({
                {eld::archive::hashName("index.dat"), record.index}, {hash, record.data}, {hash, record.data}
            });
            store.update(archive, {archiveWriter.serialize(), Raw});
        }
    }
    ~Fixture() { std::error_code ignored; fs::remove_all(root, ignored); }
    eld::cache::Cache cache() const { return eld::cache::Cache(root); }
    eld::cache::Store config() const { return cache().open(eld::cache::IndexId::Config); }
    auto bytes() const {
        std::vector<std::vector<char>> result;
        for (auto name : Names) {
            std::ifstream file(root / name, std::ios::binary);
            result.emplace_back(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }
        return result;
    }
};

constexpr std::string_view Recipe = R"({
    "format": "eldoria.forge", "version": 1, "target": {"type": "texture", "id": 42},
    "commands": [
      {"type":"select_rectangle","bounds":[0,0,1,1],"save_as":"rectangle"},
      {"type":"fill","selection":"rectangle","colour":[0,0,255,255]},
      {"type":"brightness","selection":"all","amount":0.08}
    ]
})";

}

TEST_CASE("Forge version-one recipes are strict, canonical and deterministic for GUI and JSON commands", "[forge]") {
    const Fixture fixture;
    const auto before = fixture.bytes();
    const CommandReader reader;
    const CommandWriter writer;
    auto recipe = reader.read(Recipe);
    CHECK(writer.write(reader.read(writer.write(recipe))) == writer.write(recipe));
    writer.save(fixture.root / "recipe.json", recipe);
    CHECK(writer.write(reader.load(fixture.root / "recipe.json")) == writer.write(recipe));
    CHECK_THROWS_AS(reader.read(R"({"format":"eldoria.forge","version":2,"target":{"type":"title"},"commands":[]})"), ForgeError);
    CHECK_THROWS_AS(reader.read(R"({"format":"eldoria.forge","version":1,"version":1,"target":{"type":"title"},"commands":[]})"), ForgeError);
    CHECK_THROWS_AS(reader.read(R"({"format":"eldoria.forge","version":1,"target":{"type":"texture","id":65536},"commands":[]})"), ForgeError);
    CHECK_THROWS_AS(reader.read(R"({"format":"eldoria.forge","version":1,"target":{"type":"title"},"commands":[{"type":"loop"}]})"), ForgeError);
    CHECK_THROWS_AS(reader.read(R"({"format":"eldoria.forge","version":1,"target":{"type":"title"},"commands":[],"include":"elsewhere"})"), ForgeError);

    ImageSession typed(fixture.cache(), TextureTarget{42}), replay(fixture.cache(), TextureTarget{42});
    typed.execute({Selection{"rectangle", Rectangle{{0, 0}, 1, 1}}});
    typed.execute({ImageOperation{Fill{"rectangle", Blue}}});
    typed.execute({ImageOperation{Brightness{"all", .08}}});
    CommandExecutor{}.execute(replay, recipe);
    CHECK(typed.draft() == replay.draft());
    CHECK(PngWriter{}.encode(typed.draft()) == PngWriter{}.encode(replay.draft()));
    CHECK(replay.inspect().selections.at("rectangle").first == 1);
    REQUIRE(replay.undo());
    CHECK(replay.sample({0, 0}) == Red);
    REQUIRE(replay.redo());
    CHECK(replay.draft() == typed.draft());

    recipe.append(CommandSequence{ImageTarget{TextureTarget{42}}, {ImageCommand{ImageOperation{FlipVertical{}}}}});
    CHECK(recipe.commands.size() == 4);
    CHECK_THROWS_AS(recipe.append({ImageTarget{TextureTarget{41}}, {}}), ForgeError);
    CHECK(fixture.bytes() == before);
}

TEST_CASE("Forge selections validate geometry and return deterministic counts and bounds", "[forge]") {
    const RgbaImage image{3, 3, {Red, Red, Green, Green, Red, Green, Red, Green, {}}};
    CHECK(selectPixels(image, EntireImage{}).count == 9);
    const Rectangle rectangle{{1, 1}, 2, 2};
    CHECK(selectPixels(image, rectangle).bounds == rectangle);
    CHECK(selectPixels(image, Ellipse{{{0, 0}, 3, 3}}).count == 9);
    CHECK(selectPixels(image, Polygon{{{0, 0}, {3, 0}, {0, 3}}}).count == 3);
    CHECK(selectPixels(image, MatchingColour{Red}).count == 4);
    CHECK(selectPixels(image, ColourRange{{254, 2, 1, 255}, 2}).count == 4);
    CHECK(selectPixels(image, ConnectedRegion{{0, 0}, 0}).count == 3);
    CHECK(selectPixels(image, BitmapMask{3, 3, {0, 0, 0, 0, 0, 0, 1, 0, 0}}).bounds == Rectangle{{0, 2}, 1, 1});
    CHECK_THROWS_AS(selectPixels(image, BitmapMask{3, 3, {1}}), ForgeError);
    CHECK_THROWS_AS(selectPixels(image, ConnectedRegion{{3, 0}, 0}), ForgeError);
    CHECK_THROWS_AS(selectPixels(image, Rectangle{{2, 2}, 2, 2}), ForgeError);
    CHECK_THROWS_AS(selectPixels(image, Polygon{{{0, 0}, {4, 0}, {0, 3}}}), ForgeError);
}

TEST_CASE("Forge operations preserve declared sampling, compositing and geometric semantics", "[forge]") {
    const RgbaImage source{2, 2, {Red, Green, Blue, {}}};
    ImageSelections selection;
    selection.emplace("one", selectPixels(source, Rectangle{{0, 0}, 1, 1}));
    const auto run = [&](const ImageOperation& operation) {
        auto image = source;
        auto selections = selection;
        applyImageOperation(image, selections, operation);
        return image;
    };
    CHECK(run(Fill{"one", Green}).pixels == std::vector<Rgba>{Green, Green, Blue, {}});
    CHECK(run(ReplaceColour{"all", Red, Blue}).pixels[0] == Blue);
    CHECK(run(HueShift{"one", 120}).pixels[0] == Green);
    CHECK(run(Saturation{"one", -1}).pixels[0] == Rgba{255,255,255,255});
    CHECK(run(Brightness{"one", -.2}).pixels[0] == Rgba{204,0,0,255});
    CHECK(run(Contrast{"one", -1}).pixels[0] == Rgba{128,128,128,255});
    CHECK(run(Crop{{{0, 1}, 1, 1}}).pixels == std::vector<Rgba>{Blue});
    CHECK(run(Resize{4, 4}).pixels[4] == Red);
    CHECK(run(Resize{1, 1, ResizeFilter::Bilinear}).pixels[0] == Rgba{85,85,85,191});
    CHECK(run(Rotate{1}).pixels == std::vector<Rgba>{Blue, Red, {}, Green});
    CHECK(run(FlipHorizontal{}).pixels == std::vector<Rgba>{Green, Red, {}, Blue});
    CHECK(run(FlipVertical{}).pixels == std::vector<Rgba>{Blue, {}, Red, Green});
    CHECK(run(Blit{{1, 1, {{0, 0, 255, 128}}}, {0, 0}}).pixels[0] == Rgba{127,0,128,255});
    CHECK(run(ReplaceRaster{{1, 1, {Blue}}}).pixels == std::vector<Rgba>{Blue});
    CHECK(run(ApplyMask{"one"}).pixels == std::vector<Rgba>{Red, {}, {}, {}});
    CHECK_THROWS_AS(run(Fill{"missing", Green}), ForgeError);
    CHECK_THROWS_AS(run(HueShift{"all", std::numeric_limits<double>::infinity()}), ForgeError);
}

TEST_CASE("Forge image history, previews and failed validation perform no cache writes", "[forge]") {
    const Fixture fixture;
    const auto before = fixture.bytes();
    ImageSession session(fixture.cache(), TextureTarget{42});
    const auto original = session.draft();
    auto recipe = CommandReader{}.read(Recipe);
    recipe.commands.push_back(ImageCommand{ImageOperation{Fill{"missing", Blue}}});
    CHECK_THROWS_AS(session.execute(recipe), ForgeError);
    CHECK(session.draft() == original);
    CHECK_FALSE(session.undo());

    session.execute({ImageOperation{Fill{"all", Blue}}});
    CHECK(session.compare().pixels == 4);
    CHECK(session.preview({PreviewKind::Original}).pixels == original);
    CHECK(session.preview({PreviewKind::Modified}).pixels == session.draft());
    CHECK(session.preview({PreviewKind::SideBySide}).pixels.width == 5);
    CHECK(session.preview({PreviewKind::Difference}).pixels.pixels[0] == Rgba{255,26,128,255});
    CHECK(session.preview({PreviewKind::Enlarged, 4, true}).pixels.width == 8);
    CHECK(session.preview({PreviewKind::Palette}).metadata.find("palette_rgb24") != std::string::npos);
    const auto tiled = session.preview({.kind = PreviewKind::Tiled, .tileColumns = 2, .tileRows = 3});
    CHECK(tiled.pixels.width == 4);
    CHECK(tiled.pixels.height == 6);
    CHECK(tiled.pixels.pixels.back() == Blue);
    CHECK(session.validate().valid());
    session.execute({ImageOperation{Fill{"all", {0, 0, 255, 120}}}});
    CHECK_FALSE(session.validate().valid());
    CHECK_THROWS_AS(session.commit(), ForgeError);
    CHECK(fixture.bytes() == before);
    session.rollback();
    CHECK(session.draft() == original);
    CHECK_FALSE(session.redo());
}

TEST_CASE("Forge imports, creates, duplicates and updates indexed sprite groups without shifting identities", "[forge]") {
    const Fixture fixture;
    const auto input = fixture.root / "sample.png";
    const auto output = fixture.root / "export.png";
    const RgbaImage raster{2, 2, {Blue, Red, Red, {}}};
    PngWriter{}.write(input, raster);
    ImageSession texture(fixture.cache(), ImportedImage{input, NewTexture{}});
    CHECK(texture.draft() == raster);
    texture.exportPng(output);
    CHECK(PngReader{}.read(output) == raster);
    REQUIRE(std::get<TextureTarget>(texture.commit().identity).id == 43);
    texture.duplicate(NewTexture{});
    CHECK(std::get<TextureTarget>(texture.commit().identity).id == 44);

    ImageSession sprite(fixture.cache(), SpriteTarget{SpriteArchive::Media, 1, 0});
    sprite.execute({ImageOperation{Fill{"all", Blue}}});
    sprite.execute({ImageOperation{DuplicateFrame{}}});
    CHECK(sprite.preview({PreviewKind::Sheet}).metadata.find("\"frame_count\": 3") != std::string::npos);
    CHECK(sprite.previewFrameCount() == 3);
    CHECK(sprite.previewFrame(0) == sprite.draft());
    CHECK(sprite.previewFrame(2) == sprite.draft());
    CHECK(sprite.previewFrame(1) != sprite.draft());
    CHECK_THROWS_AS(sprite.previewFrame(3), ForgeError);
    CHECK_THROWS_AS(sprite.execute({ImageOperation{ReorderFrames{{1, 0, 2}}}}), ForgeError);
    CHECK(std::get<SpriteTarget>(sprite.commit().identity).member == 1);
    const SpriteStore store(fixture.cache(), SpriteArchive::Media);
    REQUIRE(store.find(1, 2));
    CHECK(store.find(1)->indexed.frames.size() == 3);
    CHECK(ImageBuilder{}.build(store.find(1, 2)->indexed, ImageBounds::Frame, 1).pixels[0] == Red);
    CHECK(ImageBuilder{}.build(store.find(1, 2)->indexed, ImageBounds::Frame, 2).pixels[0] == Blue);
    CHECK(store.read(2)->indexed.frames.size() == 2);
    CHECK(store.contains(1, 2));
    REQUIRE(store.count() == 2);
    CHECK(store.list().back().id == 2);

    ImageSession created(fixture.cache(), BlankImage{2, 2, Red, NewSprite{SpriteArchive::Media, "new.dat"}});
    created.execute({ImageOperation{DuplicateFrame{}}});
    created.execute({ImageOperation{Fill{"all", Blue}}});
    created.execute({ImageOperation{ReorderFrames{{1, 0}}}});
    CHECK(created.sample({0, 0}) == Red);
    CHECK(std::get<SpriteTarget>(created.commit().identity).member == 3);
}

TEST_CASE("Working sprite frames share a palette without overwriting sibling edits", "[forge][project-view]") {
    const Fixture fixture;
    REQUIRE(std::ofstream(fixture.root / ".asset-pipeline-copy"));
    const auto before = fixture.bytes();
    const auto cache = fixture.cache();
    ImageSession first(cache, SpriteTarget{SpriteArchive::Media, 1, 0});
    ImageSession second(cache, SpriteTarget{SpriteArchive::Media, 1, 1});
    constexpr Rgba yellow{255, 255, 0, 255};
    first.execute({ImageOperation{Fill{"all", Blue}}});
    second.execute({ImageOperation{Fill{"all", yellow}}});
    first.execute({ImageOperation{DuplicateFrame{}}});
    second.execute({ImageOperation{DuplicateFrame{}}});
    const auto firstNative = first.compile().image;
    const auto secondNative = second.compile().image;

    CHECK_THROWS_AS(live::writeWorkingAsset(cache, first.target(), first), std::logic_error);
    cache.editStaged([&](const eld::cache::Cache& staged) {
        live::writeWorkingAsset(staged, first.target(), first);
        live::writeWorkingAsset(staged, second.target(), second);
    }, [&](const eld::cache::Cache& preview) {
        const SpriteStore media(preview, SpriteArchive::Media);
        const auto group = media.read(1);
        REQUIRE(group->indexed.frames.size() == 4);
        for (std::uint16_t i = 0; i < 4; ++i) {
            CAPTURE(i);
            const auto frame = ImageBuilder{}.build(group->indexed, ImageBounds::Frame, i);
            CHECK(frame == (i % 2 == 0 ? first.draft() : second.draft()));
        }
        CHECK(media.read(2)->indexed.frames.size() == 2);
        CHECK(SpriteStore(preview, SpriteArchive::Title).read(1)->indexed.frames.size() == 2);
    }, eld::cache::StagedEditMode::Validate);

    CHECK(first.compile().image == firstNative);
    CHECK(second.compile().image == secondNative);
    CHECK(fixture.bytes() == before);
}

TEST_CASE("Forge live commits refresh owned indexed data and retain old RenderObjects until rebuilt", "[forge][live-cache]") {
    const Fixture fixture;
    TextureStore store(fixture.cache());
    TextureLibrary library(store);
    const auto before = store.read(42);
    const auto old = library.get(42);
    auto model = eld::render::RenderModel{};
    model.materials.emplace_back().texture = old;
    eld::render::RenderObject object{eld::render::RenderModel::create(model)};
    ImageSession live(fixture.cache(), TextureTarget{42}, {&store});
    ImageSession stale(fixture.cache(), TextureTarget{42});
    live.execute({ImageOperation{Fill{"all", Blue}}});
    const auto receipt = live.commit();
    CHECK(receipt.invalidateTexture == 42);
    CHECK(receipt.storeRefreshed);
    CHECK(*before != *store.read(42));
    CHECK(object.model->materials[0].texture == old);
    CHECK(old->rgba[0] == 255);
    const auto next = library.reload(42);
    REQUIRE(next != old);
    CHECK(next->rgba[2] == 255);
    auto future = std::async(std::launch::async, [&] { return library.get(42); });
    CHECK(future.get() == next);
    model.materials[0].texture = next;
    eld::render::RenderObject rebuilt{eld::render::RenderModel::create(model)};
    CHECK(rebuilt.model->materials[0].texture != object.model->materials[0].texture);
    stale.execute({ImageOperation{Fill{"all", Green}}});
    const auto bytes = fixture.bytes();
    CHECK_THROWS_AS(stale.commit(), ForgeError);
    CHECK(bytes == fixture.bytes());
}

TEST_CASE("Cache readers wait across processes while the DAT publication lock is held", "[forge][live-cache]") {
    const Fixture fixture;
    const auto original = fixture.config().get(6);
    int signal[2];
    REQUIRE(::pipe(signal) == 0);
    const auto dat = ::open((fixture.root / Names[0]).c_str(), O_RDONLY);
    REQUIRE(dat >= 0);
    REQUIRE(::flock(dat, LOCK_EX) == 0);
    const auto index = ::open((fixture.root / Names[1]).c_str(), O_RDWR);
    REQUIRE(index >= 0);
    std::array<char, 3> originalSize{};
    constexpr auto FileSizeOffset = 6 * eld::cache::IndexEntry::TotalSize;
    REQUIRE(::pread(index, originalSize.data(), originalSize.size(), FileSizeOffset) == 3);
    const std::array<char, 3> halfWritten{};
    REQUIRE(::pwrite(index, halfWritten.data(), halfWritten.size(), FileSizeOffset) == 3);
    const auto child = ::fork();
    if (child == 0) {
        ::close(dat);
        ::close(index);
        ::close(signal[0]);
        if (::write(signal[1], "R", 1) != 1) ::_exit(10);
        try {
            const auto actual = fixture.config().get(6).storedBytes();
            const char result = actual == original.storedBytes() ? 'Y' : 'N';
            if (::write(signal[1], &result, 1) != 1) ::_exit(11);
        } catch (...) { ::_exit(12); }
        ::_exit(0);
    }
    ::close(signal[1]);
    if (child < 0) {
        ::close(dat);
        ::close(index);
        ::close(signal[0]);
        FAIL("fork failed");
    }
    ::pollfd reader{signal[0], POLLIN, 0};
    char result = 0;
    const auto ready = ::poll(&reader, 1, 2000);
    CHECK(ready == 1);
    if (ready == 1) CHECK(::read(signal[0], &result, 1) == 1);
    CHECK(result == 'R');
    CHECK(::poll(&reader, 1, 75) == 0);
    CHECK(::pwrite(index, originalSize.data(), originalSize.size(), FileSizeOffset) == 3);
    ::close(index);
    REQUIRE(::flock(dat, LOCK_UN) == 0);
    ::close(dat);
    CHECK(::poll(&reader, 1, 2000) == 1);
    CHECK(::read(signal[0], &result, 1) == 1);
    CHECK(result == 'Y');
    ::close(signal[0]);
    int status = 0;
    CHECK(::waitpid(child, &status, 0) == child);
    CHECK((WIFEXITED(status) && WEXITSTATUS(status) == 0));

    auto config = fixture.config();
    config.update(6, {{7, 8}, Raw});
    const auto beforeRejected = fixture.bytes();
    CHECK_THROWS_AS(config.replace(original, {{9}, Raw}), eld::cache::WriteConflict);
    CHECK(fixture.bytes() == beforeRejected);
}

TEST_CASE("The image compiler preserves native layouts and reports opt-in quantization and transparency loss", "[forge][compiler]") {
    const RgbaImage first{2, 1, {Red, Green}};
    const auto created = ImageCompiler{}.compile(first, {.order = PixelOrder::ColumnMajor,
        .layout = ImageFrameLayout{4, 3, 1, 2}}).image;
    const auto frame = ImageBuilder{}.build(created, ImageBounds::Frame);
    const auto canvas = ImageBuilder{}.build(created, ImageBounds::Canvas);
    CHECK(frame == first);
    CHECK(canvas.width == 4);
    CHECK(canvas.height == 3);
    CHECK(canvas.pixels[9] == Red);
    CHECK(canvas.pixels[0] == Rgba{});
    CHECK(ImageCompiler{}.compile(first, {.original = &created}).image == created);
    const auto edited = ImageCompiler{}.compile({2, 1, {Blue, Green}}, {.original = &created});
    CHECK(edited.image.frames[0].offsetX == 1);
    CHECK(edited.image.frames[0].offsetY == 2);
    CHECK(edited.image.frames[0].order == PixelOrder::ColumnMajor);
    CHECK(std::ranges::equal(created.palette, edited.image.palette | std::views::take(created.palette.size())));
    CHECK(edited.layoutChanges.empty());
    const auto erased = ImageCompiler{}.compile({2, 1, {{}, Green}}, {.original = &created});
    CHECK(erased.changedTransparencyFromOriginal == 1);
    CHECK(erased.transparencyChanges == 0);

    auto many = blankImage(256, 1);
    for (unsigned i = 0; i < 256; ++i) many.pixels[i] = {static_cast<std::uint8_t>(i), 0, 0, 255};
    CHECK_THROWS_AS(ImageCompiler{}.compile(many), ImageCompileError);
    const ImageCompileOptions quantize{.palette = PalettePolicy::Quantize};
    const auto quantized = ImageCompiler{}.compile(many, quantize);
    CHECK(quantized.image == ImageCompiler{}.compile(many, quantize).image);
    CHECK(quantized.originalColours == 256);
    CHECK(quantized.resultingColours == 254);
    CHECK(quantized.quantized);
    CHECK(quantized.maxColourError == 2);
    CHECK(quantized.meanColourError == 3. / 256);
    CHECK_FALSE(quantized.warnings.empty());

    const auto alpha = ImageCompiler{}.compile({2, 1, {{33, 4, 7, 50}, {10, 20, 30, 201}}}, {.alphaThreshold = 128});
    CHECK(alpha.transparencyChanges == 2);
    CHECK(ImageBuilder{}.build(alpha.image, ImageBounds::Frame).pixels == std::vector<Rgba>{{}, {10,20,30,255}});
    const RgbaImage png{2, 1, {{80,90,100,100}, {200,0,0,0}}};
    CHECK(PngReader{}.read(PngWriter{}.encode(png)) == png);
    CHECK(PngWriter{}.encode(png) == PngWriter{}.encode(png));
}

TEST_CASE("Forge canonical recipes represent every selection and image operation", "[forge]") {
    CommandSequence recipe{ImageTarget{BlankImage{2, 2, {}, NewSprite{SpriteArchive::Title, "witness.dat"}}}, {}};
    const auto select = [&](SelectionShape shape) {
        recipe.commands.emplace_back(ImageCommand{Selection{"test", std::move(shape)}});
    };
    const auto operation = [&](ImageOperation op) {
        recipe.commands.emplace_back(ImageCommand{std::move(op)});
    };
    const Rectangle bounds{{0, 0}, 1, 1};
    select(EntireImage{});
    select(bounds);
    select(Ellipse{bounds});
    select(Polygon{{{0, 0}, {2, 0}, {2, 2}}});
    select(MatchingColour{Red});
    select(ColourRange{Red, 17});
    select(ConnectedRegion{{0, 0}, 10});
    select(BitmapMask{2, 2, {1, 0, 0, 1}});
    operation(Fill{"test", Blue});
    operation(ReplaceColour{"all", Red, Blue, 3});
    operation(HueShift{"test", -4.1});
    operation(Saturation{"all", 0.1});
    operation(Brightness{"test", -0.1});
    operation(Contrast{"all", .25});
    operation(Crop{bounds});
    operation(Resize{2, 2, ResizeFilter::Bilinear});
    operation(Rotate{-3});
    operation(FlipHorizontal{});
    operation(FlipVertical{});
    operation(Blit{{1, 1, {Green}}, {1, 1}});
    operation(ReplaceRaster{{2, 1, {Red, Blue}}});
    operation(ApplyMask{"all"});
    operation(DuplicateFrame{});
    operation(ReorderFrames{{1, 0}});
    const auto encoded = CommandWriter{}.write(recipe);
    const auto decoded = CommandReader{}.read(encoded);
    CHECK(decoded.target == recipe.target);
    CHECK(CommandWriter{}.write(decoded) == encoded);
    const Fixture fixture;
    ImageSession typed(fixture.cache(), std::get<ImageTarget>(recipe.target));
    ImageSession json(fixture.cache(), std::get<ImageTarget>(recipe.target));
    typed.execute(recipe);
    json.execute(decoded);
    CHECK(typed.draft() == json.draft());
    CHECK(typed.compile().image == json.compile().image);
}

TEST_CASE("Forge compares the occupied pixels of wide and tall frames", "[forge]") {
    const auto horizontal = blankImage(65535, 1, Red);
    const auto vertical = blankImage(1, 65535, Red);
    const auto diff = compareImages(horizontal, vertical);
    CHECK(diff.pixels == 131068);
    CHECK(diff.bounds == Rectangle{{0, 0}, 65535, 65535});
    const auto indexed = ImageCompiler{}.compile(horizontal).image;
    const auto compiled = ImageCompiler{}.compile(vertical, {.original = &indexed, .resizeCanvas = true});
    CHECK(compiled.changedTransparencyFromOriginal == 131068);
}
