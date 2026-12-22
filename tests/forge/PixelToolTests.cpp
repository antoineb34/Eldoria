#include <algorithm>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "image/ImageSession.h"
#include "image/PngWriter.h"

namespace {

using namespace eld::forge;
using eld::graphics::Rgba;
using eld::graphics::RgbaImage;
using Json = nlohmann::json;

constexpr Rgba Ink{50, 128, 200, 255}, Paper{150, 150, 150, 255};

TEST_CASE("One sampled gesture makes a continuous reversible pencil or eraser stroke", "[forge][pixel-tools]") {
    const eld::test::CacheFixture cache;
    ImageSession session(cache.cache(), BlankImage{6, 4, Paper, NewTexture{}});
    const auto original = session.draft();
    const std::vector<Point> path{{0, 0}, {4, 2}, {4, 2}, {5, 0}, {5, 3}};
    session.execute(ImageCommand{ImageOperation{PencilStroke{"all", path, Ink}}});
    const RgbaImage painted{6, 4, {
        Ink,   Paper, Paper, Paper, Paper, Ink,
        Paper, Ink,   Ink,   Paper, Paper, Ink,
        Paper, Paper, Paper, Ink,   Ink,   Ink,
        Paper, Paper, Paper, Paper, Paper, Ink
    }};
    CHECK(session.draft() == painted);
    REQUIRE(session.undo());
    CHECK(session.draft() == original);
    CHECK_FALSE(session.undo());
    REQUIRE(session.redo());
    CHECK(session.draft() == painted);

    session.execute(ImageCommand{ImageOperation{EraseStroke{"all", {path.rbegin(), path.rend()}}}});
    auto erased = painted;
    std::ranges::replace(erased.pixels, Ink, Rgba{});
    CHECK(session.draft() == erased);
    REQUIRE(session.undo());
    CHECK(session.draft() == painted);
    REQUIRE(session.redo());
    CHECK(session.draft() == erased);
}

TEST_CASE("Pixel brushes clip circular footprints at the edge and honor named masks", "[forge][pixel-tools]") {
    auto image = blankImage(4, 3);
    ImageSelections selections{{"left", selectPixels(image, Rectangle{{0, 0}, 2, 3})}};
    applyImageOperation(image, selections, PencilStroke{"left", {{0, 0}, {3, 0}}, Ink, 1});
    CHECK(image.pixels == std::vector<Rgba>{Ink, Ink, {}, {}, Ink, Ink, {}, {}, {}, {}, {}, {}});
    applyImageOperation(image, selections, EraseStroke{"left", {{0, 0}}, 1});
    CHECK(image.pixels == std::vector<Rgba>{{}, {}, {}, {}, {}, Ink, {}, {}, {}, {}, {}, {}});
    CHECK(selections.at("left").count == 6);
    const Rgba translucent{20, 25, 40, 50};
    applyImageOperation(image, selections, PencilStroke{"all", {{1, 1}, {1, 1}}, translucent});
    CHECK(image.pixels.at(5) == translucent);
}

TEST_CASE("Connected fill follows four neighbors with seed-relative RGBA tolerance", "[forge][pixel-tools]") {
    const Rgba close{151, 150, 150, 254}, far{152, 150, 150, 255}, faint{150, 150, 150, 253};
    RgbaImage image{4, 3, {
        Paper, close, far, Paper,
        faint, close, far, Paper,
        Paper, Ink,   close, Paper
    }};
    ImageSelections selections;
    applyImageOperation(image, selections, ConnectedFill{"all", {0, 0}, Ink, 1});
    CHECK(image.pixels == std::vector<Rgba>{
        Ink,   Ink, far, Paper,
        faint, Ink, far, Paper,
        Paper, Ink, close, Paper
    });

    image = blankImage(3, 2, Paper);
    selections.emplace("islands", selectPixels(image, BitmapMask{3, 2, {1, 0, 1, 1, 0, 1}}));
    applyImageOperation(image, selections, ConnectedFill{"islands", {0, 0}, Ink, 255});
    CHECK(image.pixels == std::vector<Rgba>{Ink, Paper, Paper, Ink, Paper, Paper});
    const auto before = image;
    applyImageOperation(image, selections, ConnectedFill{"islands", {1, 0}, {}, 255});
    CHECK(image == before);
}

TEST_CASE("Invalid strokes and flood seeds fail before painting or recording history", "[forge][pixel-tools]") {
    const auto original = blankImage(65535, 1, Paper);
    auto image = original;
    ImageSelections selections;
    const std::vector<ImageOperation> invalid{
        PencilStroke{"all", {}, Ink}, EraseStroke{"all", std::vector<Point>(MaxStrokePoints + 1)},
        PencilStroke{"all", {{0, 0}, {20, 0}, {65535, 0}}, Ink},
        EraseStroke{"all", {{0, 0}}, 32},
        PencilStroke{"all", {{0, 0}, {65534, 0}}, Ink, MaxStrokeRadius},
        EraseStroke{"gone", {{0, 0}}}, ConnectedFill{"all", {0, 1}, Ink},
        ConnectedFill{"gone", {0, 0}, Ink}
    };
    const eld::test::CacheFixture cache;
    ImageSession session(cache.cache(), BlankImage{65535, 1, Paper, NewTexture{}});
    for (const auto& operation : invalid) {
        CHECK_THROWS_AS(applyImageOperation(image, selections, operation), ForgeError);
        CHECK(image == original);
        CHECK_THROWS_AS(session.execute(ImageCommand{operation}), ForgeError);
    }
    CHECK_FALSE(session.undo());
    CHECK(session.draft() == original);
}

TEST_CASE("Typed paint and recipe replay match pixels, PNG output and the compiled palette",
          "[forge][pixel-tools][forge-catalogue]") {
    const eld::test::CacheFixture cache;
    const ImageTarget target = BlankImage{5, 3, Paper, NewTexture{}};
    const auto commands = Json::parse(R"([
        {"type":"select_rectangle","save_as":"mask","bounds":[0,0,4,3]},
        {"type":"pencil","selection":"mask","points":[[0,1],[4,1]],"colour":[50,128,200,255]},
        {"type":"erase","points":[[2,1]],"radius":1},
        {"type":"connected_fill","selection":"mask","seed":[2,0],"colour":[150,150,150,255],"tolerance":0}
    ])");
    const auto recipe = CommandReader{}.readCommands(target, commands);
    const auto encoded = CommandWriter{}.write(recipe);
    const auto decoded = CommandReader{}.read(encoded);
    CHECK(CommandWriter{}.write(decoded) == encoded);
    ImageSession typed(cache.cache(), target), replay(cache.cache(), target);
    typed.execute(ImageCommand{Selection{"mask", Rectangle{{0, 0}, 4, 3}}});
    typed.execute(ImageCommand{ImageOperation{PencilStroke{"mask", {{0, 1}, {4, 1}}, Ink}}});
    typed.execute(ImageCommand{ImageOperation{EraseStroke{"all", {{2, 1}}, 1}}});
    typed.execute(ImageCommand{ImageOperation{ConnectedFill{"mask", {2, 0}, Paper}}});
    replay.execute(decoded);
    auto expected = blankImage(5, 3, Paper);
    expected.pixels.at(5) = Ink;
    CHECK(typed.draft() == expected);
    CHECK(replay.draft() == expected);
    CHECK(replay.compile().image == typed.compile().image);
    CHECK(eld::graphics::PngWriter{}.encode(replay.draft()) == eld::graphics::PngWriter{}.encode(typed.draft()));
    REQUIRE(replay.undo());
    CHECK(replay.draft() == blankImage(5, 3, Paper));
}

TEST_CASE("Paint recipes reject malformed samples and undeclared fields", "[forge][pixel-tools]") {
    const ImageTarget target = BlankImage{2, 2, Paper, NewTexture{}};
    for (const auto& command : Json::parse(R"([
        {"type":"pencil","points":[],"colour":[1,2,3,4]},
        {"type":"pencil","points":[[1,0]],"colour":[1,2,3]},
        {"type":"erase","points":[[0,0]],"colour":[1,2,3,255]},
        {"type":"erase","points":[[0,1.5]]},
        {"type":"erase","points":[[0,-1]]},
        {"type":"erase","points":[[0,0]],"radius":32},
        {"type":"connected_fill","seed":[0,0],"colour":[1,2,3,4],"tolerance":256}
    ])")) {
        INFO(command.dump());
        CHECK_THROWS_AS(CommandReader{}.readCommands(target, Json::array({command})), ForgeError);
    }
}

}
