#include <catch2/catch_test_macros.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "image/ImageSession.h"
#include "image/IndexedImageEncoder.h"
#include "image/PngReader.h"

namespace {

using namespace eld::assets::image;
using namespace eld::forge;
using namespace eld::graphics;
using eld::test::CacheFixture;

constexpr Rgba Red{255,0,0,255}, Green{0,255,0,255}, Blue{0,0,255,255};
const ImageTarget Sprite = BlankImage{2,1,Red,NewSprite{SpriteArchive::Media,"strip.dat"}};

ImageCommand edit(ImageOperation operation) {
    return {std::move(operation)};
}

void installGroup(const CacheFixture& fixture, const IndexedImage& indexed) {
    constexpr auto raw = eld::binary::CompressionType::None;
    auto config = fixture.cache().open(eld::cache::IndexId::Config);
    for (int i = 0; i < 4; ++i) REQUIRE(config.create({{9}, raw}) == i);
    const auto payload = IndexedImageEncoder{}.encode(indexed);
    const eld::archive::ArchiveWriter media{{
        {eld::archive::hashName("index.dat"), payload.index},
        {eld::archive::hashName("strip.dat"), payload.data}
    }};
    REQUIRE(config.create({media.serialize(), raw}) == 4);
}

}

TEST_CASE("Sprite frame selection, duplication and reordering replay the displayed pixels", "[forge][sprite-tools]") {
    const CacheFixture fixture;
    const CommandSequence actions{Sprite, {
        edit(DuplicateFrame{}),
        edit(Fill{"all", Blue}),
        edit(SelectSpriteFrame{1,2}),
        edit(PencilStroke{"all", {{1,0}}, Green}),
        edit(DuplicateFrame{}),
        edit(Fill{"all", Green}),
        edit(ReorderFrames{{2,0,1}})
    }};
    ImageSession manual(fixture.cache(), Sprite);
    for (const auto& command : actions.commands) manual.execute(std::get<ImageCommand>(command));
    ImageSession replay(fixture.cache(), Sprite);
    const auto json = CommandWriter{}.write(actions);
    const auto canonical = CommandReader{}.read(json);
    CHECK(CommandWriter{}.write(canonical) == json);
    replay.execute(canonical);

    CHECK(replay.activeFrame() == 1);
    CHECK(replay.fixedFrameCount() == 0);
    REQUIRE(replay.previewFrameCount() == 3);
    CHECK(replay.previewFrame(0) == RgbaImage{2,1,{Red,Green}});
    CHECK(replay.previewFrame(1) == RgbaImage{2,1,{Blue,Blue}});
    CHECK(replay.previewFrame(2) == RgbaImage{2,1,{Green,Green}});
    CHECK(replay.sample({0,0}) == Blue);
    CHECK(replay.compare().pixels == 2);
    CHECK(replay.preview({PreviewKind::Original}).pixels == RgbaImage{2,1,{Red,Red}});
    const auto sheet = replay.preview({PreviewKind::Sheet}).pixels;
    REQUIRE(sheet.width == 9);
    CHECK(sheet.pixels[0] == Red);
    CHECK(sheet.pixels[1] == Green);
    CHECK(sheet.pixels[3] == Blue);
    CHECK(sheet.pixels[6] == Green);
    const auto compiled = replay.compile();
    CHECK(compiled.image == manual.compile().image);
    CHECK(compiled.originalColours == 3);
    CHECK(compiled.resultingColours == 3);
    for (std::uint16_t i = 0; i < 3; ++i)
        CHECK(ImageBuilder{}.build(compiled.image, ImageBounds::Frame, i) == replay.previewFrame(i));

    const auto output = fixture.root() / "current.png";
    replay.exportPng(output);
    CHECK(PngReader{}.read(output) == replay.previewFrame(1));
    REQUIRE(replay.undo());
    CHECK(replay.previewFrameCount() == 1);
    CHECK(replay.activeFrame() == 0);
    CHECK(replay.sample({0,0}) == Red);
    CHECK_FALSE(replay.undo());
    REQUIRE(replay.redo());
    CHECK(replay.compile().image == compiled.image);
    replay.execute(edit(SelectSpriteFrame{0}));
    CHECK(replay.compare().pixels == 0);
}

TEST_CASE("Sprite masks and frame switches are scoped and rejected batches leave history intact", "[forge][sprite-tools]") {
    const CacheFixture fixture;
    ImageSession sprite(fixture.cache(), Sprite);
    sprite.execute(edit(DuplicateFrame{}));
    sprite.execute({Selection{"left", Rectangle{{0,0},1,1}}});
    sprite.execute(edit(SelectSpriteFrame{1}));
    CHECK(sprite.selections().empty());
    REQUIRE(sprite.undo());
    CHECK(sprite.selections().at("left").count == 1);
    const CommandSequence broken{Sprite, {
        edit(Fill{"left", Blue}), edit(SelectSpriteFrame{1}), edit(Fill{"all", Green}), edit(ReorderFrames{{0,0}})
    }};
    CHECK_THROWS_AS(sprite.execute(broken), ForgeError);
    CHECK_THROWS_AS(sprite.execute(edit(SelectSpriteFrame{2})), ForgeError);
    CHECK_THROWS_AS(sprite.execute(edit(ReorderFrames{{0}})), ForgeError);
    CHECK(sprite.activeFrame() == 0);
    CHECK(sprite.selections().contains("left"));
    CHECK(sprite.sample({0,0}) == Red);
    CHECK(sprite.previewFrame(1).pixels.front() == Red);
    REQUIRE(sprite.redo());
    CHECK(sprite.activeFrame() == 1);
    CHECK(sprite.selections().empty());
    sprite.rollback();
    CHECK(sprite.previewFrameCount() == 1);
    CHECK_FALSE(sprite.undo());

    ImageSession texture(fixture.cache(), BlankImage{1,1,Red,NewTexture{}});
    CHECK_FALSE(texture.editableFrame(0));
    CHECK_THROWS_AS(texture.execute(edit(SelectSpriteFrame{0})), ForgeError);
    CHECK_THROWS_AS(texture.execute(edit(DuplicateFrame{})), ForgeError);
    CHECK_THROWS_AS(texture.execute(edit(ReorderFrames{{0}})), ForgeError);
}

TEST_CASE("Published sibling slots stay fixed while appended frames can be reordered and committed", "[forge][sprite-tools]") {
    const CacheFixture fixture;
    const IndexedImage source{4,4,{0,0xff0000,0x00ff00}, {
        {0,0,1,1,PixelOrder::RowMajor,{2}},
        {1,1,2,2,PixelOrder::ColumnMajor,{1,0,2,1}}
    }};
    installGroup(fixture,source);
    const SpriteTarget target{SpriteArchive::Media,1,1};
    ImageSession sprite(fixture.cache(), target);
    REQUIRE(sprite.fixedFrameCount() == 2);
    CHECK(sprite.activeFrame() == 1);
    CHECK_FALSE(sprite.editableFrame(0));
    CHECK(sprite.editableFrame(1));
    CHECK_FALSE(sprite.editableFrame(2));
    CHECK_THROWS_AS(sprite.execute(edit(SelectSpriteFrame{0})), ForgeError);
    CHECK_THROWS_AS(sprite.execute(edit(ReorderFrames{{1,0}})), ForgeError);
    sprite.execute(edit(DuplicateFrame{}));
    REQUIRE(sprite.editableFrame(2));
    CHECK_THROWS_AS(sprite.execute(edit(SelectSpriteFrame{2})), ForgeError);
    CHECK_THROWS_AS(sprite.execute(edit(SelectSpriteFrame{2,2})), ForgeError);
    sprite.execute(edit(SelectSpriteFrame{2,3}));
    sprite.execute(edit(Fill{"all", Blue}));
    sprite.execute(edit(DuplicateFrame{}));
    sprite.execute(edit(Fill{"all", Green}));
    sprite.execute(edit(ReorderFrames{{0,1,3,2}}));
    CHECK(sprite.activeFrame() == 2);
    CHECK(sprite.sample({0,0}) == Blue);
    const auto preview = sprite.compile().image;
    REQUIRE(preview.frames.size() == 4);
    CHECK(preview.frames[0] == source.frames[0]);
    CHECK(preview.frames[1] == source.frames[1]);
    CHECK(preview.frames[2].order == PixelOrder::ColumnMajor);
    CHECK(preview.frames[3].offsetX == 1);
    CHECK(preview.frames[3].offsetY == 1);
    for (std::uint16_t i = 0; i < 4; ++i)
        CHECK(ImageBuilder{}.build(preview,ImageBounds::Frame,i) == sprite.previewFrame(i));
    CHECK(std::get<SpriteTarget>(sprite.commit().identity) == target);
    CHECK(sprite.fixedFrameCount() == 4);
    CHECK(sprite.activeFrame() == 1);
    CHECK_FALSE(sprite.undo());
    const SpriteStore cold(fixture.cache(), SpriteArchive::Media);
    CHECK(cold.read(1)->indexed == preview);
}

TEST_CASE("New sprite layouts include all frame bounds in any order", "[forge][sprite-tools]") {
    const CacheFixture fixture;
    ImageSession sprite(fixture.cache(), Sprite);
    sprite.execute(edit(DuplicateFrame{}));
    sprite.execute(edit(SelectSpriteFrame{1}));
    sprite.execute(edit(Resize{1,3}));
    auto native = sprite.compile().image;
    REQUIRE(native.frames.size() == 2);
    CHECK(native.canvasWidth == 2);
    CHECK(native.canvasHeight == 3);
    sprite.execute(edit(ReorderFrames{{1,0}}));
    CHECK(sprite.draft().width == 2);
    const auto output = fixture.root() / "canvas.png";
    sprite.exportPng(output,ImageBounds::Canvas);
    CHECK(PngReader{}.read(output) == RgbaImage{2,3,{Red,Red,{},{},{},{}}});
    std::swap(native.frames[0],native.frames[1]);
    CHECK(sprite.compile().image == native);
    ImageCompileOptions options;
    options.layout = ImageFrameLayout{4,5,1,2};
    const auto layout = sprite.compile(options).image;
    CHECK(layout.canvasWidth == 4);
    CHECK(layout.frames[1].offsetX == 1);
    CHECK(layout.frames[1].offsetY == 2);
    options.layout = ImageFrameLayout{2,2,0,0};
    CHECK_FALSE(sprite.validate(options).valid());
}

TEST_CASE("Loss previews include inactive sprite frames and keep full colour pixels intact", "[forge][sprite-tools]") {
    const CacheFixture fixture;
    ImageSession sprite(fixture.cache(), Sprite);
    sprite.execute(edit(DuplicateFrame{}));
    sprite.execute(edit(SelectSpriteFrame{1}));
    auto strip = blankImage(256,1);
    for (unsigned i = 0; i < 256; ++i)
        strip.pixels[i] = {0,static_cast<std::uint8_t>(i),255,255};
    strip.pixels[0].alpha = 100;
    sprite.execute(edit(ReplaceRaster{strip}));
    sprite.execute(edit(SelectSpriteFrame{0}));
    CHECK_FALSE(sprite.validate().valid());
    ImageCompileOptions options;
    options.alphaThreshold = 128;
    CHECK_FALSE(sprite.validate(options).valid());
    options.palette = PalettePolicy::Quantize;
    const auto result = sprite.compile(options);
    REQUIRE(result.quantized);
    CHECK(result.originalColours == 256);
    CHECK(result.resultingColours == 254);
    CHECK(result.maxColourError > 0);
    CHECK(result.meanColourError > 0);
    CHECK(result.transparencyChanges == 1);
    CHECK(result.image.palette.size() == MaxIndexedImagePaletteSize);
    CHECK(sprite.preview({PreviewKind::Palette},options).pixels.width == 288);
    CHECK(sprite.previewFrame(1) == strip);
    CHECK(sprite.activeFrame() == 0);
    CHECK_FALSE(sprite.validate().valid());
}

TEST_CASE("Unedited sprite duplicates preserve shared palette indices and count every conversion", "[forge][sprite-tools]") {
    const CacheFixture fixture;
    ImageSession sprite(fixture.cache(), Sprite);
    sprite.execute(edit(DuplicateFrame{}));
    sprite.execute(edit(SelectSpriteFrame{1}));
    sprite.execute(edit(Fill{"all", {0,255,0,80}}));
    CommandSequence copies{Sprite,{}};
    for (int i = 0; i < 256; ++i) copies.commands.push_back(edit(DuplicateFrame{}));
    sprite.execute(copies);
    ImageCompileOptions options;
    options.alphaThreshold = 64;
    const auto result = sprite.compile(options);
    REQUIRE(result.image.frames.size() == 258);
    CHECK(result.transparencyChanges == 514);
    CHECK(result.image.frames.front() != result.image.frames.back());
    CHECK(result.image.frames[1] == result.image.frames.back());
    CHECK(result.image.palette.size() == 3);
    CHECK(result.warnings.size() == 1);
    REQUIRE(sprite.undo());
    CHECK(sprite.previewFrameCount() == 2);
}
