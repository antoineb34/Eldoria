#include "command/CommandCatalogue.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <map>

#include <nlohmann/json.hpp>

#include "command/LiveDraftPolicy.h"
#include "command/StagedInput.h"
#include "definition/DefinitionFields.h"
#include "inspection/CacheProfile.h"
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
    {"image","pencil",R"({"points":[[0,0],[3,2]],"colour":[20,86,204,255]})",R"({"selection":"all","radius":0})","One undo step. 1–4096 in-frame points and an integer radius from 0 to 31. Circular brush, at most 16777216 candidate pixels."},
    {"image","erase",R"({"points":[[1,1],[2,2]]})",R"({"selection":"all","radius":0})","Same stroke bounds as pencil. Writes transparent black."},
    {"image","connected_fill",R"({"seed":[0,0],"colour":[20,86,204,255]})",R"({"selection":"all","tolerance":0})","Four-connected RGBA region. The selected mask limits traversal. Tolerance is 0 to 255."},
    {"image","select_frame",R"({"frame":0})",R"({"frame_count":1})","Choose a zero-based editable sprite frame. Include the observed frame_count for appended frames in a native group. Existing native sibling frames have separate documents."},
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
    {"image","reorder_frames",R"({"order":[0,1]})","{}","Complete permutation. Existing native slots stay fixed. Reorder new frames in the tail."},
    {"model","organic",R"({"kind":"tree","name":"Alder"})",R"({"seed":89,"sides":7,"variation":0.55,"base":[0,0,0],"size":[110,180,110],"count":4,"sink":4,"color":[0.45,0.30,0.19],"leaves":[0.37,0.55,0.22],"sections":[[0,0,0,12,10],[8,64,0,8,6]]})",
     "Integer-grid mesh. tree (count branches), rock (count stones), crown (one canopy), sweep (2..64 sections of [x,y,z,radiusU,radiusV]). Sweep uses sections instead of size. count 1..9 for tree or rock. sides 5..12, variation 0..1, seed 0..2147483647, sink 0..256 below base Y. RGB color and tree-only leaves are 0..1. Inspect with quantize_colour=true. See model-organic.md."},
    {"model","primitive",R"({"kind":"cube","name":"mesh"})",R"({"size":[2,2,2],"segments":8,"rings":8,"face_up":false})","Kinds are cube, plane, sphere, cylinder, cone, torus. Unique mesh name, positive XYZ size, 3..128 segments and rings. face_up=true creates a plane visible from above; omitted preserves older recipe winding."},
    {"model","select_geometry",R"({"save_as":"faces","mesh":"mesh","element":"face","query":{"type":"all"}})","{}","Named geometry references also accept numeric IDs"},
    {"model","translate",R"({"selection":"faces","offset":[1,0,0]})"},
    {"model","rotate",R"({"selection":"faces","degrees":[0,90,0]})",R"({"pivot":[0,0,0]})"},
    {"model","scale",R"({"selection":"faces","factors":[2,2,2]})",R"({"pivot":[0,0,0]})"},
    {"model","mirror",R"({"selection":"faces","axis":0})",R"({"pivot":0})"},
    {"model","align",R"({"selection":"faces","axis":1,"position":0})"},
    {"model","set_node_transform",R"({"node":1,"position":[0,0,0],"degrees":[0,90,0],"scale":[1,1,1]})"},
    {"model","extrude",R"({"selection":"faces","offset":[0,2,0]})","{}","Use a nonzero XYZ offset. Select consistently wound faces with closed manifold boundary loops."},
    {"model","inset",R"({"selection":"faces","fraction":0.1})","{}","Use a fraction strictly between 0 and 1. Choose convex faces that do not share vertices."},
    {"model","subdivide",R"({"selection":"faces"})"},
    {"model","triangulate",R"({"selection":"faces"})"},
    {"model","delete_faces",R"({"selection":"faces"})"},
    {"model","flip_normals",R"({"selection":"faces"})"},
    {"model","recalculate_normals",R"({"selection":"faces"})"},
    {"model","fill_face",R"({"mesh":"mesh","loop":[1,2,3]})"},
    {"model","bridge_loops",R"({"mesh":"mesh","first":[1,2,3],"second":[4,5,6]})","{}","Provide disjoint loops of vertex IDs with equal counts in matching order."},
    {"model","split_edges",R"({"selection":"edges"})",R"({"fraction":0.5})"},
    {"model","dissolve_edge",R"({"selection":"edges"})"},
    {"model","weld_vertices",R"({"selection":"vertices","survivor":1})",R"({"max_distance":0.5})"},
    {"model","collapse_edge",R"({"selection":"edges","survivor":1})"},
    {"model","bevel_faces",R"({"selection":"faces","inset":0.1,"depth":0.2})","{}","Use positive depth and inset strictly between 0 and 1. Choose disjoint planar convex faces. Check for triangles that collapse on the native grid."},
    {"model","loop_cut",R"({"selection":"edges"})","{}","Seed the loop with a single edge. Use geometry inspection to check stable IDs after topology edits."},
    {"model","boolean",R"({"kind":"union","first":"mesh","second":"other","name":"result"})",R"({"keep_inputs":false})","Closed meshes, union, difference or intersection"},
    {"model","create_material",R"({"name":"paint","color":[0.1,0.5,0.2]})",R"({"opacity":1})"},
    {"model","assign_material",R"({"selection":"faces","material":"paint"})"},
    {"model","recolor",R"({"selection":"faces","color":[0.1,0.5,0.2]})"},
    {"model","retexture",R"({"selection":"faces","texture":1})",R"({"prepare_native":true,"fit_missing_uvs":true})","Use a native texture ID. Null removes texture and UVs. prepare_native clears tint; fit_missing_uvs fits missing UVs to a shared planar basis without changing existing mappings."},
    {"model","duplicate_mesh",R"({"mesh":"mesh","name":"other"})"},
    {"model","merge_meshes",R"({"destination":"mesh","source":"other"})"},
    {"model","separate_faces",R"({"selection":"faces","name":"detail"})"},
    {"model","project_uv",R"({"selection":"faces","axis":2,"units_per_tile":2})",R"({"fit_u":true})","fit_u=true fits the selected width to [0,1] on the clamped U axis. V still repeats. For a horizontal surface project along Y (axis=1). Project across adjacent faces together to keep UVs continuous. Inspect model_native for conversion drift."},
    {"model","unwrap_uv",R"({"selection":"faces"})",R"({"padding":0.05})"},
    {"model","transform_uv",R"({"selection":"faces","offset":[0,0],"scale":[1,1],"degrees":45})"},
    {"model","deform",R"({"selection":"vertices","kind":"bend","amount":0.5})",R"({"axis":1})","Kinds are bend, twist, taper, inflate, smooth. Axis 0=X, 1=Y, 2=Z. Smooth amount 0..1. Taper multiplies cross-sections by 1 + amount * axial offset from the selection center. Reduce the amount if a section collapses."},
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
    {"world","grade_corridor",R"({"area":{"x":5214,"y":5174,"width":8,"height":8},"line":[[5216,5176,40],[5219,5178,44]]})",
     R"({"half_width":1.5,"shoulder":2,"underlay":1,"overlay":2,"solid":false,"contour":{"kind":"river","widths":[1,2],"depth_ticks":2,"smooth":true,"grade":true,"preserve_overlay":true,"collision":"center"}})",
     "Controls [east,north,elevation_ticks] in absolute coordinates. 1..64 points. Half width 0.5..32, shoulder 0..32 tiles. "
     "Omit contour for whole tiles and optional solid. For winding paths, rivers or ponds give overlay and contour instead of solid. "
     "Optional widths are half widths in tiles per control. smooth rounds bends. grade=false keeps heights. "
     "River depth_ticks lowers the surface below the line. preserve_overlay skips occupied tiles and locks their corners. "
     "Collision keep (path default), center (river default), all or clear. Preview with live.inspect.contour."},
    {"world","stamp_heightmap",R"({"area":{"x":5214,"y":5174,"width":2,"height":1},"samples":"1018"})",R"({"zero_ticks":0})","North-up row order; one lowercase hex byte or .. per sample. Opaque byte plus zero_ticks is a 1/16-tile height; .. preserves existing height. Use raster-recipe to import PNG."},
    {"world","select_layout_mask",R"({"area":{"x":5214,"y":5174,"width":2,"height":1},"bits":"10","save_as":"footprint"})","{}","North-up row order, one bit per tile or southwest corner; usable by existing terrain and surface commands."},
    {"world","place_assembly",R"({"parts":[{"definition":1,"offset":[0,0,0],"shape":10,"rotation":0}]})",R"({"anchors":[{"position":[5214,5174,0],"turns":0}],"line":[[5214,5174],[5218,5174]],"plane":0,"spacing":2,"follow_path":true,"rotate_footprints":true,"name":"Structure","save_as":"structures"})","Choose anchors or line. Parts use [east,north,source plane] offsets and native rotations 0..3. Set rotate_footprints to rotate occupied rectangles about the pivot. Defaults to legacy anchor rotation. Path spacing 1..256 tiles. Optional name groups each instance of >=2 parts. At most 64 parts and 4096 placements in one batch."},
    {"world","replace_locations",R"({"selection":"trees","definition":1})","{}","Preserves placement IDs, rotations and groups. Requires matching native footprint and clipping."},
    {"world","copy_plane",R"({"region":20816,"source":0,"destination":1})"},
    {"world","create_region",R"({"id":20816})"},
    {"world","copy_region",R"({"source":20816,"id":20817})"},
    {"world","import_region",R"({"id":20816,"terrain":"terrain.bin","locations":"locations.bin"})","{}",
     "Supply two staged_input objects with formats terrain and locations. Standalone recipes also accept two paths."},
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
    return document().dump(2);
}

Json CommandCatalogue::document() const {
    static const std::map<std::string_view,std::string_view> surfaceHelp{
        {"paint_underlay","Use an existing zero-based floor ID 0..173. Surface painting preserves collision."},
        {"paint_overlay","Use an existing zero-based floor ID 0..254. Pair with set_shape and rotate_surface for partial tiles."},
        {"clear_surface","Value 0 clears both layers, 1 clears the underlay, 2 clears the overlay."},
        {"set_shape","Overlay shape 0..11. Shape 0 covers the tile. Shape 1 at rotation 0 covers the southwest half. Inspect tile after painting."},
        {"rotate_surface","Add 0..3 clockwise quarter turns to the current rotation. Inspect tile before changing it. This is relative."},
        {"set_flags","Replace the entire native flag field (0..32). Inspect existing flags first. Recheck collision with tile and path."}
    };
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
        if (family == "world" && name == "grade_corridor") {
            for (const auto* field : {"shoulder","overlay","contour"}) example[field] = schema.optional.at(field);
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
        if (family == "world" && name == "import_region") {
            for (const auto* field : {"terrain","locations"}) fields[field]["live_type"] = "staged_input";
        }
        std::string constraints(schema.constraints);
        if (const auto it = surfaceHelp.find(name); family == "world" && it != surfaceHelp.end()) {
            constraints += ". ";
            constraints += it->second;
            example["value"] = schema.optional.at("value");
        }
        commands.push_back({{"family", family}, {"name", name}, {"effect", "draft"},
                            {"parameters", std::move(fields)}, {"constraints", std::move(constraints)},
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
    auto liveDrafts = Json::object();
    for (const auto& policy : LiveDraftPolicies) {
        liveDrafts[policy.family] = {{"shared",policy.shared},{"document",policy.document}};
    }

    Json actions;
    const auto action = [&](std::string_view name, std::string_view effect,
                            std::initializer_list<std::string_view> parameters, std::string_view output,
                            std::string_view constraints = {}) {
        actions[name] = {{"effect",effect},{"parameters",parameters},{"output",output},{"constraints",constraints}};
    };
    action("catalogue","inspect",{"[find TERMS... [--offset N] | show KEY]"},"Catalogue JSON, ranked matches or one descriptor",
           "No cache or live session needed. Try forge catalogue find river bank, then forge catalogue show world.set_shape.");
    action("families","inspect",{},"families");
    action("profile","inspect",{"[verify]"},
           "Cache file inventory, layout diagnostics, available profile capabilities and optional storage verification.",
           "Run forge CACHE profile before opening an unfamiliar cache. Only verify reads the referenced DAT chains "
           "and fingerprints all six native files. A successful inventory may describe unsupported storage. "
           "Verify exits nonzero unless storage passes. Neither mode infers game or build from filenames.");
    actions["profile"]["example"] = "forge CACHE profile verify";
    action("aliases","metadata",{"get|set|clear|list","[key|query]","[name|offset]","[expected|limit]"},
           "Display names in the source cache's sibling catalog. No cache or draft mutation.",
           "Use the catalog_key from asset or list. get KEY, set KEY NAME [EXPECTED], clear KEY [EXPECTED], "
           "list [QUERY [OFFSET [LIMIT]]]. A supplied EXPECTED prevents overwriting a concurrent edit. "
           "Use a single UTF-8 line up to 255 bytes. Maximum 250 per page.");
    actions["aliases"]["example"] = "forge CACHE aliases set index/1/file/0 Scout";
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
           "validated draft checkpoint v1 and revision","Self-contained world recipe without external files");
    action("checkpoint-plan","capture",{"plan","file","project","workspace","generation","region","plane","summary","[view]"},
           "validated draft checkpoint v2 with allocated IDs and both cache fingerprints",
           "Self-contained plan, marked isolated cache, one producer per workspace");
    action("validate-plan","validate",{"plan"},"source_snapshot","Runs through cold candidate validation");
    action("inspect-plan","inspect",{"plan"},"source_snapshot, candidate digest and allocated asset IDs","Does not publish");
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
    for (const auto* name : {"commit", "duplicate", "publish-plan"}) {
        action(name,"disabled",{},"publication error",
               "Direct writes are disabled. Use live commit_set and live prepare_release. A separate publisher requires human approval.");
        actions[name]["enabled"] = false;
    }
    action("live serve","session",{"cache","state","world_builder","[project]"},"Unix socket and durable JSON command journal");
    action("live join","session",{"agent","[--token-only]"},"agent token","Set ELDORIA_FORGE_SESSION for mutating calls");
    action("live status","inspect",{"[--compact [draft=NAME]]"},
           "Agents, draft authority, project revision, publication usage and work history.",
           "Use --compact for active drafts without commit, event or operation lists. Add draft=NAME to focus on one draft, including a delivered one.");
    action("live events","inspect",{"cursor"},"bounded revision and operation events",
           "Refresh live status after a reconnect or a gap in event IDs.");
    action("live leave","session",{},"disconnected agent","Retain the token to reconnect");
    action("live gameplay","draft",{"profiles|inspect|open|apply|undo|redo|commit|revert|take_over","world=STRING","[profile=STRING]","[key=JSON...]"},
           "Profile-scoped NPCs, items, melee weapons, starter inventory, spawns and appearance documents",
           "Authenticated. Mutations use revision and owner checks. Apply takes commands=[...] in one atomic edit "
           "(npc.upsert, npc.remove, npc.loot, item.upsert, item.remove, starter.set, spawn.add, spawn.remove, spawn.move, spawn.duplicate, spawn.face). "
           "Spawn commands use npc=gameplay ID and tile=[x,y,effective plane]. Move/duplicate also take destination=[x,y,plane]. "
           "Add/face accept facing=0..7 clockwise from north (default south=4). Commit seals a workspace snapshot. Server/spatial validation remains required.");
    actions["live gameplay"]["example"] = "forge live gameplay inspect world=eldoria profile=oakwatch";
    actions["live gameplay"]["item_commands"] = {
        {"item.upsert", {
            {"effect","Replace the item rule, native binding and optional weapon. Omit equipment to remove weapon stats."},
            {"rule","id=positive gameplay ID, stack_limit=positive integer (default 1)"},
            {"appearance","id=same ID, native=committed item ID, ground_model=boolean. Preserve existing woodcutting_tool."},
            {"equipment","Melee profiles only. required_attack=1..99, attack_ticks=1..32767 classic ticks, attack=committed player sequence. Optional signed 16-bit stab_attack, melee_strength, crush_defence."},
            {"constraints","Weapon needs stack_limit=1, non-stackable native item with inventory and male worn models. Keep the primary weapon. Inspect rules.equipment and appearance.items. Primary attack comes from appearance.melee.attack."},
            {"example",{{"type","item.upsert"},{"rule",{{"id",7},{"stack_limit",1}}},
                        {"appearance",{{"id",7},{"native",8000},{"ground_model",true}}},
                        {"equipment",{{"required_attack",1},{"attack_ticks",5},{"stab_attack",12},
                                      {"melee_strength",100},{"crush_defence",2},{"attack",401}}}}}
        }},
        {"starter.set",{{"effect","Set starting quantity by gameplay ID. Zero removes an existing starter. Total must fit 28 slots."},
                        {"example",{{"type","starter.set"},{"item",7},{"quantity",1}}}}},
        {"npc.loot",{{"effect","Replace this gameplay NPC's drop. Use loot=null to clear."},
                     {"example",{{"type","npc.loot"},{"npc",2},{"loot",{{"item",7},{"quantity",1}}}}}}},
        {"item.remove",{{"effect","Remove an unreferenced gameplay binding and weapon stats. Preserve native item."},
                        {"example",{{"type","item.remove"},{"id",7}}}}}
    };
    action("live playtest","session",{"action","[key=JSON...]"},
           "Transient ElForge tabs, confirmed player and world state, tick events, PNG capture or input receipt.",
           "Join the hosted editor first and set ELDORIA_FORGE_SESSION. Each start opens an isolated local server. "
           "Use tab from start or list. Inactive tabs pause. Only the controller can drive a tab. "
           "Use forge live --id KEY playtest ... for mutations. Retry a lost reply with the same key and fields "
           "only while this host retains that request. These commands do not modify project content or publish a cache. "
           "After submitting input, check events and inspect for the server outcome. Slot numbers are zero-based.");
    auto& playtest = actions["live playtest"];
    playtest["example"] = "forge live playtest start profile=melee near_npc=2";
    const auto playAction = [&](std::string_view name, std::string_view effect,
                                std::initializer_list<std::string_view> parameters,
                                std::string_view constraints, std::string_view example) {
        playtest["operations"][name] = {{"effect",effect},{"parameters",parameters},
                                       {"constraints",constraints},{"example","forge live playtest " + std::string(example)}};
    };
    playAction("list","inspect",{}, "Discover your controlled tabs, player ticks and pause state.", "list");
    playAction("start","session",{"[profile=STRING]","[x=INTEGER y=INTEGER plane=INTEGER]","[near_npc=INTEGER]","[working=BOOLEAN]","[preview_id=INTEGER]"},
               "Use the profile start, an explicit tile on an effective plane, or near_npc with a gameplay definition ID. "
               "Committed content by default. Use working=true to test accepted working changes. "
               "With working=true, preview_id selects a specific prepared preview (positive ID).",
               "start profile=melee x=3232 y=3232 plane=0");
    playAction("focus","session",{"tab=INTEGER"}, "Activate the tab and resume its simulation.", "focus tab=1");
    playAction("inspect","inspect",{"tab=INTEGER","[radius=INTEGER]"},
               "Read the confirmed tick, player, inventory, equipment, nearby NPCs, items, scenery and terrain. Radius 0 to 12. "
               "camera gives the player orbit. Save capture_camera as JSON for a static Forge world capture without actors or UI.",
               "inspect tab=1 radius=6");
    playAction("events","inspect",{"tab=INTEGER","[since=INTEGER]"},
               "Read recent server outcomes and combat events using a tick cursor.", "events tab=1 since=10");
    playAction("wait","inspect",{"tab=INTEGER","after=INTEGER","[timeout_ms=INTEGER]"},
               "CLI only. Poll events until tick > after. Fails on paused tabs or timeout. Default 5000 ms, range 50 to 30000.",
               "wait tab=1 after=10 timeout_ms=5000");
    playAction("capture","capture",{"--png FILE","tab=INTEGER"},
               "Save the rendered game frame. The output path stays local to the CLI. The socket reply carries a PNG attachment.",
               "capture --png scene.png tab=1");
    playAction("camera","session",{"tab=INTEGER","orbit_yaw=NUMBER","orbit_pitch=NUMBER","distance=NUMBER"},
               "Set the focused player-follow camera. Yaw -1000 to 1000 radians, pitch 0.15 to 1.35 radians down, "
               "distance 4 to 30 tiles. Wait for a new frame before capture. Inspect confirms the camera.",
               "camera tab=1 orbit_yaw=0.65 orbit_pitch=0.55 distance=12");
    playAction("walk","session",{"tab=INTEGER","x=INTEGER","y=INTEGER","[plane=INTEGER]"},
               "Request a walk to an absolute tile on the current effective plane.", "walk tab=1 x=3231 y=3232");
    playAction("equip","session",{"tab=INTEGER","slot=INTEGER","[inventory_revision=INTEGER]","[equipment_revision=INTEGER]"},
               "Equip from an inventory slot. Pass observed revisions to reject stale selections.", "equip tab=1 slot=1");
    playAction("unequip","session",{"tab=INTEGER","slot=INTEGER","[inventory_revision=INTEGER]","[equipment_revision=INTEGER]"},
               "Remove from an equipment slot. The weapon slot is 3.", "unequip tab=1 slot=3");
    playAction("drop","session",{"tab=INTEGER","slot=INTEGER","quantity=INTEGER","[inventory_revision=INTEGER]"},
               "Drop a quantity from the observed inventory slot.", "drop tab=1 slot=2 quantity=1");
    playAction("attack","session",{"tab=INTEGER","npc=INTEGER","generation=INTEGER"},
               "Use the live NPC instance ID and generation from inspect, independent of its gameplay and native definition IDs.",
               "attack tab=1 npc=2 generation=1");
    playAction("loot","session",{"tab=INTEGER","pile=INTEGER"},
               "Pick up a visible ground pile by its live ID.", "loot tab=1 pile=1");
    playAction("chop","session",{"tab=INTEGER","object=INTEGER","revision=INTEGER"},
               "Use the live ID and revision of a tree.", "chop tab=1 object=1 revision=1");
    playAction("mine","session",{"tab=INTEGER","object=INTEGER","revision=INTEGER"},
               "Use the live ID and revision of a rock.", "mine tab=1 object=2 revision=1");
    playAction("light","session",{"tab=INTEGER","tinderbox_slot=INTEGER","log_slot=INTEGER","[inventory_revision=INTEGER]"},
               "Use the two observed inventory slots in a profile with firemaking.", "light tab=1 tinderbox_slot=1 log_slot=2");
    playAction("cancel","session",{"tab=INTEGER","sequence=INTEGER"},
               "Cancel the current interaction by its sequence number.", "cancel tab=1 sequence=5");
    playAction("release","session",{"tab=INTEGER"}, "Hand play back to the operator and keep the tab open.", "release tab=1");
    playAction("close","session",{"tab=INTEGER"}, "Stop this playtest and dispose of its private copy.", "close tab=1");
    action("live project","inspect",{"query","[key=JSON...]"},
           "Asset, bounded list, binary, partial uses or assembled NPC with view, project_revision and diagnostics",
           "No draft required. view=working (default), committed or source. asset takes family and id. "
           "list takes family and accepts name. uses takes family, id and search_family, up to 1024 IDs. "
           "Both list and uses accept first, last and limit (1-250). See queries.npc for posed inspection.");
    auto& project = actions["live project"]["queries"];
    project["assets"] = {
        {"required",{"family","ids"}},{"optional",{"fields","preview_id","view","project_revision"}},
        {"output","Inspect 1 to 64 IDs on one snapshot. Optional fields selects up to 32 top-level keys."},
        {"example",R"(forge live project assets family=model 'ids=[0,1]' 'fields=["id","vertices"]')"}
    };
    project["preview"] = {
        {"required",{"preview_id"}},{"output","Refresh a linked scene and read its candidate fingerprint and temporary asset IDs."},
        {"example","forge live project preview preview_id=42"}
    };
    project["list"] = {
        {"parameters",{"family=STRING","[name=STRING]","[first=INTEGER]","[last=INTEGER]","[limit=INTEGER]",
                       "[project_revision=INTEGER]","[view=working|committed|source]"}},
        {"output","Assets in an inclusive ID range. Use next_first for another page and pin project_revision."},
        {"constraints","Limit 1..250. Name lookup applies to named definitions. Compare view=committed against view=working for pending changes."},
        {"example","forge live project list family=location name=tree first=0 last=1023 limit=12"}
    };
    project["uses"] = {
        {"parameters",{"family=STRING","id=INTEGER","search_family=STRING","[first=INTEGER]","[last=INTEGER]",
                       "[limit=INTEGER]","[project_revision=INTEGER]","[view=working|committed|source]"}},
        {"output","Partial reverse references in one source family and ID interval."},
        {"constraints","At most 1024 search IDs and 1..250 results per page. A partial result cannot prove an asset is unused."},
        {"example","forge live project uses family=model id=0 search_family=location first=0 last=1023 limit=16"}
    };
    project["asset"] = {
        {"parameters",{"family=STRING","id=INTEGER","[view=working|committed|source]","[project_revision=INTEGER]",
                       "[offset=INTEGER]","[limit=INTEGER]","[glyph=INTEGER]","[track=INTEGER]","[dump=BOOLEAN]"}},
        {"output","Native asset details and catalog_key when addressable. For font inspect metrics or glyph alpha. "
                  "For MIDI inspect tracks or events. For widget inspect direct children and optionally a bounded interface dump."},
        {"constraints","Specialist pages have at most 250 rows. Follow next_offset until null. Select a glyph or a track "
                       "to page its contents. Widget font slots are distinct from title archive member IDs."},
        {"example","forge live project asset family=widget id=0 dump=true limit=24"}
    };
    project["binary"] = {
        {"parameters",{"index=INTEGER","[file=INTEGER]","[member=INTEGER]","[payload=stored|decoded|archive]",
                       "[first=INTEGER]","[limit=INTEGER]","[offset=INTEGER]","[length=INTEGER]","[sector_first=INTEGER]",
                       "[project_revision=INTEGER]","[view=working|committed|source]"}},
        {"output","List index files or inspect a bounded slice with bytes, hex, ASCII, dump, offsets and sector provenance."},
        {"constraints","Indexes 0–4. Without file, list up to 250 files from first. Use payload=archive to list decoded "
                       "archive sections and members. With member, use the decoded member directly. Byte pages default to "
                       "at most 256 bytes, maximum 4096. Only exact mappings have physical slice offsets. Pin project_revision "
                       "while following next_first, next_offset and provenance.next_sector."},
        {"example","forge live project binary index=0 file=2 payload=archive limit=10"}
    };
    project["npc"] = {
        {"parameters",{"id=INTEGER","[part=body|head]","[slot=INTEGER]","[face=INTEGER]","[x=INTEGER y=INTEGER]",
                       "[sequence=INTEGER frame=INTEGER]","[capture=OBJECT]","[--png FILE]","[uses=BOOLEAN]","[first=INTEGER]","[limit=INTEGER]",
                       "[native=BOOLEAN]","[project_revision=INTEGER]","[pose_id=STRING]","[view=working|committed|source]"}},
        {"output","Component occurrences, pose_id and optional selection, affected references, native bytes and preview PNG."},
        {"constraints","Use the zero-based slot in modelIds (body) or headModelIds (head). Select a slot and optional "
                       "source face or pick an x,y pixel in the specified software capture. A slot or face passed "
                       "alongside a pixel must match the visible hit. Sequence frame is a zero-based index. "
                       "Use selection.editable mesh and face IDs for select_geometry. When copying a working shared "
                       "model into a new private draft, use selection.native_copy if present. "
                       "uses=true reports partial references from first across up to 1024 IDs per supported family, "
                       "including the selected NPC. limit defaults to 100 and cannot exceed 250. "
                       "Pass the same pose_id, project_revision and view parameters when checking a previous selection. "
                       "The CLI writes --png FILE locally. Socket clients set preview=true for a PNG attachment."},
        {"example","forge live project npc --png scout.png id=0 part=body slot=1 face=0 uses=true native=true"}
    };
    action("live asset","draft",{"new|copy|import|export","draft|-","family=STRING","[key=JSON...]"},
           "New, copy and import return the canonical draft, revision and generation. Export writes client files.",
           "Join first. File paths are local to the client. Use project_revision to pin the working project. "
           "Use revision for a named source draft in a copy or export. "
           "For a new independent map use family=region document=true id=INTEGER and a unique draft name. "
           "To add a region to that map use the same name, document=true and the current revision or project_revision. "
           "Without document=true region actions use the legacy shared world. Cache publication is separate.");
    auto& asset = actions["live asset"];
    asset["optional_guards"] = {"project_revision=INTEGER","revision=INTEGER"};
    asset["map_document"] = "document=true creates or extends an independent map; up to 16 regions, no overlapping claims. Example: forge live asset new island family=region id=4132 document=true";
    asset["operations"] = {
        {"new",{
            {"effect","draft"},
            {"parameters",{"[primitive=STRING]","[size=ARRAY]","[face_up=BOOLEAN]","[width=INTEGER]","[height=INTEGER]","[fill=RGBA8]",
                           "[archive=media|title]","[name=STRING]","[id=INTEGER]","[model=INTEGER]","[weapon=BOOLEAN]",
                           "[male_model=INTEGER]","[female_model=INTEGER]","[male_offset=INTEGER]","[female_offset=INTEGER]",
                           "[zoom=INTEGER]","[rotation_x=INTEGER]","[rotation_y=INTEGER]","[rotation_z=INTEGER]",
                           "[offset_x=INTEGER]","[offset_y=INTEGER]","[held_from=INTEGER]","[reference_item=INTEGER]",
                           "[gender=male|female]","[scale_percent=INTEGER]"}},
            {"constraints","Create a model, texture, sprite, frame_set, editable definition or region. "
                            "Optionally seed a model with a primitive kind, name and size [x,y,z]. New planes face up by default. "
                           "Images default to transparent 64x64. Supply archive and name for sprites, id for regions. "
                           "For family=model use held_from=MODEL reference_item=ITEM gender=male or female to create a fitted held model from a committed donor. "
                           "For family=item set model=MODEL for the inventory and ground model, name=STRING, optionally weapon=true and male_model/female_model for held parts. "
                           "Worn IDs default to the inventory model. Use separately fitted models for hand placement. Commit native dependencies first."},
            {"example","forge live asset new tile family=texture width=64 height=64"}
        }},
        {"copy",{
            {"effect","draft"},
            {"parameters",{"[source_draft=STRING]","[id=INTEGER]","[archive=media|title]","[member=INTEGER]","[frame=INTEGER]",
                           "[name=STRING]","[destination_archive=media|title]","[source=INTEGER]"}},
            {"constraints","Choose a source_draft or native id. For native sprites use archive, member and frame. "
                           "Give the new sprite a name. Use family=title and destination_archive for a title image copy. "
                           "Models retain their editable geometry and applied commands. A sprite copy snapshots the selected frame. "
                           "Frame set copies are limited to 4096 commands. For regions use source and destination id."},
            {"example","forge live asset copy spare family=model id=0"}
        }},
        {"import",{
            {"effect","draft"},
            {"parameters",{"[file=PATH]","[archive=media|title]","[name=STRING]","[id=INTEGER]","[terrain=PATH]","[locations=PATH]"}},
            {"formats",{{"model",{"obj","glb"}},{"texture",{"png","jpeg","webp"}},{"sprite",{"png","jpeg","webp"}},
                        {"region",{"terrain","locations"}}}},
            {"constraints","Use file for a model or image. Sprites also take archive and name. "
                           "A region requires id, terrain and locations together. See staged_input for the wire format."},
            {"example","forge live asset import marker family=model file=marker.obj"}
        }},
        {"export",{
            {"effect","export"},
            {"parameters",{"output=PATH","[locations_output=PATH]","[format=obj|png|native|recipe|mid|dump]","[geometry_only=BOOLEAN]",
                           "[id=INTEGER]","[archive=media|title]","[member=INTEGER]","[frame=INTEGER]",
                           "[index=INTEGER]","[file=INTEGER]","[payload=stored|decoded|archive]","[offset=INTEGER]",
                           "[length=INTEGER]","[view=working|committed|source]"}},
            {"max_file_bytes",StagedInput::MaxBytes},{"max_recipe_bytes",16 * 1024 * 1024},
            {"constraints","Pass the source draft or - and a native key. Use fresh output paths and synchronous mode. "
                           "Models support OBJ and native bytes. Set geometry_only=true to permit OBJ attribute loss. "
                           "Images including title use PNG. A native region needs id, output and locations_output. "
                           "Use recipe with a named draft to include replayable inputs. For family=midi supply id for a "
                           "normalized .mid. For family=binary supply index and file, optionally member, payload or a range. "
                           "Use format=dump for a hex listing. MIDI and binary exports take - instead of a draft and accept view."},
            {"example","forge live asset export marker family=model format=obj output=marker-copy.obj"}
        }}
    };
    for (const auto* operation : {"new","copy","import"}) {
        auto& info = asset["operations"][operation];
        info["parameters"].push_back("[document=BOOLEAN]");
        info["map_document"] = asset["map_document"];
    }
    action("live npc_model","draft",{"draft","id=INTEGER","part=body|head","slot=INTEGER","model=INTEGER",
           "project_revision=INTEGER","[scope=private|shared]","[key=JSON...]"},
           "Model draft, revision and generation. A private draft includes npc_link with id, part, slot, model, scope and active.",
           "Inspect live project npc first. Use one reference occurrence and the observed model ID. Include pose_id and "
           "the same capture, sequence, frame and picking arguments to validate a previous hit. Private scope defaults "
           "to this NPC only. The first edit activates the copy and link together. Undo deactivates the link when "
           "reverting that edit. Delivery commits the pair and allocates the model ID. Shared scope edits the original "
           "model for its users. Check uses=true before opting in. Supply commands=ARRAY only when creating a draft. "
           "Use definition.set to replace an existing model reference without copying geometry.");
    actions["live npc_model"]["example"] =
        "forge live npc_model scout-body id=0 part=body slot=1 model=0 project_revision=0 scope=private";
    action("live open","draft",{"draft","target_type","[key=JSON...]"},"canonical draft name, document_id, revision, generation and reused flag",
           "See live_draft_capabilities for shared=true and document=true. Self-contained targets only. "
           "Open world with document=true and regions=ARRAY for an independent map document. Only the world builder or editor "
           "can open the legacy shared world with document=false. Native texture, sprite and frame set targets accept "
           "commands=ARRAY with project_revision=INTEGER to open and apply the first edit atomically. "
           "An existing draft conflicts when commands are supplied.");
    action("live apply","draft",{"draft","revision","command","[key=JSON...]"},"revision, changed regions or conflict",
           "The typed command catalogue above supplies the command fields");
    action("live batch","draft",{"draft","revision","commands_file"},"one atomic draft revision",
           "Supply a JSON array of 1..128 typed commands, up to 8 MiB per input file and 4096 active commands per draft. "
           "Use file batches instead of oversized shell arguments. Split at transaction boundaries and check each returned revision.");
    action("live request_handoff","draft",{"draft","revision","generation"},
           "A temporary ownership request visible to the current owner in live status and ElForge Drafts.",
           "The owner must approve separately. The request expires on revision or generation changes or a service restart.");
    action("live take_over","draft",{"draft","revision","generation","[assignee=STRING]","[region=INTEGER]"},
           "updated draft revision and authority generation",
           "Pass the displayed revision and generation from live status. The owner can hand off to a joined assignee. "
           "Omit assignee to claim control as the editor or as the designated world builder with access. "
           "A displaced agent must wait for control to be handed back. Use region to limit scope to a reserved region.");
    actions["live take_over"]["example"] = "forge live take_over actor 4 0 assignee=builder";
    action("live undo","draft",{"draft","revision"},"previous transaction state and new revision",
           "Requires history access to the preceding transaction and any reserved regions");
    action("live redo","draft",{"draft","revision"},"reapplied transaction and new revision",
           "Requires history access to the next transaction and any reserved regions");
    action("live reset_definition","draft",{"draft","revision","[fields=ARRAY]","[basis=draft|source]"},
           "Restore all or selected original fields as one undoable definition edit.",
           "The CLI defaults to the draft baseline, including prior commits. Use basis=source for the original cache. "
           "Use a nonempty list of unique field names. Observe authority and revision before writing.");
    actions["live reset_definition"]["example"] = R"(forge live reset_definition scout 3 'fields=["name"]')";
    action("live history_policy","draft",{"draft","revision","policy=STRING"},"history policy and new revision",
           "Owner only. personal (default, transaction author), collaborative or owner_only");
    action("live expand_world","draft",{"draft","revision","regions=ARRAY"},"expanded world and new revision",
           "World owner only. Nonempty array of region IDs (0–65535). At most 16 distinct regions in total");
    action("live reservations","draft",{"draft","revision","enabled=BOOLEAN"},"reservation status and new revision",
           "World owner only. Enable or disable enforcement without clearing assignments");
    action("live reserve_region","draft",{"draft","revision","region=INTEGER","assignee=STRING|null"},
           "region assignments and new revision",
           "World owner only. Use a region in this draft and a known participant, or null to release");
    action("live save_document","draft",{"draft","revision"},"explicit saved checkpoint and new revision",
           "Owner-only; saves working content without delivery or cache publication");
    action("live discard_document","draft",{"draft","revision"},"restored checkpoint or removed unsaved draft",
           "Owner-only; refuses to remove edits from collaborators since last Save");
    action("live abandon_document","draft",{"draft","revision"},"entire uncommitted asset draft removed and new revision",
           "Owner-only; permanently abandons the working copy including saved checkpoints and collaborator edits. Does not affect committed assets or source cache. An independent map releases its claims. A legacy world can be released only with empty transaction history. Map removal requires control of the whole draft.");
    action("live inspect","inspect",{"draft","[query]","[key=JSON...]"},
           "Draft state or validation at its current revision. definition_native, model_native, image_native and frame_native "
           "return encoded native bytes. definition_original compares fields.");
    actions["live inspect"]["queries"]["model_native"] = {
        {"parameters",{"[quantize_colour=BOOLEAN]","[quantize_alpha=BOOLEAN]","[quantize_positions=BOOLEAN]",
                       "[drop_non_native_attributes=BOOLEAN]","[normalize_texture_sampling=BOOLEAN]","[max_uv_error=NUMBER]","[revision=INTEGER]"}},
        {"output","Compiled native model bytes and measured conversion errors without allocating an ID."},
        {"example","forge live inspect scout-body model_native"}
    };
    auto& queries = actions["live inspect"]["queries"];
    queries["audit"] = {
        {"optional",{"plane","limit","offset","tolerance_ticks","contact","preview_id"}},
        {"output","Solid footprint overlaps and approximate shape 10/11 terrain contact. Limit 250. "
                  "Use preview_id on map audit, tile, regions, placements, contour, path, validate or live capture."},
        {"example","forge live inspect ridge audit plane=0 tolerance_ticks=2"}
    };
    queries["summary"] = {
        {"parameters",{"[revision=INTEGER]"}},
        {"output","Draft summary for the target family."},
        {"example","forge live inspect ridge summary"}
    };
    queries["validate"] = {
        {"parameters",{"[revision=INTEGER]","[family-specific conversion options]"}},
        {"output","Validation result. Check result.valid and result.errors before delivery."},
        {"constraints","For models compare strict validation with explicit model_native options. For images inspect palette and native conversion first."},
        {"example","forge live inspect ridge validate revision=3"}
    };
    queries["model_native"]["constraints"] =
        "Inspect strict output first. Test quantize_positions for fractional coordinates and quantize_colour for RGB palette loss. "
        "Widen or simplify triangles that collapse on rounding. Reuse compatible projections if the 317 limit of 64 explicit mappings is exceeded. "
        "Inspect conversion.u_clamped_triangles and first_u_clamped_face for smearing, max_colour_error_rgb8 for the largest channel shift, "
        "and max_uv_error_texels_64 or max_uv_error_texels_128 for drift at each native texture size. Reproject with fit_u=true to fit a selection. "
        "Review conversion errors and pass only approved options to the commit.";
    queries["definition_native"] = {
        {"parameters",{"[revision=INTEGER]"}},{"output","Encoded definition bytes and modified state."},
        {"example","forge live inspect shelter definition_native"}
    };
    queries["frame_native"] = {
        {"parameters",{"[revision=INTEGER]"}},{"output","Encoded native frame set."},
        {"example","forge live inspect pose frame_native"}
    };
    queries["definition_original"] = {
        {"parameters",{"[basis=draft|source]","[revision=INTEGER]"}},
        {"output","Original, current fields and JSON diff. Defaults to the source cache for compatibility. "
                  "Use basis=draft to preview the editor restore."},
        {"example","forge live inspect scout definition_original basis=draft"}
    };
    queries["regions"] = {
        {"parameters",{"[group=LABEL_SUBSTRING]","[revision=INTEGER]"}},
        {"output","Target, loaded and dirty region IDs and authored groups with member counts."},
        {"example","forge live inspect world regions"}
    };
    queries["tile"] = {
        {"parameters",{"x=INTEGER","y=INTEGER","plane=SOURCE","[revision=INTEGER]"}},
        {"output","Absolute tile, native flags and floors, SW/SE/NE/NW elevations, effective collision and playtest_spawn."},
        {"example","forge live inspect world tile x=5214 y=5174 plane=0"}
    };
    queries["contour"] = {
        {"parameters",{"command=OBJECT","[offset=INTEGER]","[limit=1..250]","[revision=INTEGER]"}},
        {"output","Read-only fit of one grade_corridor command. Counts, proposed shapes, absolute rotations, "
                  "blocked flag edits and skipped overlays. Check next_offset. Validate heights and routes after applying."},
        {"example",R"(forge live inspect ridge contour 'command={"type":"grade_corridor","area":{"x":5214,"y":5174,"width":8,"height":8},"line":[[5215,5176,40],[5220,5178,40]],"overlay":2,"contour":{"kind":"path","grade":false}}')"}
    };
    queries["placements"] = {
        {"parameters",{"x=INTEGER","y=INTEGER","plane=SOURCE","width=INTEGER","height=INTEGER",
                       "[placement=ID]","[group=ID]","[offset=INTEGER]","[limit=INTEGER]","[revision=INTEGER]"}},
        {"output","Footprints intersecting the rectangle on a source plane. Optional decimal placement and group "
                  "IDs accept strings or unsigned integers. Maximum 250 per page. Follow next_offset until null."},
        {"example","forge live inspect world placements x=5214 y=5174 plane=0 width=8 height=8"}
    };
    queries["path"] = {
        {"parameters",{"from=OBJECT","to=OBJECT","[revision=INTEGER]"}},
        {"output","Route and search bounds between absolute tiles on effective movement planes."},
        {"example",R"(forge live inspect world path 'from={"x":5214,"y":5174,"plane":0}' 'to={"x":5215,"y":5174,"plane":0}')"}
    };
    queries["clip_native"] = {
        {"parameters",{"clip=NAME_OR_ID","binding=MODEL_ID","[options=OBJECT]","[revision=INTEGER]"}},
        {"output","Check a skeletal model clip against its native binding. Returns provisional native frame "
                  "bytes and sequence cycles without editing the clip or allocating IDs. Requires stepped joint "
                  "translations on whole 20 ms cycles. The options object accepts model_native choices."},
        {"example","forge live inspect rig clip_native clip=Walk binding=0"}
    };
    queries["animation"] = {
        {"parameters",{"[time_ms=INTEGER]","[loop=BOOLEAN]","[model=ID]","[frame_draft=STRING]",
                       "[frame_revision=INTEGER]","[project_revision=INTEGER]","[revision=INTEGER]",
                       "[offset=INTEGER]","[limit=INTEGER]"}},
        {"output","Sample a frame set or sequence at time_ms (default 0, loop=false). Returns native frame "
                  "IDs, cumulative timing, channels, timeline and optional posed native vertices and face alpha. "
                  "Pages share offset and limit (1-256). For a sequence, pass frame_draft and frame_revision "
                  "together to override matching IDs for preview only. Secondary IDs are resolved but only "
                  "primary frames drive this player. Model clips use capture with animation_clip instead."},
        {"example","forge live inspect motion animation time_ms=40 loop=true model=0 revision=2"}
    };
    queries["geometry"] = {
        {"parameters",{"[mesh=ID]","[offset=INTEGER]","[limit=INTEGER]","[selection=STRING]","[revision=INTEGER]"}},
        {"output","Stable mesh, node, vertex, edge, face, material and texture IDs. Face UVs follow corner order. "
                  "First mesh by default. Each collection uses offset and limit (1–256, default 128). "
                  "Pass a named selection for selected_ids. Follow next_offset until null."},
        {"example","forge live inspect panel geometry limit=64"}
    };
    queries["pixels"] = {
        {"parameters",{"[frame=INTEGER]","[x=INTEGER]","[y=INTEGER]","[width=INTEGER]","[height=INTEGER]",
                       "[selection=STRING]","[revision=INTEGER]"}},
        {"output","Row-major RGBA8 rectangle, frame and mask information. Defaults to one pixel at the top left. "
                  "At most 4096 pixels. Pass an active selection to get its mask bits in the same order."},
        {"example","forge live inspect tile pixels x=0 y=0 width=8 height=8"}
    };
    queries["palette"] = {
        {"parameters",{"[quantize=BOOLEAN]","[alpha_threshold=INTEGER]","[discard_transparent_rgb=BOOLEAN]",
                       "[resize_canvas=BOOLEAN]","[preserve_palette=BOOLEAN]","[order=STRING]","[layout=OBJECT]","[revision=INTEGER]"}},
        {"output","Native palette (RGB24 with transparent index zero), canvas, conversion errors and warnings. "
                  "Defaults to exact conversion. Preview leaves editable pixels unchanged."},
        {"example","forge live inspect tile palette quantize=true"}
    };
    queries["image_native"] = {
        {"parameters",queries.at("palette").at("parameters")},
        {"output","Native data and index using the same explicit options as the palette preview."},
        {"example","forge live inspect tile image_native"}
    };
    action("live capture","capture",{"draft","png","[key=JSON...]"},"PNG and capture metadata, or operation ID",
           "Working dependencies for models, worlds, NPCs, locations and inventory items. Images return draft pixels. "
           "Styles are lit_world, gl_preview and software_preview. World captures support region, plane and "
           "focus_tile={x,y,source_plane} with preset views such as top, three-quarter, orbit or seam. "
           "Use playtest capture for inventory icons in the game. "
           "For a frame set or sequence pass native_animation=OBJECT with model, optional time_ms, loop, revision, "
           "project_revision and optional frame_draft plus frame_revision. Camera fits the bind mesh.");
    actions["live capture"]["example"] =
        R"(forge live capture walk pose.png style=software_preview 'native_animation={"model":0,"time_ms":40}')";
    actions["live capture"]["camera"] = {
        {"view",{"front","back","left","right","top","three-quarter","iso","ground","orbit","seam","explicit"}},
        {"style",{"lit_world","gl_preview","software_preview"}},
        {"projection","perspective"},
        {"viewport","width and height are integers 1..2048. Default 640 by 480. vertical_fov_radians defaults to 0.96."},
        {"clipping","0 < near < far <= 1000000. Defaults 0.1 and 4096. Put orbit distance between these planes."},
        {"world","region and plane center the map. Use style=lit_world. Focus coordinates [east,up,south] relative to region center."},
        {"target","Use focus=[x,y,z] or an absolute focus_tile={x,y,source_plane} on a world draft. Tile centers include sampled elevation."},
        {"orbit","view=orbit orbit_yaw=0.65 orbit_pitch=0.55 distance=12. Angles are radians. Positive pitch looks down."},
        {"explicit","view=explicit requires position=[x,y,z] and rotation_radians=[pitch,yaw,roll]. World pitch is negative down and roll must be zero."},
        {"bookmark","forge live capture ridge road.png @work/cameras/road.json"},
        {"model_example",R"(forge live capture fir outline.png style=gl_preview view=explicit 'position=[0,0,-220]' 'rotation_radians=[0,0,0]')"}
    };
    actions["live capture"]["world_example"] =
        R"(forge live capture ridge approach.png region=20816 plane=0 view=orbit distance=12 'focus_tile={"x":5214,"y":5174,"source_plane":0}')";
    action("live pick","inspect",{"draft","x","y","[key=JSON...]"},"Terrain or placement hit, or editable model geometry IDs.",
           "Use the same size, view and style as the capture. For editable models use style=software_preview. "
           "The geometry object contains mesh, face and nearby edge and vertex IDs. Use the returned revision to edit.");
    actions["live pick"]["example"] = "forge live pick panel 32 32 width=64 height=64 style=software_preview view=orbit orbit_pitch=-1.57";
    action("live wait","inspect",{"operation","[png]"},"operation state or result");
    action("live deliver","project",{"draft","revision","[key=JSON...]"},"single draft commit and allocated identities",
           "Owner only. Commits to the project without releasing a cache.");
    action("live commit_set","project",{"commit_revision","members_file"},"one project commit and allocated identities",
           "Own every draft. Use the current commit_revision from live status. Supply a JSON array of 1 to 32 unique "
           "members with draft and revision. Include generation for each draft after handoff. Each may include options and commands. "
           "Commands may reference other members by draft name. Cyclic references are rejected.");
    actions["live commit_set"]["example_members"] = Json::array({
        {{"draft","body"},{"revision",1}},
        {{"draft","actor"},{"revision",1},{"commands",Json::parse(
            R"([{"type":"definition.set","fields":{"modelIds":[{"ref":"body","kind":"model"}]}}])")}}
    });
    action("live stream","session",{},"One JSON reply per JSON array of live CLI arguments on stdin",
           "Join before opening. No nested streams, join, serve, socket switches or automatic retries.");
    action("live preview_set","inspect",{"commit_revision","members_file"},"private candidate, temporary IDs and preview_id",
           "Use the same 1 to 32 owned members as commit_set. Replaces your previous scene. "
           "Supply preview_id to project queries, map inspection, capture or a working playtest. No project writes.");
    actions["live preview_set"]["example_members"] = actions["live commit_set"]["example_members"];
    action("live preview_clear","session",{"preview_id"},"Release a private candidate","Owner or local editor only.");
    action("live compensate","project",{"commit_revision"},"new revision compensating the latest active commit",
           "Only the owner of the latest active commit. Supply the current commit_revision from live status.");
    action("live prepare_release","review",{"commit_revision"},"review receipt with source and candidate fingerprints",
           "Authenticated session and configured project required. Reviews committed content at commit_revision. "
           "A separate human publisher chooses the destination and authorizes the release.");
    action("live export","export",{"draft","recipe","[--symbolic]"},"deterministic recipe JSON");
    action("live annotate","diagnostics",{"kind","code","[target]"},"optional structured agent-reported activity");
    action("diagnostics","inspect",{"view","[filters]"},"versioned diagnostic reports, timelines and portable exports");
    action("live export-plan","export",{"plan"},"committed steps and source snapshot");

    // Syntactic examples use illustrative paths, revisions and IDs. Disabled writes
    // intentionally have no invocation. All live writes still require host authority.
    static const std::map<std::string_view,std::string_view> examples{
        {"asset","forge CACHE asset model 0"},
        {"canonicalize","forge CACHE canonicalize ridge.json normalized.json"},
        {"capture","forge CACHE capture ridge.json camera.json after"},
        {"capture-checkpoint","forge CACHE capture-checkpoint checkpoint.json camera.json after"},
        {"capture-pick","forge CACHE capture-pick ridge.json camera.json 320 240"},
        {"capture-project","forge CACHE capture-project ridge.json camera.json 5214.5 5174.5 2"},
        {"catalogue","forge catalogue find river bank"},
        {"checkpoint","forge CACHE checkpoint ridge.json checkpoint.json valley 1 20816 0 'Graded trail' iso"},
        {"checkpoint-asset","forge CACHE checkpoint-asset checkpoint.json location 0"},
        {"checkpoint-pick","forge CACHE checkpoint-pick checkpoint.json camera.json 320 240"},
        {"checkpoint-plan","forge CACHE checkpoint-plan plan.json checkpoint.json PROJECT CACHE 1 20816 0 'Graded trail' iso"},
        {"checkpoint-query","forge CACHE checkpoint-query checkpoint.json tile 5214 5174 0"},
        {"compare","forge CACHE compare shelter.json"},
        {"compare-images","forge CACHE compare-images aligned before.json after.json diff"},
        {"compile-animation","forge CACHE compile-animation rig.json Walk 0 walk.bin"},
        {"diagnostics","forge diagnostics summary --json"},
        {"execute","forge CACHE execute ridge.json"},
        {"export","forge CACHE export ridge.json 20816 ridge.bin placements.bin"},
        {"families","forge CACHE families"},
        {"heightmap","forge CACHE heightmap ridge.json 5214 5174 8 8 0 0 field.png"},
        {"inspect","forge CACHE inspect ridge.json"},
        {"inspect-plan","forge CACHE inspect-plan plan.json"},
        {"list","forge CACHE list ridge.json"},
        {"list-assets","forge CACHE list-assets location 0 1023 12 tree"},
        {"live abandon_document","forge live abandon_document disposable-study 2"},
        {"live annotate","forge live annotate objective terrain ridge"},
        {"live apply",R"(forge live apply ridge 1 terrain_profile 'area={"x":5214,"y":5174,"width":8,"height":8}' base_ticks=40)"},
        {"live asset","forge live asset new ridge family=region document=true id=20816"},
        {"live batch","forge live batch ridge 2 tiles.json"},
        {"live commit_set","forge live commit_set 0 members.json"},
        {"live stream","forge live stream"},
        {"live preview_set","forge live preview_set 0 members.json"},
        {"live preview_clear","forge live preview_clear 42"},
        {"live compensate","forge live compensate 1"},
        {"live deliver","forge live deliver ridge 3"},
        {"live discard_document","forge live discard_document study 4"},
        {"live events","forge live events 0"},
        {"live expand_world","forge live expand_world ridge 1 'regions=[21072]'"},
        {"live export","forge live export ridge ridge.json --symbolic"},
        {"live export-plan","forge live export-plan plan.json"},
        {"live history_policy","forge live history_policy ridge 4 policy=personal"},
        {"live inspect","forge live inspect ridge regions"},
        {"live join",R"sh(ELDORIA_FORGE_SESSION="$(forge live join artist --token-only)" && export ELDORIA_FORGE_SESSION)sh"},
        {"live leave","forge live leave"},
        {"live open","forge live open ridge world 'regions=[20816]' document=true"},
        {"live prepare_release","forge live prepare_release 3"},
        {"live project","forge live project list family=region first=20816 last=20816"},
        {"live redo","forge live redo ridge 5"},
        {"live request_handoff","forge live request_handoff ridge 3 0"},
        {"live reservations","forge live reservations ridge 2 enabled=true"},
        {"live reserve_region","forge live reserve_region ridge 3 region=20816 assignee=artist"},
        {"live save_document","forge live save_document ridge 3"},
        {"live serve","forge live serve CACHE STATE builder PROJECT"},
        {"live status","forge live status --compact draft=ridge"},
        {"live undo","forge live undo ridge 4"},
        {"live wait","forge live wait 1 capture.png"},
        {"preview","forge CACHE preview ridge.json 20816 0 preview.png"},
        {"preview-animation","forge CACHE preview-animation rig.json Walk 40 walk.png"},
        {"raster-recipe","forge CACHE raster-recipe field.png height 5214 5174 0 0"},
        {"reference-map","forge CACHE reference-map 256 256 5214 5174 8 8 128 128"},
        {"sample","forge CACHE sample ridge.json 5214 5174 0"},
        {"uses","forge CACHE uses model 0 location 0 1023 16"},
        {"validate","forge CACHE validate ridge.json"},
        {"validate-plan","forge CACHE validate-plan plan.json"},
        {"world-query","forge CACHE world-query ridge.json tile 5214 5174 0"}
    };
    for (const auto& [name,example] : examples) actions.at(name)["example"] = example;

    for (const auto* name : {"asset", "apply", "batch", "reset_definition", "undo", "redo", "history_policy", "expand_world", "reservations",
                             "reserve_region", "save_document", "discard_document", "abandon_document", "deliver"}) {
        actions[std::string("live ") + name]["generation_flag"] = "--generation";
    }

    return Json{{"format","eldoria.forge.catalogue"},{"version",1},
        {"native_profile",NativeProfile},{"asset_capabilities",nativeAssetCapabilities()},
        {"targets", {{"image",{"texture","sprite","title","new","import"}},
                     {"model",{"model","new_model","import_model","fit_model"}},
                     {"frame_set",{"frame_set"}},
                     {"definition",{"definition","new_definition","duplicate_definition"}},
                     {"world",{"world"}}}},
        {"staged_input",{
            {"format",{"obj","glb","png","jpeg","webp","terrain","locations"}},
            {"decoder_version",1},{"options",Json::object()},{"max_bytes",StagedInput::MaxBytes},
            {"content_id","sha256:<64 lowercase hex digits of the original bytes>"},
            {"data","Canonical base64 of the original bytes. Send input instead of file for import and import_model. "
                    "For import_region embed both input objects under terrain and locations."}
        }},
        {"target_details",{{"new_model",{
            {"optional",{"source_native"}},
            {"source_native","Native 317 model snapshot as lowercase hex, up to 1 MiB decoded. No files are read."},
            {"result","New model with native ID allocated at project commit."}
        }},{"fit_model",{
            {"required",{"source","reference"}},
            {"source","Native donor model ID or model publication reference"},
            {"reference","Native component ID whose XYZ bounds will be matched"},
            {"result","New model. No source model is updated; coordinates snap to native integer grid."}
        }}}},
        {"definition_fields", std::move(definitions)}, {"commands", std::move(commands)},
        {"live_authority",{
            {"generation","Observe drafts[NAME].generation and revision together via live status. "
                          "After handoff include --generation N before the verb for single-draft writes. "
                          "For commit_set include the generation in each member."},
            {"example","forge live --generation 1 apply actor 5 definition.set 'fields={\"name\":\"Scout\"}'"},
            {"handoff","If last_handoff reports a transfer away from you, stop writes to that scope. "
                       "On a conflict refresh live status and confirm authority before continuing."}
        }},
        {"live_draft_capabilities",std::move(liveDrafts)}, {"actions",std::move(actions)},
        {"unsupported", {"native rotation/scale compilation from generic clips", "JPEG background publication",
                         "unmarked coordinated cache writes", "workspace sidecar transactions",
                         "native cache publication without Linux directory exchange"}}};
}

}
