#include "inspection/AssetInspection.h"

#include <algorithm>
#include <map>
#include <set>

#include <nlohmann/json.hpp>

#include "animation/FrameStore.h"
#include "definition/DefinitionFields.h"
#include "definition/DefinitionReferences.h"
#include "definition/DefinitionSession.h"
#include "definition/NativeText.h"
#include "definition/floor/FloorStore.h"
#include "definition/location/LocationStore.h"
#include "font/FontStore.h"
#include "graphics/model/ModelDocumentBuilder.h"
#include "graphics/image/JpegReader.h"
#include "image/sprite/SpriteStore.h"
#include "image/texture/TextureStore.h"
#include "image/title/TitleStore.h"
#include "inspection/AssetAliases.h"
#include "midi/MidiStore.h"
#include "model/ModelStore.h"
#include "region/RegionStore.h"
#include "widget/WidgetStore.h"

namespace eld::forge {
namespace {

using nlohmann::json;
using namespace assets;
constexpr std::array NativeFamilies{"texture", "media_sprite", "title_sprite", "title_background", "model", "frame_set", "region", "widget", "font", "midi"};
constexpr std::array ReferenceFamilies{"model", "texture", "identity_kit", "item", "location", "npc",
                                       "sequence", "frame", "varbit", "varp", "invalid_appearance_slot"};

template<class T>
json optional(const std::optional<T>& value) {
    return value ? json(*value) : json(nullptr);
}

std::string folded(std::string_view name) {
    std::string result(name);
    for (auto& ch : result) {
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    }
    return result;
}

bool sprite(std::string_view family) {
    return family == "title_sprite" || family == "media_sprite";
}

image::SpriteArchive spriteArchive(std::string_view family) {
    return family == "title_sprite" ? image::SpriteArchive::Title : image::SpriteArchive::Media;
}

std::vector<std::uint16_t> ids(const cache::Cache& cache, std::string_view family) {
    if (family == "title_background") {
        const auto bytes = image::TitleStore(cache).jpegBytes();
        return !bytes || bytes->empty() ? std::vector<std::uint16_t>{} : std::vector<std::uint16_t>{0};
    }
    if (family == "texture") return image::TextureStore(cache).listIds();
    if (family == "model") return model::ModelStore(cache).listIds();
    if (family == "frame_set") return assets::animation::FrameStore(cache).listIds();
    if (family == "region") return region::RegionStore(cache).listIds();
    if (family == "midi") return midi::MidiStore(cache).listIds();
    throw ForgeError(ErrorKind::Target, "Unknown inspection family " + std::string(family));
}

json indexed(const image::IndexedImage& image) {
    json frames = json::array();
    for (std::size_t i = 0; i < std::min<std::size_t>(image.frames.size(), 256); ++i) {
        const auto& frame = image.frames[i];
        frames.push_back({{"frame", i}, {"width", frame.width}, {"height", frame.height},
                          {"offset", {frame.offsetX, frame.offsetY}},
                          {"order", frame.order == image::PixelOrder::RowMajor ? "row_major" : "column_major"}});
    }
    return {{"canvas", {image.canvasWidth, image.canvasHeight}}, {"transparent_index", image.transparentIndex},
            {"palette_rgb24", image.palette}, {"frame_count", image.frames.size()}, {"frames", frames}};
}

json modelDetails(const model::Model& native, const image::TextureStore& textures) {
    std::set<std::uint16_t> textureIds;
    std::set<std::uint8_t> skin, faceSkin, types, priorities;
    std::map<std::string, std::size_t> alpha;
    std::set<std::uint16_t> colors;
    for (const auto& face : native.faces) {
        if (face.textureId) textureIds.insert(*face.textureId);
        if (face.skin) faceSkin.insert(*face.skin);
        ++alpha[std::to_string(face.alpha)];
        colors.insert(face.color);
        types.insert(face.renderType);
        priorities.insert(face.priority);
    }
    for (const auto& vertex : native.vertices) if (vertex.skin) skin.insert(*vertex.skin);
    json bounds;
    if (!native.vertices.empty()) {
        const auto& v = native.vertices.front();
        std::array lo{v.x,v.y,v.z}, hi = lo;
        for (const auto& p : native.vertices) {
            const std::array xyz{p.x,p.y,p.z};
            for (int i = 0; i < 3; ++i) {
                lo[i] = std::min(lo[i], xyz[i]);
                hi[i] = std::max(hi[i], xyz[i]);
            }
        }
        bounds = {{"min",lo},{"max",hi}};
    }
    json refs = json::array();
    for (auto id : textureIds) refs.push_back({{"family","texture"},{"id",id},{"present",textures.contains(id)}});
    json document;
    try {
        const auto editable = graphics::ModelDocumentBuilder{}.build(native);
        json nodes = json::array(), meshes = json::array(), materials = json::array();
        for (const auto& node : editable.nodes) nodes.push_back({{"id",node.id},{"mesh",optional(node.mesh)},
                                                                  {"parent",optional(node.parent)},{"name",node.name}});
        for (const auto& mesh : editable.meshes) {
            std::map<graphics::model::Id,std::size_t> assigned;
            for (const auto& face : mesh.faces) if (face.material) ++assigned[*face.material];
            json counts = json::array();
            for (const auto& [material,faces] : assigned) {
                if (counts.size() == 256) break;
                counts.push_back({{"material",material},{"faces",faces}});
            }
            meshes.push_back({{"id",mesh.id},{"vertices",mesh.vertices.size()},{"edges",mesh.edges.size()},
                {"faces",mesh.faces.size()},{"projections",mesh.projections.size()},
                {"material_assignments",counts},{"distinct_materials",assigned.size()}});
        }
        for (const auto& material : editable.materials) {
            if (materials.size() == 256) break;
            materials.push_back({{"id", material.id}, {"base_texture", optional(material.baseColorTexture)},
                                 {"native_color", optional(material.nativeColor)}, {"opacity", material.opacity}});
        }
        document = {{"identity","document_local"},{"nodes",nodes},{"meshes",meshes},{"materials",materials},
                    {"material_count",editable.materials.size()},{"embedded_clips",editable.animations.size()}};
    } catch (const std::exception& error) {
        document = {{"diagnostic",error.what()}};
    }
    return {{"vertices",native.vertices.size()},{"faces",native.faces.size()},{"triangles",native.faces.size()},
            {"texture_bases",native.textureMappings.size()},{"bounds",bounds},{"references",refs},
            {"native_axes","cache X, down-positive Y, Z; 128 units per world tile"},
            {"native_color_count",colors.size()},{"native_alpha_histogram",alpha},{"render_types",types},
            {"priorities",priorities},{"vertex_skin_groups",skin},{"face_skin_groups",faceSkin},
            {"editable",document},{"compilation","Native compilation checks integer coordinates and smart deltas, texture bases, discrete skin groups, and native field widths."}};
}

void checkQuery(const AssetQuery& query) {
    if (!query.limit || query.limit > 250 || query.first > query.last || query.name.size() > 256) {
        throw ForgeError(ErrorKind::Target, "Use an ordered ID range, limit 1 through 250, and a name of at most 256 bytes");
    }
}

}

json AssetInspection::identity(std::string_view family, std::uint16_t id) const {
    json result{{"family", family}, {"id", id}, {"identity", "native"}};
    auto key = assetCatalogKey(cache_,family,id);
    if (!key.empty()) result["catalog_key"] = std::move(key);
    return result;
}

std::vector<std::string_view> AssetInspection::families() {
    std::vector<std::string_view> names(NativeFamilies.begin(),NativeFamilies.end());
    for (std::size_t i=0; i<std::variant_size_v<DefinitionDraft>; ++i) {
        names.push_back(definitionFamilyName(static_cast<DefinitionFamily>(i)));
    }
    std::ranges::sort(names);
    return names;
}

json AssetInspection::list(const AssetQuery& query) const {
    checkQuery(query);
    json entries = json::array(), next;
    const auto needle = folded(query.name);
    const auto add = [&](std::uint16_t id, json name, std::optional<std::uint32_t> hash = {},
                         std::string_view source = "native_definition") {
        if (!needle.empty() && (!name.is_string() || folded(name.get<std::string>()).find(needle) == std::string::npos)) return true;
        if (entries.size() == query.limit) {
            next = id;
            return false;
        }
        auto entry = identity(query.family,id);
        entry["name"] = name;
        entry["name_source"] = name.is_null() ? "unknown" : source;
        if (hash) entry["member_hash"] = *hash;
        entries.push_back(std::move(entry));
        return true;
    };
    if (sprite(query.family)) {
        auto members = image::SpriteStore(cache_, spriteArchive(query.family)).list();
        std::ranges::sort(members, {}, &image::SpriteMember::id);
        for (const auto& member : members) {
            if (member.id >= query.first && member.id <= query.last && !add(member.id, nullptr, member.nameHash)) break;
        }
    } else if (query.family == "font") {
        const font::FontStore store(cache_);
        auto all = store.listIds();
        std::ranges::sort(all);
        for (auto id : all)
            if (id >= query.first && id <= query.last && !add(id,store.name(id),{},"title_member")) break;
    } else if (query.family == "widget") {
        const interface::WidgetStore store(cache_);
        auto all = store.listIds();
        std::ranges::sort(all);
        for (auto id : all) {
            if (id < query.first || id > query.last) continue;
            const auto widget = store.read(id);
            const bool tooltip = widget->text.empty();
            const auto& label = tooltip ? widget->tooltip : widget->text;
            json name;
            if (!label.empty()) name = nativeTextUtf8(std::string_view(label).substr(0,256));
            if (!add(id,name,{},tooltip ? "widget_tooltip" : "widget_text")) break;
        }
    } else if (std::ranges::find(NativeFamilies,query.family) != NativeFamilies.end()) {
        auto all = ids(cache_,query.family);
        std::ranges::sort(all);
        for (auto id : all) if (id >= query.first && id <= query.last && !add(id,nullptr)) break;
    } else {
        visitDefinitions(cache_,definitionFamily(query.family),query.first,query.last,
            [&](auto id, const DefinitionDraft& draft) {
                const auto fields = definitionFields(draft);
                return add(id, fields.value("name",json(nullptr)));
            });
    }
    return {{"assets",entries},{"next_first",next}};
}

json AssetInspection::inspect(std::string_view family, std::uint16_t id) const {
    if (family == "widget" || family == "font" || family == "midi") return inspect(family,id,{});
    auto result = identity(family,id);
    if (family == "texture") {
        result["indexed"] = indexed(*image::TextureStore(cache_).read(id));
    } else if (sprite(family)) {
        const image::SpriteStore store(cache_,spriteArchive(family));
        const auto members = store.list();
        auto member = std::ranges::find(members,id,&image::SpriteMember::id);
        if (member == members.end()) throw ForgeError(ErrorKind::Target,"Sprite archive member is absent");
        result["member_hash"] = member->nameHash;
        result["indexed"] = indexed(store.read(id)->indexed);
    } else if (family == "model") {
        result["model"] = modelDetails(*model::ModelStore(cache_).read(id),image::TextureStore(cache_));
    } else if (family == "title_background") {
        if (id != 0) throw ForgeError(ErrorKind::Target,"The title background uses the single title slot 0");
        const image::TitleStore title(cache_);
        const auto bytes = title.jpegBytes();
        if (!bytes || bytes->empty()) throw ForgeError(ErrorKind::Target,"The title background is absent");
        const auto decoded = graphics::JpegReader{}.read(*bytes);
        result.update(json{{"encoding","jpeg"},{"stored_bytes",bytes->size()},{"dimensions",{decoded.width,decoded.height}}});
    } else if (family == "frame") {
        const auto frame = assets::animation::FrameStore(cache_).findFrame(id);
        if (!frame) throw ForgeError(ErrorKind::Target,"Native frame ID is absent");
        json transforms = json::array();
        for (const auto& transform : frame->frame().transforms) {
            transforms.push_back({{"slot",transform.slot},{"xyz",{transform.x,transform.y,transform.z}}});
        }
        result.update(json{{"delay",frame->frame().delay},{"transforms",transforms}});
    } else if (family == "frame_set") {
        const auto set = assets::animation::FrameStore(cache_).read(id);
        json frames = json::array(), slots = json::array();
        for (const auto& slot : set->skeleton.slots) slots.push_back({{"type",slot.type},{"groups",slot.groups}});
        for (const auto& frame : set->frames) {
            if (frames.size() == 512) break;
            frames.push_back({{"frame_id",frame.id},{"delay",frame.delay},{"transforms",frame.transforms.size()}});
        }
        result.update(json{{"frames",frames},{"frame_count",set->frames.size()},{"skeleton_slots",slots}});
    } else if (family == "region") {
        const region::RegionStore store(cache_);
        const auto region = store.read(id);
        const auto association = store.index();
        const auto& entry = *association.find(id);
        const location::LocationStore locations(cache_);
        const floor::FloorStore floors(cache_);
        std::map<std::uint16_t,std::size_t> definitions, surfaces;
        for (const auto& spawn : region->locations) ++definitions[spawn.definitionId];
        for (const auto& tile : region->tiles) {
            for (auto raw : {tile.underlay,tile.overlay}) if (raw != 0) ++surfaces[raw - 1];
        }
        json refs = json::array();
        for (const auto& [asset,count] : definitions) {
            if (refs.size() == 256) break;
            refs.push_back({{"family","location"},{"id",asset},{"uses",count},{"present",locations.contains(asset)}});
        }
        for (const auto& [asset,count] : surfaces) {
            refs.push_back({{"family","floor"},{"id",asset},{"uses",count},{"present",floors.contains(asset)}});
        }
        result.update(json{{"origin",{(id >> 8) * 64,(id & 255) * 64}},{"source_tiles",region->tiles.size()},
                           {"placements",region->locations.size()},{"distinct_location_ids",definitions.size()},
                           {"terrain_file",entry.terrainFileId},{"location_file",entry.locationFileId},{"references",refs}});
    } else {
        visitDefinitions(cache_,definitionFamily(family),id,id,[&](auto, const DefinitionDraft& draft) {
            result["fields"] = definitionFields(draft);
            auto& references = result["references"] = json::array();
            for (const auto& [field,target,present,error] : inspectDefinitionReferences(cache_,draft)) {
                json ref{{"field",field},{"family",ReferenceFamilies.at(static_cast<std::size_t>(target.asset))},{"id",target.id}};
                if (error) ref["error"] = *error;
                else ref["present"] = present;
                references.push_back(std::move(ref));
            }
            return false;
        });
        if (!result.contains("fields")) throw ForgeError(ErrorKind::Target,"Definition ID is absent");
    }
    return result;
}

json AssetInspection::usages(std::string_view family, std::uint16_t id, const AssetQuery& scope) const {
    checkQuery(scope);
    if (std::size_t(scope.last) - scope.first >= 1024) {
        throw ForgeError(ErrorKind::Target,"Usage queries require a source ID range of at most 1024");
    }
    json hits = json::array(), errors = json::array(), next;
    const auto append = [&](std::uint16_t source, json fields) {
        if (fields.empty()) return true;
        if (hits.size() == scope.limit) {
            next = source;
            return false;
        }
        hits.push_back({{"source",identity(scope.family,source)},{"fields",std::move(fields)}});
        return true;
    };
    if (scope.family == "model") {
        if (family != "texture") throw ForgeError(ErrorKind::Target,"Model usage queries support textures");
        const model::ModelStore store(cache_);
        for (unsigned source = scope.first; source <= scope.last; ++source) {
            try {
                const auto native = store.find(source);
                if (!native) continue;
                const auto uses = std::ranges::count_if(native->faces,[id](const auto& face) { return face.textureId == id; });
                if (uses && !append(source,json{{"texture_faces",uses}})) break;
            } catch (const std::exception& error) {
                if (errors.size() < 32) errors.push_back({{"id",source},{"message",error.what()}});
            }
        }
    } else if (scope.family == "widget") {
        if (family != "widget" && family != "model" && family != "sequence")
            throw ForgeError(ErrorKind::Target,"Widget usage queries support widgets, models and sequences");
        const interface::WidgetStore store(cache_);
        for (unsigned source = scope.first; source <= scope.last; ++source) {
            const auto widget = store.find(source);
            if (!widget) continue;
            auto fields = json::array();
            if (family == "widget") {
                if (widget->parentId == id) fields.push_back("parent");
                if (widget->hoverId == id) fields.push_back("hover");
                if (std::ranges::find(widget->children,id,&interface::WidgetChild::id) != widget->children.end())
                    fields.push_back("children");
            } else if (family == "model") {
                if (widget->modelId == id) fields.push_back("model");
                if (widget->secondaryModelId == id) fields.push_back("secondary_model");
            } else {
                if (widget->animationId == id) fields.push_back("sequence");
                if (widget->secondaryAnimationId == id) fields.push_back("secondary_sequence");
            }
            if (!append(source,std::move(fields))) break;
        }
    } else if (scope.family == "region") {
        if (family != "location" && family != "floor") {
            throw ForgeError(ErrorKind::Target,"Region usage queries support locations and floors");
        }
        const region::RegionStore store(cache_);
        for (unsigned source = scope.first; source <= scope.last; ++source) {
            try {
                const auto region = store.find(source);
                if (!region) continue;
                if (family == "location") {
                    const auto uses = std::ranges::count(region->locations,id,&region::Region::Location::definitionId);
                    if (uses && !append(source,json{{"placements",uses}})) break;
                } else if (id < 255) {
                    const auto underlay = std::ranges::count(region->tiles,id + 1,&region::Region::Tile::underlay);
                    const auto overlay = std::ranges::count(region->tiles,id + 1,&region::Region::Tile::overlay);
                    if ((underlay || overlay) && !append(source,json{{"underlays",underlay},{"overlays",overlay}})) break;
                }
            } catch (const std::exception& error) {
                if (errors.size() < 32) errors.push_back({{"id",source},{"message",error.what()}});
            }
        }
    } else {
        if (std::ranges::find(ReferenceFamilies,family) == ReferenceFamilies.end()) {
            throw ForgeError(ErrorKind::Target,"Unsupported referenced family");
        }
        visitDefinitions(cache_,definitionFamily(scope.family),scope.first,scope.last,
            [&](auto source, const DefinitionDraft& draft) {
                json fields = json::array();
                for (const auto& [field,ref] : definitionReferences(draft)) {
                    if (ref.id == id && ReferenceFamilies.at(static_cast<std::size_t>(ref.asset)) == family) fields.push_back(field);
                }
                return append(source,std::move(fields));
            });
    }
    return {{"target",identity(family,id)},{"usages",hits},{"next_first",next},{"errors",errors}};
}

}
