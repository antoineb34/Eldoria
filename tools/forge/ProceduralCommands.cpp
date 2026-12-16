#include "ProceduralCommands.h"

#include <cmath>
#include <iostream>

#include <nlohmann/json.hpp>

#include "QueryArguments.h"
#include "command/CommandWriter.h"
#include "graphics/image/PngReader.h"
#include "world/World.h"
#include "world/procedural/ProceduralTerrain.h"

namespace {
using namespace eld;
using namespace eld::forge;
using nlohmann::json;

json rasterRecipe(std::span<char*> args) {
    if (args.size()<6 || args.size()>7) {
        throw ForgeError(ErrorKind::Recipe,"Usage: raster-recipe PNG height|mask|luma-mask X Y PLANE ZERO_TICKS|THRESHOLD [SELECTION]");
    }
    const auto x = queryNumber<int>(args[2],0,16383);
    const auto y = queryNumber<int>(args[3],0,16383);
    const auto plane = queryNumber<int>(args[4],0,3);
    const auto image = graphics::PngReader{}.read(std::filesystem::path(args[0]));
    WorldCommand command;
    WorldArea area;
    const std::string_view mode(args[1]);
    if (mode=="height" && args.size()==6) {
        auto typed = importHeightmap(image,x,y,plane,queryNumber<int>(args[5],0,1020));
        area = typed.area;
        command = std::move(typed);
    } else if ((mode=="mask" || mode=="luma-mask") && args.size()==7) {
        auto typed = importLayoutMask(image,x,y,plane,queryNumber<std::uint8_t>(args[5],1,255),args[6],
            mode=="mask" ? LayoutMaskChannel::Alpha : LayoutMaskChannel::Grayscale);
        area = typed.area;
        command = std::move(typed);
    } else throw ForgeError(ErrorKind::Recipe,"Height needs a zero tick offset; mask needs an alpha threshold and selection name");

    WorldTarget target;
    for (int east=area.x/64; east<=(area.x+area.width-1)/64; ++east) {
        for (int north=area.y/64; north<=(area.y+area.height-1)/64; ++north) {
            target.regions.push_back(*world::World::regionId({east,north}));
        }
    }
    const auto first = worldRasterSample(area,0,0,mode=="height");
    return {{"recipe",json::parse(CommandWriter{}.write({std::move(target),{std::move(command)}}))},
            {"top_left_sample",{first.x,first.y}},
            {"origin_southwest",{x,y}},{"shape",{area.width,area.height}},{"source_plane",plane},
            {"pixels_per_tile",1},{"row_zero","north"},{"mode",mode}};
}

json referenceMap(std::span<char*> args) {
    if (args.size()!=8) {
        throw ForgeError(ErrorKind::Recipe,"Usage: reference-map IMAGE_WIDTH IMAGE_HEIGHT X Y WORLD_WIDTH WORLD_HEIGHT COLUMN ROW");
    }
    const auto columns = queryNumber<int>(args[0],1,65535);
    const auto rows = queryNumber<int>(args[1],1,65535);
    const auto x = queryNumber<int>(args[2],0,16383);
    const auto y = queryNumber<int>(args[3],0,16383);
    const auto width = queryNumber<double>(args[4],.001,16384-x);
    const auto height = queryNumber<double>(args[5],.001,16384-y);
    const auto column = queryNumber<int>(args[6],0,columns-1);
    const auto row = queryNumber<int>(args[7],0,rows-1);
    const auto east = x+width*(column+.5)/columns;
    const auto north = y+height*(rows-row-.5)/rows;
    const auto tileX = static_cast<int>(std::floor(east)), tileY = static_cast<int>(std::floor(north));
    return {{"pixel",{column,row}},{"world",{east,north}},{"tile",{tileX,tileY}},
            {"region",*world::World::regionId({tileX/64,tileY/64})},
            {"tile_per_pixel",{width/columns,height/rows}}};
}

}

std::optional<int> runProceduralCommands(std::string_view action, std::span<char*> args) {
    if (action != "raster-recipe" && action != "reference-map") return std::nullopt;
    const auto result = action == "raster-recipe" ? rasterRecipe(args) : referenceMap(args);
    std::cout << result.dump(2) << '\n';
    return 0;
}
