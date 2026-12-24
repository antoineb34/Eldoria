#include "CatalogueCommands.h"

#include <algorithm>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "QueryArguments.h"
#include "command/CommandCatalogue.h"
#include "session/Validation.h"

namespace {
using namespace eld::forge;
using nlohmann::json;
using Index = std::map<std::string,const json*>;

[[noreturn]] void usage() {
    throw ForgeError(ErrorKind::Recipe,
        "Usage: forge catalogue [find TERMS... [--offset N] | show KEY]. Try find river bank or show world.set_shape.");
}

// All entries point into one immutable catalogue. The search vocabulary ranks
// existing descriptors only. No separate table of legal flags or command types.
Index indexEntries(const json& catalogue) {
    Index index;
    for (const auto& entry : catalogue.at("commands")) {
        const auto family = entry.at("family").get<std::string>() + ".";
        const auto name = entry.at("name").get<std::string>();
        index.emplace(name.starts_with(family) ? name : family + name, &entry);
    }
    for (const auto& [name,info] : catalogue.at("actions").items()) {
        auto key = name.starts_with("live ") ? name : "cli." + name;
        std::ranges::replace(key, ' ', '.');
        index.emplace(key, &info);
        for (const auto* section : {"operations","queries","item_commands"}) {
            if (info.contains(section))
                for (const auto& [child,entry] : info.at(section).items())
                    index.emplace(key + "." + child, &entry);
        }
    }
    for (const auto& [name,fields] : catalogue.at("definition_fields").items())
        index.emplace("fields." + name, &fields);
    for (const auto& [name,capabilities] : catalogue.at("asset_capabilities").items())
        index.emplace("capability." + name, &capabilities);
    return index;
}

std::string lower(std::string text) {
    for (auto& c : text) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return text;
}

std::string keywords(const std::string& key) {
    static const std::map<std::string,std::string> aliases{
        {"model.organic","organic tree birch branches trunk rock boulder crown foliage sweep tapered irregular"},
        {"live.inspect.contour","shoreline dry run winding road river contour"},
        {"live.inspect.audit","floating buried clash collision overlap contact scenery audit"},
        {"live.preview_set","scene staging link temporary preview dependencies"},
        {"world.grade_corridor","winding contour river water pond lake bank shore road path bridge crossing ramp trail creek stream slope valley"},
        {"world.terrain_profile","terrain cliffs cliff hills hill mountain noise landscape valley ridge slope relief"},
        {"world.scatter","forest trees rock foliage vegetation grove cluster spacing density biome"},
        {"world.select_layout_mask","edge contour path snow mask transition coastline shoreline"},
        {"world.stamp_heightmap","raster elevation height cliff map mountain overflow"},
        {"world.paint_underlay","base terrain colour color ground floor grass"},
        {"world.paint_overlay","edge contour path river road bank snow border sand"},
        {"world.set_shape","edge contour diagonal river road trail path bank coast shore snow transition jagged"},
        {"world.rotate_surface","edge contour diagonal river road trail path bank coast shore snow transition jagged"},
        {"world.place_assembly","fence bridge cottage settlement building prefab village row path structure"},
        {"world.set_flags","collision block walkable water clipping"},
        {"world.place","scenery place object location furniture prop"},
        {"model.deform","organic bend twist taper silhouette square boxy trunk roof shape sculpt"},
        {"model.bevel_faces","organic silhouette edges chamfer square boxy roof"},
        {"model.bridge_loops","loft profile rings curved taper silhouette trunk"},
        {"model.extrude","extend outward eave roof wall silhouette"},
        {"model.select_geometry","pick vertex face edge bounds"},
        {"model.retexture","texture material apply paint uv"},
        {"model.flip_normals","winding invisible culling inside exterior reversed orientation facing"},
        {"model.project_uv","texture seam mapping stretch diagonal"},
        {"live.project.list","search find discover browse lookup assets trees props scenery"},
        {"live.project.uses","dependencies reference impact model scenery"},
        {"live.asset.new","new create map region independent claim draft"},
        {"live.open","open existing map regions independent claims"},
        {"live.status","agent compact occupied claims ownership capacity handoff stale revision generation recovery"},
        {"live.request_handoff","ownership conflict permission transfer"},
        {"live.save_document","save checkpoint recovery backup"},
        {"live.discard_document","restore checkpoint recovery"},
        {"live.abandon_document","release claims remove permanent"},
        {"live.batch","bulk oversized command arguments large transactions"},
        {"live.inspect.regions","map boundary seam claims dirty"},
        {"live.inspect.path","seam route collision walking blocked reachability"},
        {"live.inspect.tile","seam collision elevation underlay overlay blocked walkable"},
        {"live.inspect.validate","validation encoding error blocked"},
        {"live.inspect.model_native","conversion rounding palette encoding collapsed mapping limit quantization"},
        {"live.capture","image picture screenshot camera render scenery visual preview seam"},
        {"live.playtest.capture","screenshot inventory icon gameplay camera"}
    };
    const auto found = aliases.find(key);
    return found == aliases.end() ? "" : found->second;
}

std::string summary(const std::string& key,const json& info) {
    if (key.starts_with("fields.")) return "Definition fields and defaults";
    if (key.starts_with("capability.")) return "Supported asset actions and limitations";
    for (const auto* field : {"constraints","output","effect"}) {
        if (info.contains(field) && info.at(field).is_string()) {
            auto text = info.at(field).get<std::string>();
            if (text.empty()) continue;
            if (text.size() > 144) {
                const auto boundary = text.rfind(' ',140);
                if (boundary != std::string::npos) text = text.substr(0,boundary) + (boundary > 0 && text[boundary-1] == '.' ? "" : "...");
            }
            return text;
        }
    }
    return key;
}

json findEntries(const Index& index, std::span<char*> args) {
    std::vector<std::string> terms;
    std::size_t offset = 0;
    constexpr std::size_t pageSize = 16;
    for (std::size_t i=0;i<args.size();++i) {
        const std::string_view arg(args[i]);
        if (arg.starts_with("--")) {
            if (arg != "--offset" || i+2 != args.size()) usage();
            offset = queryNumber<std::size_t>(args[++i]);
            break;
        }
        std::istringstream words(args[i]);
        for (std::string word; words >> word;) {
            if (word.size() > 128 || terms.size() >= 24) usage();
            terms.push_back(lower(word));
        }
    }
    if (terms.empty()) usage();
    std::vector<std::pair<int,std::string>> ranked;
    for (const auto& [key,info] : index) {
        if (key.starts_with("cli.") && !info->value("enabled",true)) continue;
        const auto hints = " " + keywords(key) + " ";
        const auto text = key.starts_with("fields.") || key.starts_with("capability.") ? lower(info->dump()) :
            lower(summary(key,*info) + " " + info->value("output","") + " " +
            info->value("constraints","") + " " +
            (info->contains("parameters") ? info->at("parameters").dump() : ""));
        int score = 0;
        for (const auto& term : terms) {
            if (key == term || key.ends_with("." + term)) score += 32;
            else if (hints.find(" " + term + " ") != std::string::npos) score += 16;
            else if (key.find(term) != std::string::npos) score += 8;
            else if (text.find(term) != std::string::npos) ++score;
        }
        if (score > 0) ranked.emplace_back(-score,key);
    }
    std::ranges::sort(ranked);
    auto matches = json::array();
    offset = std::min(offset, ranked.size());
    const auto end = std::min(offset + pageSize, ranked.size());
    for (auto i=offset;i<end;++i) {
        const auto& key = ranked[i].second;
        matches.push_back({{"key",key},{"summary",summary(key,*index.at(key))}});
    }
    return {{"matches",std::move(matches)},{"total",ranked.size()},
            {"next_offset",end < ranked.size() ? json(end) : json(nullptr)},
            {"hint","Use forge catalogue show KEY for the complete descriptor."}};
}

} // namespace

int runCatalogueCommands(std::span<char*> arguments) {
    const auto catalogue = CommandCatalogue{}.document();
    if (arguments.empty()) {
        std::cout << catalogue.dump(2) << '\n';
        return 0;
    }
    const auto entries = indexEntries(catalogue);
    const std::string_view mode(arguments.front());
    if (mode == "show" && arguments.size()==2) {
        const auto it = entries.find(arguments[1]);
        if (it == entries.end())
            throw ForgeError(ErrorKind::Recipe, "Unknown catalogue key. Use forge catalogue find TERMS to list matching keys.");
        std::cout << it->second->dump(2) << '\n';
    } else if (mode == "find") {
        std::cout << findEntries(entries, arguments.subspan(1)).dump() << '\n';
    } else usage();
    return 0;
}
