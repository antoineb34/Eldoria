#include "command/CommandCatalogue.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <map>

#include <nlohmann/json.hpp>

#include "definition/DefinitionFields.h"
#include "session/Validation.h"

namespace eld::forge {
namespace {

using Json = nlohmann::json;

struct Signature {
    std::string_view family, name;
    std::string_view required, optional = "{}";
    std::string_view constraints;
};

// Parameter examples also define the allowed keys. The typed reader still owns value,
// cross-field and bounds validation. An empty optional example denotes no property.
constexpr Signature Signatures[] = {
    {"image","select_all",R"({"save_as":"detail"})"},
    {"image","select_rectangle",R"({"save_as":"detail","bounds":[0,0,2,2]})"},
    {"image","select_ellipse",R"({"save_as":"detail","bounds":[0,0,2,2]})"},
    {"image","select_polygon",R"({"save_as":"detail","points":[[0,0],[1,0],[0,1]]})","{}","At most 4096 points"},
    {"image","select_colour",R"({"save_as":"detail","colour":[1,2,3,255]})",R"({"tolerance":0})","Exact matching rejects tolerance"},
    {"image","select_range",R"({"save_as":"detail","colour":[1,2,3,255],"tolerance":10})"},
    {"image","select_connected",R"({"save_as":"detail","seed":[0,0],"tolerance":10})"},
    {"image","select_mask",R"({"save_as":"detail","width":2,"height":1,"bits":"10"})","{}","Exactly width times height bits"},
    {"image","fill",R"({"colour":[20,86,204,255]})",R"({"selection":"all"})"},
    {"image","replace_colour",R"({"from":[1,2,3,255],"to":[2,3,4,255]})",R"({"selection":"all","tolerance":0})"},
    {"image","hue_shift",R"({"degrees":20})",R"({"selection":"all"})"},
    {"image","saturation",R"({"amount":0.2})",R"({"selection":"all"})"},
    {"image","brightness",R"({"amount":0.2})",R"({"selection":"all"})"},
    {"image","contrast",R"({"amount":0.2})",R"({"selection":"all"})"},
    {"image","crop",R"({"bounds":[0,0,2,2]})"},
    {"image","resize",R"({"width":2,"height":2})",R"({"filter":"nearest"})","Filter is nearest or bilinear"},
    {"image","rotate",R"({"quarter_turns":1})"},
    {"image","flip_horizontal","{}"},
    {"image","flip_vertical","{}"},
    {"image","duplicate_frame","{}","{}","Requires a sprite group"},
    {"image","blit",R"({"origin":[0,0],"width":1,"height":1,"pixels":[[20,86,204,255]]})","{}","Exactly width times height RGBA8 pixels"},
    {"image","replace_image",R"({"width":1,"height":1,"pixels":[[20,86,204,255]]})","{}","Exactly width times height RGBA8 pixels"},
    {"image","apply_mask",R"({"selection":"detail"})"},
    {"image","reorder_frames",R"({"order":[0,1]})","{}","Permutation of a new sprite group's frames"},
    {"model","primitive",R"({"kind":"cube","name":"mesh"})",R"({"size":[2,2,2],"segments":8,"rings":8})","Kinds are cube, plane, sphere, cylinder, cone, torus"},
    {"model","select_geometry",R"({"save_as":"faces","mesh":"mesh","element":"face","query":{"type":"all"}})","{}","Named geometry references also accept numeric IDs"},
    {"model","translate",R"({"selection":"faces","offset":[1,0,0]})"},
    {"model","rotate",R"({"selection":"faces","degrees":[0,90,0]})",R"({"pivot":[0,0,0]})"},
    {"model","scale",R"({"selection":"faces","factors":[2,2,2]})",R"({"pivot":[0,0,0]})"},
    {"model","mirror",R"({"selection":"faces","axis":0})",R"({"pivot":0})"},
    {"model","align",R"({"selection":"faces","axis":1,"position":0})"},
    {"model","set_node_transform",R"({"node":1,"position":[0,0,0],"degrees":[0,90,0],"scale":[1,1,1]})"},
    {"model","extrude",R"({"selection":"faces","offset":[0,2,0]})"},
    {"model","inset",R"({"selection":"faces","fraction":0.1})"},
    {"model","subdivide",R"({"selection":"faces"})"},
    {"model","triangulate",R"({"selection":"faces"})"},
    {"model","delete_faces",R"({"selection":"faces"})"},
    {"model","flip_normals",R"({"selection":"faces"})"},
    {"model","recalculate_normals",R"({"selection":"faces"})"},
    {"model","fill_face",R"({"mesh":"mesh","loop":[1,2,3]})"},
    {"model","bridge_loops",R"({"mesh":"mesh","first":[1,2,3],"second":[4,5,6]})"},
    {"model","split_edges",R"({"selection":"edges"})",R"({"fraction":0.5})"},
    {"model","dissolve_edge",R"({"selection":"edges"})"},
    {"model","weld_vertices",R"({"selection":"vertices","survivor":1})",R"({"max_distance":0.5})"},
    {"model","collapse_edge",R"({"selection":"edges","survivor":1})"},
    {"model","bevel_faces",R"({"selection":"faces","inset":0.1,"depth":0.2})"},
    {"model","loop_cut",R"({"selection":"edges"})"},
    {"model","boolean",R"({"kind":"union","first":"mesh","second":"other","name":"result"})",R"({"keep_inputs":false})","Closed meshes, union, difference or intersection"},
    {"model","create_material",R"({"name":"paint","color":[0.1,0.5,0.2]})",R"({"opacity":1})"},
    {"model","assign_material",R"({"selection":"faces","material":"paint"})"},
    {"model","recolor",R"({"selection":"faces","color":[0.1,0.5,0.2]})"},
    {"model","retexture",R"({"selection":"faces","texture":1,"prepare_native":true})","{}","Texture must resolve to a native ID; null removes it; prepare_native replaces tint and initializes unmapped native triangles"},
    {"model","duplicate_mesh",R"({"mesh":"mesh","name":"other"})"},
    {"model","merge_meshes",R"({"destination":"mesh","source":"other"})"},
    {"model","separate_faces",R"({"selection":"faces","name":"detail"})"},
    {"model","project_uv",R"({"selection":"faces","axis":2,"units_per_tile":2})"},
    {"model","unwrap_uv",R"({"selection":"faces"})",R"({"padding":0.05})"},
    {"model","transform_uv",R"({"selection":"faces","offset":[0,0],"scale":[1,1],"degrees":45})"},
    {"model","deform",R"({"selection":"vertices","kind":"bend","amount":0.5})",R"({"axis":1})","Kinds are bend, twist, taper, inflate, smooth"},
    {"model","decimate",R"({"mesh":"mesh","maximum_faces":10})"},
    {"model","animation_create_skeleton",R"({"name":"Rig"})"},
    {"model","animation_add_joint",R"({"skeleton":"Rig","name":"Child"})",R"({"parent":"Root","bind":{"position":[0,0,0],"rotation":[0,0,0,1],"scale":[1,1,1]}})"},
    {"model","animation_remove_joint",R"({"skeleton":"Rig","joint":"Child"})"},
    {"model","animation_reparent_joint",R"({"skeleton":"Rig","joint":"Child"})",R"({"parent":"Root"})"},
    {"model","animation_set_bind_transform",R"({"skeleton":"Rig","joint":"Child","bind":{"position":[0,0,0],"rotation":[0,0,0,1],"scale":[1,1,1]}})"},
    {"model","animation_bind_skin",R"({"node":"mesh","skeleton":"Rig"})"},
    {"model","animation_assign_weights",R"({"node":"mesh","vertices":"vertices","weights":[{"joint":"Root","weight":1}]})","{}","At most four influences"},
    {"model","animation_create_clip",R"({"name":"Motion"})"},
    {"model","animation_duplicate_clip",R"({"clip":"Motion","name":"Copy"})"},
    {"model","animation_set_duration",R"({"clip":"Motion","seconds":1})","{}","Null derives duration from keyframes"},
    {"model","animation_add_track",R"({"track":{"clip":"Motion","node":"Root","property":"translation"},"interpolation":"step"})"},
    {"model","animation_set_interpolation",R"({"track":{"clip":"Motion","node":"Root","property":"translation"},"interpolation":"linear"})"},
    {"model","animation_remove_track",R"({"track":{"clip":"Motion","node":"Root","property":"translation"}})"},
    {"model","animation_add_keyframe",R"({"track":{"clip":"Motion","node":"Root","property":"translation"},"key":{"time":0,"value":[0,0,0,0]}})"},
    {"model","animation_set_keyframe_value",R"({"track":{"clip":"Motion","node":"Root","property":"translation"},"key":{"time":0,"value":[0,0,0,0]}})"},
    {"model","animation_remove_keyframe",R"({"track":{"clip":"Motion","node":"Root","property":"translation"},"seconds":0})"},
    {"model","animation_move_keyframe",R"({"track":{"clip":"Motion","node":"Root","property":"translation"},"from":0,"to":0.2})"},
    {"frame_set","insert_slot",R"({"slot":0,"transform_type":1,"groups":[0]})","{}","Transform types 0 through 5"},
    {"frame_set","remove_slot",R"({"slot":0})"},
    {"frame_set","set_transform_type",R"({"slot":0,"transform_type":1})"},
    {"frame_set","assign_groups",R"({"slot":0,"groups":[0]})"},
    {"frame_set","create_frame",R"({"id":1,"delay":2})"},
    {"frame_set","duplicate_frame",R"({"source":1,"id":2})"},
    {"frame_set","delete_frame",R"({"id":2})"},
    {"frame_set","set_delay",R"({"id":1,"delay":5})"},
    {"frame_set","copy_transforms",R"({"source":1,"target":2})"},
    {"frame_set","set_transform",R"({"id":1,"slot":0,"components":[2,0,0]})","{}","Components are native signed-smart integers"},
    {"frame_set","remove_transform",R"({"id":1,"slot":0})"},
    {"definition","definition.set",R"({"fields":{}})","{}","Fields use the selected definition family's schema"},
    {"world","select_tiles|select_corners|select_area",R"({"save_as":"yard","area":{"x":5214,"y":5174,"width":2,"height":2}})",R"({"region":20816,"plane":0,"definition":1,"ids":[1]})"},
    {"world","select_locations",R"({"save_as":"yard","area":{"x":5214,"y":5174,"width":2,"height":2}})",R"({"region":20816,"plane":0,"definition":1,"ids":[1]})","Explicit ids are an alternative to area and filters"},
    {"world","select_region",R"({"save_as":"yard","region":20816})",R"({"area":{"x":5214,"y":5174,"width":2,"height":2},"plane":0,"definition":1,"ids":[1]})"},
    {"world","raise|lower|flatten|smooth|noise|erode|set_height","{}",R"({"area":{"x":5214,"y":5174,"width":2,"height":2},"plane":0,"selection":"yard","center":[5214,5174],"strength":1,"height":1,"height_ticks":16,"radius":1,"falloff":"linear","seed":1,"iterations":1,"talus_ticks":2})","Choose one sampling method. Falloff is constant, linear or smooth. Height or height_ticks, in 0–1020 ticks."},
    {"world","terrain_stroke",R"({"plane":0,"operation":"raise","radius":3,"strength":0.125,"falloff":"smooth","dabs":[[5214.5,5174.5]]})",R"({"height_ticks":32,"constrain_height":true})","Raise, lower, flatten or smooth. One ordered brush stroke; 1..4096 dabs. Optional native height constraints."},
    {"world","paint_underlay|paint_overlay|clear_surface|set_shape|rotate_surface|set_flags","{}",R"({"area":{"x":5214,"y":5174,"width":2,"height":2},"plane":0,"selection":"yard","value":1})","Provide an area or existing selection"},
    {"world","place",R"({"definition":1,"anchor":[5214,5174,0]})",R"({"shape":10,"rotation":0})"},
    {"world","remove|ungroup",R"({"selection":"yard"})",R"({"origin":[5214,5174,0],"destination":[5215,5174,0],"turns":0,"group":"group"})"},
    {"world","move|rotate|duplicate",R"({"selection":"yard","origin":[5214,5174,0]})",R"({"destination":[5215,5174,0],"turns":0,"group":"group"})"},
    {"world","group",R"({"selection":"yard","origin":[5214,5174,0],"group":"group"})",R"({"destination":[5215,5174,0],"turns":0})"},
    {"world","scatter",R"({"area":{"x":5214,"y":5174,"width":8,"height":8},"definitions":[1]})",R"({"seed":0,"count":1,"spacing":1,"shape":10,"constraints":{"minimum":1,"rotations":[0,1,2,3],"max_slope_ticks":8,"cluster_tiles":12,"save_as":"trees"}})","constraints enables footprint-aware batching. Optional density (placements per 100 tiles) replaces count; minimum allows shortfall. Other keys are min_height_ticks, max_height_ticks, underlay, overlay, exclude (areas), line ([east,north] points), min_distance and max_distance in tiles. Native turns 0..3; spacing 1..64; <=4096 placements."},
    {"world","terrain_profile",R"({"area":{"x":5214,"y":5174,"width":8,"height":8}})",R"({"base_ticks":40,"features":[{"center":[5218,5178],"radii":[3,4],"delta_ticks":12}],"noise":{"seed":44,"wavelength":16,"amplitude_ticks":3,"octaves":2},"blend_tiles":2})","Use base_ticks, features or noise. Signed hills/valleys use elliptic radii in tiles. Absolute elevations use 1/16-tile ticks; integer native representability still applies. <=65536 samples, 64 features, four octaves, 0..64 edge blending tiles."},
    {"world","grade_corridor",R"({"area":{"x":5214,"y":5174,"width":8,"height":8},"line":[[5216,5176,40],[5219,5178,44]]})",R"({"half_width":1.5,"shoulder":2,"underlay":1,"overlay":2,"solid":false})","Control points are east, north, elevation ticks. One point grades a pond; 2..64 make a polyline. Half_width .5..32 and shoulder 0..32 tiles. Floors are native definition IDs; solid controls the core collision flag only."},
    {"world","stamp_heightmap",R"({"area":{"x":5214,"y":5174,"width":2,"height":1},"samples":"1018"})",R"({"zero_ticks":0})","North-up row order; one lowercase hex byte or .. per sample. Opaque byte plus zero_ticks is a 1/16-tile height; .. preserves existing height. Use raster-recipe to import PNG."},
    {"world","select_layout_mask",R"({"area":{"x":5214,"y":5174,"width":2,"height":1},"bits":"10","save_as":"footprint"})","{}","North-up row order, one bit per tile or southwest corner; usable by existing terrain and surface commands."},
    {"world","place_assembly",R"({"parts":[{"definition":1,"offset":[0,0,0],"shape":10,"rotation":0}]})",R"({"anchors":[{"position":[5214,5174,0],"turns":0}],"line":[[5214,5174],[5218,5174]],"plane":0,"spacing":2,"follow_path":true,"name":"Structure","save_as":"structures"})","Choose anchors or line. Parts use [east,north,source plane] offsets and native rotations 0..3. Path spacing 1..256 tiles. Optional name groups each instance of >=2 parts. At most 64 parts and 4096 placements in one batch."},
    {"world","replace_locations",R"({"selection":"trees","definition":1})","{}","Preserves placement IDs, rotations and groups. Requires matching native footprint and clipping."},
    {"world","copy_plane",R"({"region":20816,"source":0,"destination":1})"},
    {"world","create_region",R"({"id":20816})"},
    {"world","copy_region",R"({"source":20816,"id":20817})"},
    {"world","import_region",R"({"id":20816,"terrain":"terrain.bin","locations":"locations.bin"})"},
};

struct CommandSchema {
    Json required;
    Json optional;
    std::string_view constraints;
};

using Key = std::pair<std::string_view, std::string_view>;

const std::map<Key, CommandSchema>& schemas() {
    static const auto result = [] {
        std::map<Key, CommandSchema> table;
        for (const auto& signature : Signatures) {
            auto names = signature.name;
            while (!names.empty()) {
                const auto separator = names.find('|');
                const auto name = names.substr(0, separator);
                table.emplace(Key{signature.family, name},
                    CommandSchema{Json::parse(signature.required), Json::parse(signature.optional), signature.constraints});
                if (separator == names.npos) break;
                names.remove_prefix(separator + 1);
            }
        }
        return table;
    }();
    return result;
}

Json targetExample(std::string_view family) {
    if (family == "image") return {{"type","new"},{"width",64},{"height",64},{"destination",{{"type","texture"}}}};
    if (family == "model") return {{"type","new_model"}};
    if (family == "frame_set") return {{"type","frame_set"}};
    if (family == "definition") return {{"type","new_definition"},{"family","location"}};
    return {{"type","world"},{"regions",{20816}}};
}

}

void CommandCatalogue::validateProperties(std::string_view family, std::string_view name, const Json& command) {
    const auto entry = schemas().find({family, name});
    if (entry == schemas().end()) throw ForgeError(ErrorKind::Recipe, "Unknown " + std::string(family) + " command: " + std::string(name));
    const auto& schema = entry->second;
    for (const auto& [key, value] : command.items()) {
        if (key != "type" && !schema.required.contains(key) && !schema.optional.contains(key)) {
            throw ForgeError(ErrorKind::Recipe, "Unknown recipe property: " + key);
        }
    }
}

std::string CommandCatalogue::json() const {
    auto commands = Json::array();
    for (const auto& [key, schema] : schemas()) {
        const auto& [family, name] = key;
        auto fields = Json::object();
        auto example = schema.required;
        example["type"] = name;
        if (family == "world" && schema.optional.contains("area") && !example.contains("area") &&
            !example.contains("region")) {
            example["area"] = schema.optional.at("area");
        }
        if (family == "world" && name == "terrain_profile") example["base_ticks"] = schema.optional.at("base_ticks");
        if (family == "world" && name == "place_assembly") example["anchors"] = schema.optional.at("anchors");
        if (family == "definition") example["fields"] = {{"name","New marker"}};
        for (const bool required : {true, false}) {
            for (const auto& [parameter, value] : (required ? schema.required : schema.optional).items()) {
                fields[parameter] = {{"type", value.is_number_integer() ? "integer" : value.type_name()},
                                     {"required", required}, {"example", value}};
            }
        }
        commands.push_back({{"family", family}, {"name", name}, {"effect", "draft"},
                            {"parameters", std::move(fields)}, {"constraints", schema.constraints},
                            {"example", {{"format","eldoria.forge"},{"version",1},{"target",targetExample(family)},
                                         {"commands",Json::array({std::move(example)})}}}});
    }

    auto definitions = Json::object();
    for (const auto family : {DefinitionFamily::Floor, DefinitionFamily::IdentityKit, DefinitionFamily::Item,
            DefinitionFamily::Location, DefinitionFamily::Message, DefinitionFamily::MessageAnimation,
            DefinitionFamily::Npc, DefinitionFamily::Parameter, DefinitionFamily::Sequence,
            DefinitionFamily::SpotAnimation, DefinitionFamily::Varbit, DefinitionFamily::Varp}) {
        definitions[definitionFamilyName(family)] = definitionFields(emptyDefinition(family));
    }
    Json actions;
    const auto action = [&](std::string_view name, std::string_view effect,
                            std::initializer_list<std::string_view> parameters, std::string_view output,
                            std::string_view constraints = {}) {
        actions[name] = {{"effect",effect},{"parameters",parameters},{"output",output},{"constraints",constraints}};
    };
    action("catalogue","inspect",{},"eldoria.forge.catalogue v1 JSON","Run without a cache argument");
    action("families","inspect",{},"families");
    action("list-assets","inspect",{"family","first_id","last_id","limit","[name_filter]"},"assets and source_revision","Limit 1–250");
    action("asset","inspect",{"family","id"},"native asset summary and source_revision");
    action("uses","inspect",{"family","id","search_family","first_id","last_id","limit"},"references and source_revision","Bounded native references");
    action("world-query","inspect",{"recipe","query","[query_arguments]"},"query fields and coordinates/revision",
           "Queries are regions, tile, path, measure and placements");
    action("checkpoint-asset","inspect",{"checkpoint","family","id"},"verified candidate asset summary and source_revision");
    action("checkpoint-query","inspect",{"checkpoint","query","[query_arguments]"},"query fields and coordinates/revision",
           "Shares the world-query interface and reads the verified candidate");
    action("capture","capture",{"recipe","request","prefix"},"capture JSON, PNGs and optional PFM","World and model recipes");
    action("capture-pick","inspect",{"recipe","request","x","y"},"source triangle, material, terrain and placement");
    action("capture-project","inspect",{"recipe","request","x","y","z"},"pixel, depth and revision");
    action("capture-checkpoint","capture",{"checkpoint","request","prefix"},"capture JSON, PNGs and optional PFM");
    action("checkpoint-pick","inspect",{"checkpoint","request","x","y"},"source triangle, material, terrain and placement");
    action("compare-images","capture",{"mode","image_or_metadata_a","image_or_metadata_b","prefix","[mask]"},
           "comparison JSON and diagnostic PNGs","Aligned mode requires equal capture settings and verified color digests");
    action("checkpoint","capture",{"recipe","file","workspace","generation","region","plane","summary","[view]"},
           "validated draft checkpoint v1 and revision","Embedded world recipe without imports");
    action("checkpoint-plan","capture",{"plan","file","project","workspace","generation","region","plane","summary","[view]"},
           "validated draft checkpoint v2 with allocated IDs and both cache fingerprints",
           "Self-contained plan, marked isolated cache, one producer per workspace");
    action("validate-plan","validate",{"plan"},"source_snapshot","Runs through cold candidate validation");
    action("inspect-plan","inspect",{"plan"},"source_snapshot, candidate digest and allocated asset IDs","Does not publish");
    action("publish-plan","publish",{"plan","[expected_source_snapshot]","[expected_candidate_snapshot]"},
           "published_snapshot, source_snapshot and asset IDs","Marked isolated cache and Linux directory exchange");
    action("canonicalize","export",{"recipe","output"},"canonical recipe JSON");
    action("inspect","inspect",{"recipe"},"image, model, frame-set, definition or world draft JSON");
    action("sample","inspect",{"recipe","coordinate_arguments"},"image pixel or world tile JSON",
           "Image takes x y; world takes x y source_plane");
    action("execute","preview",{"recipe","[png_output]"},"draft JSON and image export","Image, model, definition and world");
    action("export","export",{"recipe","output_arguments"},"export artifact and optional JSON",
           "Image PNG, model OBJ, definition recipe, or native terrain/location streams");
    action("preview","preview",{"recipe","[preview_arguments]"},"preview image and metadata, or definition preview JSON");
    action("preview-animation","preview",{"recipe","clip","milliseconds","output"},"model animation preview");
    action("compile-animation","export",{"recipe","clip","binding_model_id","frame_output"},"provisional native frame payload and cycle durations");
    action("validate","validate",{"recipe"},"valid and diagnostics");
    action("compare","inspect",{"definition_recipe"},"definition changes");
    action("raster-recipe","preview",{"png","height|mask|luma-mask","east","north","source_plane","zero_ticks|threshold","[selection]"},
           "Embedded Forge world recipe and north-up raster metadata","Southwest origin in absolute tiles; one pixel per tile");
    action("reference-map","inspect",{"image_width","image_height","east","north","world_width","world_height","column","row"},
           "Absolute coordinate at the reference pixel centre","Image origin northwest, world origin southwest; proportional mapping");
    action("heightmap","preview",{"recipe","east","north","width","height","source_plane","zero_ticks","png"},
           "Lossless elevation PNG and raster metadata","Each north-up pixel stores world elevation ticks minus zero_ticks");
    action("list","inspect",{"world_recipe"},"region IDs");
    action("commit","publish",{"recipe"},"published asset identity and family-specific details");
    action("duplicate","publish",{"image_recipe","[sprite_archive]","[sprite_name]"},"published image identity");
    action("live serve","session",{"cache","state","world_builder","[project]"},"Unix socket and durable JSON command journal");
    action("live join","session",{"agent","[--token-only]"},"agent token","Set ELDORIA_FORGE_SESSION for mutating calls");
    action("live status","inspect",{},"agents, drafts, revisions and operations");
    action("live events","inspect",{"cursor"},"bounded revision and operation events");
    action("live leave","session",{},"disconnected agent","Retain the token to reconnect");
    action("live open","draft",{"draft","target_type","[key=JSON...]"},"draft at revision zero; model/definition may opt into document=true and shared=true");
    action("live apply","draft",{"draft","revision","command","[key=JSON...]"},"revision, changed regions or conflict",
           "The typed command catalogue above supplies the command fields");
    action("live batch","draft",{"draft","revision","commands_file"},"one atomic draft revision");
    action("live save_document","draft",{"draft","revision"},"explicit saved checkpoint and new revision",
           "Owner-only; saves working content without delivery or cache publication");
    action("live discard_document","draft",{"draft","revision"},"restored checkpoint or removed unsaved draft",
           "Owner-only; refuses to remove edits from collaborators since last Save");
    action("live inspect","inspect",{"draft","[query]","[key=JSON...]"},"draft state or validation at its current revision; definition_native returns verified encoded bytes; definition_original compares fields");
    action("live capture","capture",{"draft","png","[key=JSON...]"},"PNG and capture metadata, or operation ID");
    action("live pick","inspect",{"draft","x","y","[key=JSON...]"},"terrain or placement hit");
    action("live wait","inspect",{"operation","[png]"},"operation state or result");
    action("live deliver","preview",{"draft","revision","[key=JSON...]"},"allocated identities in the private preview candidate");
    action("live export","export",{"draft","recipe","[--symbolic]"},"deterministic recipe JSON");
    action("live annotate","diagnostics",{"kind","code","[target]"},"optional structured agent-reported activity");
    action("diagnostics","inspect",{"view","[filters]"},"versioned diagnostic reports, timelines and portable exports");
    action("live export-plan","export",{"plan"},"ordinary coordinated publication plan with source snapshot");

    return Json{{"format","eldoria.forge.catalogue"},{"version",1},
        {"targets", {{"image",{"texture","sprite","title","new","import"}},
                     {"model",{"model","new_model","import_model","fit_model"}},
                     {"frame_set",{"frame_set"}},
                     {"definition",{"definition","new_definition","duplicate_definition"}},
                     {"world",{"world"}}}},
        {"target_details",{{"fit_model",{
            {"required",{"source","reference"}},
            {"source","Native donor model ID or model publication reference"},
            {"reference","Native component ID whose XYZ bounds will be matched"},
            {"result","New model. No source model is updated; coordinates snap to native integer grid."}
        }}}},
        {"definition_fields", std::move(definitions)}, {"commands", std::move(commands)},
        {"actions",std::move(actions)},
        {"unsupported", {"native rotation/scale compilation from generic clips", "JPEG background publication",
                         "unmarked coordinated cache writes", "workspace sidecar transactions",
                         "native cache publication without Linux directory exchange"}}}.dump(2);
}

}
