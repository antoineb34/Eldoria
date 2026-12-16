#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "font/FontStore.h"
#include "image/sprite/SpriteStore.h"
#include "image/title/TitleStore.h"
#include "midi/MidiStore.h"
#include "../support/CacheFixture.h"

namespace {

using Bytes = std::vector<std::uint8_t>;

Bytes titleArchive(std::uint8_t pixel) {
    eld::archive::ArchiveWriter writer;
    Bytes index(5);
    for (int i = 0; i < 256; ++i) {
        const Bytes glyph{0, 0, 0, 1, 0, 1, 0};
        index.insert(index.end(), glyph.begin(), glyph.end());
    }
    Bytes font(258, pixel);
    font[0] = font[1] = 0;
    using eld::archive::hashName;
    writer.add({hashName("title.dat"), {0xff, 0xd8, pixel, 0xff, 0xd9}});
    writer.add({hashName("logo.dat"), {0, 0, 0}});
    writer.add({hashName("index.dat"), std::move(index)});
    writer.add({hashName("q8_full.dat"), font});
    writer.add({hashName("unknown.dat"), std::move(font)});
    return writer.serialize(eld::archive::ArchiveCompression::None);
}

Bytes midi(std::uint8_t delta) {
    return {'M','T','h','d',0,0,0,6, 0,0,0,1,0,96,
            'M','T','r','k',0,0,0,4, delta,0xff,0x2f,0};
}

}

TEST_CASE("Title font, JPEG and sprite members have distinct immutable owners", "[integration]") {
    const eld::test::CacheFixture fixture;
    const auto cache = fixture.cache();
    auto store = cache.open(eld::cache::IndexId::Config);
    using eld::binary::CompressionType;
    REQUIRE(store.create({Bytes{0}, CompressionType::None}) == 0);
    REQUIRE(store.create({titleArchive(1), CompressionType::None}) == 1);

    eld::font::FontStore fonts(cache);
    eld::assets::image::TitleStore title(cache);
    eld::assets::image::SpriteStore sprites(cache, eld::assets::image::SpriteArchive::Title);
    CHECK(fonts.listIds() == std::vector<std::uint16_t>{3});
    CHECK(fonts.count() == 1);
    for (auto member : {0, 1, 2, 4}) {
        CHECK_FALSE(fonts.contains(member));
        CHECK_FALSE(fonts.find(member));
        CHECK_THROWS_AS(fonts.read(member), std::out_of_range);
    }
    const auto oldFont = fonts.read(3);
    CHECK(oldFont == fonts.read("q8_full.dat"));
    CHECK(oldFont == fonts.find(3));
    CHECK(oldFont->glyphs[0].alpha == Bytes{255});
    const auto oldJpeg = title.jpegBytes();
    CHECK(*oldJpeg == Bytes{0xff, 0xd8, 1, 0xff, 0xd9});
    const auto spriteMembers = sprites.list();
    REQUIRE(spriteMembers.size() == 2);
    CHECK(spriteMembers.front().id == 1);
    CHECK(spriteMembers.back().id == 4);

    store.update(1, {titleArchive(0), CompressionType::None});
    CHECK(fonts.read(3) == oldFont);
    CHECK(title.jpegBytes() == oldJpeg);
    fonts.refresh();
    title.refresh();
    CHECK(fonts.read(3)->glyphs[0].alpha == Bytes{0});
    CHECK(oldFont->glyphs[0].alpha == Bytes{255});
    CHECK(*title.jpegBytes() == Bytes{0xff, 0xd8, 0, 0xff, 0xd9});
    CHECK(*oldJpeg == Bytes{0xff, 0xd8, 1, 0xff, 0xd9});
}

TEST_CASE("MIDI refresh replaces decoded snapshots and preserves existing owners", "[integration]") {
    const eld::test::CacheFixture fixture;
    const auto cache = fixture.cache();
    auto store = cache.open(eld::cache::IndexId::Midi);
    using eld::binary::CompressionType;
    REQUIRE(store.create({midi(3), CompressionType::None}) == 0);
    eld::midi::MidiStore tracks(cache);
    CHECK(tracks.listIds() == std::vector<std::uint16_t>{0});
    CHECK(tracks.count() == 1);
    CHECK(tracks.contains(0));
    CHECK_FALSE(tracks.find(1));
    CHECK_THROWS_AS(tracks.read(1), std::out_of_range);

    const auto original = tracks.read(0);
    REQUIRE(original == tracks.find(0));
    CHECK(original->totalTicks == 3);
    store.update(0, {midi(9), CompressionType::None});
    CHECK(tracks.read(0) == original);
    tracks.refresh();
    CHECK(tracks.read(0) != original);
    CHECK(tracks.read(0)->totalTicks == 9);
    CHECK(original->totalTicks == 3);
}
