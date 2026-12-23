#include "live/ToolInspection.h"

#include <algorithm>
#include <optional>

#include "command/RecipeJson.h"
#include "image/ImageSession.h"
#include "model/ModelDraft.h"
#include "publication/CompileOptions.h"

namespace eld::forge::live {
namespace {
using Json = nlohmann::json;

std::uint32_t field(const Json& args, const char* name, std::uint32_t fallback) {
    return args.contains(name) ? recipe::number<std::uint32_t>(args.at(name)) : fallback;
}

template<class T>
Json nullable(const std::optional<T>& value) {
    return value ? Json(*value) : Json(nullptr);
}

Json vector3(math::Vec3 v) { return {v.x,v.y,v.z}; }

const char* elementName(ElementKind kind) {
    switch (kind) {
    case ElementKind::Face: return "face";
    case ElementKind::Edge: return "edge";
    case ElementKind::Vertex: return "vertex";
    }
    recipe::bad("Unknown geometry element");
}

Json describeFace(const graphics::model::Face& face, std::size_t& remainingCorners) {
    if (face.corners.size() > remainingCorners)
        recipe::bad("Too many corners in the requested page. Reduce the geometry limit.");
    remainingCorners -= face.corners.size();
    Json ids = Json::array(), vertices = Json::array(), edges = Json::array(), uv = Json::array();
    for (const auto& corner : face.corners) {
        ids.push_back(corner.id);
        vertices.push_back(corner.vertex);
        edges.push_back(corner.edge);
        if (corner.uv) uv.push_back({corner.uv->x,corner.uv->y});
        else uv.push_back(nullptr);
    }
    return {{"id",face.id},{"vertices",std::move(vertices)},{"edges",std::move(edges)},
        {"corners",std::move(ids)},{"uv",std::move(uv)},{"material",nullable(face.material)},
        {"projection",nullable(face.textureProjection)},{"group",nullable(face.nativeGroup)}};
}

Json frameIdentity(const ImageSession& session) {
    return {{"active_frame",session.activeFrame()},{"frame_count",session.previewFrameCount()},
            {"fixed_frames",session.fixedFrameCount()}};
}
}

Json inspectGeometry(const ModelDraft& draft, const Json& args) {
    recipe::keys(args,{"mesh","offset","limit","selection"});
    const auto& document = draft.document;
    const std::size_t offset = field(args,"offset",0);
    const std::size_t limit = field(args,"limit",128);
    if (limit < 1 || limit > 256) recipe::bad("Expected a geometry page size of 1 to 256");
    Json result{{"offset",offset},{"limit",limit},{"mesh",nullptr},{"counts",Json::object()}};
    std::size_t longest = 0;
    // Each collection uses the same cursor, including the selected mesh's elements.
    auto page = [&](const char* name, const auto& entries, auto describe) {
        const auto size = entries.size();
        longest = std::max(longest,size);
        result["counts"][name] = size;
        auto& items = result[name] = Json::array();
        for (auto i = offset; i < std::min(size,offset+limit); ++i) items.push_back(describe(entries[i]));
    };
    page("meshes",document.meshes,[](const auto& m) {
        return Json{{"id",m.id},{"name",m.name},{"vertices",m.vertices.size()},
                    {"edges",m.edges.size()},{"faces",m.faces.size()}};
    });
    page("nodes",document.nodes,[](const auto& n) {
        const auto& t = n.transform;
        return Json{{"id",n.id},{"name",n.name},{"mesh",nullable(n.mesh)},{"parent",nullable(n.parent)},
                    {"position",vector3(t.position)},{"scale",vector3(t.scale)},{"affine",t.affine.has_value()},
                    {"rotation",{t.rotation.x,t.rotation.y,t.rotation.z,t.rotation.w}}};
    });
    page("materials",document.materials,[](const auto& m) {
        return Json{{"id",m.id},{"name",m.name},{"color",vector3(m.color)},{"opacity",m.opacity},
                    {"texture",nullable(m.baseColorTexture)},{"native_colour",nullable(m.nativeColor)}};
    });
    page("textures",document.textures,[](const auto& t) {
        const auto* id = std::get_if<assets::image::TextureId>(&t.source);
        return Json{{"id",t.id},{"name",t.name},{"native_id",id ? Json(*id) : Json(nullptr)}};
    });
    const auto& meshes = document.meshes;
    const auto mesh = args.contains("mesh") ?
        std::ranges::find(meshes,field(args,"mesh",0),&graphics::model::Mesh::id) : meshes.begin();
    if (mesh == meshes.end() && args.contains("mesh"))
        throw ForgeError(ErrorKind::Selection,"Unknown mesh ID in this draft");
    const graphics::model::Mesh empty{};
    const auto& m = mesh == meshes.end() ? empty : *mesh;
    if (mesh != meshes.end()) result["mesh"] = m.id;
    page("vertices",m.vertices,[](const auto& v) {
        return Json{{"id",v.id},{"position",vector3(v.position)},{"group",nullable(v.nativeGroup)}};
    });
    page("edges",m.edges,[](const auto& e) {
        return Json{{"id",e.id},{"a",e.a},{"b",e.b},{"seam",e.seam},{"sharp",e.sharp}};
    });
    std::size_t remaining = 16384;
    page("faces",m.faces,[&](const auto& f) { return describeFace(f,remaining); });
    page("projections",m.projections,[](const auto& p) {
        return Json{{"id",p.id},{"vertices",p.vertices}};
    });
    auto& selections = result["selections"] = Json::object();
    for (const auto& [name,selection] : draft.selections)
        selections[name] = {{"mesh",selection.mesh},{"element",elementName(selection.kind)},{"count",selection.ids.size()}};
    if (args.contains("selection")) {
        const auto it = draft.selections.find(args.at("selection").get<std::string>());
        if (it == draft.selections.end()) throw ForgeError(ErrorKind::Selection,"Unknown model selection");
        page("selected_ids",it->second.ids,[](auto id) { return id; });
    }
    result["next_offset"] = offset+limit < longest ? Json(offset+limit) : Json(nullptr);
    return result;
}

Json inspectPixels(const ImageSession& session, const Json& args) {
    recipe::keys(args,{"x","y","width","height","frame","selection"});
    const auto frame = field(args,"frame",session.activeFrame());
    std::optional<graphics::RgbaImage> other;
    if (frame != session.activeFrame()) other = session.previewFrame(frame);
    const auto& image = other ? *other : session.draft();
    const auto x = field(args,"x",0), y = field(args,"y",0);
    const auto width = field(args,"width",1), height = field(args,"height",1);
    if (!width || !height || x >= image.width || y >= image.height || width > image.width-x ||
        height > image.height-y || std::uint64_t(width)*height > 4096)
        recipe::bad("Expected an in-frame rectangle of 1 to 4096 pixels");
    auto result = frameIdentity(session);
    result.update({{"frame",frame},{"editable",frame == session.activeFrame() || session.editableFrame(frame)},
                   {"width",image.width},{"height",image.height},{"bounds",{x,y,width,height}}});
    auto& selections = result["selections"] = Json::object();
    if (!other) {
        for (const auto& [name,selection] : session.selections()) {
            Json bounds = nullptr;
            if (selection.bounds) {
                const auto& b = *selection.bounds;
                bounds = {b.origin.x,b.origin.y,b.width,b.height};
            }
            selections[name] = {{"count",selection.count},{"bounds",std::move(bounds)}};
        }
    }
    const BitmapMask* mask = nullptr;
    if (args.contains("selection")) {
        const auto it = session.selections().find(args.at("selection").get<std::string>());
        if (other || it == session.selections().end())
            throw ForgeError(ErrorKind::Selection,"Choose a named selection on the active frame");
        mask = &it->second.mask;
    }
    std::string bits;
    auto& pixels = result["pixels"] = Json::array();
    for (auto row = y; row < y+height; ++row) {
        for (auto column = x; column < x+width; ++column) {
            const auto index = std::size_t(row)*image.width + column;
            const auto& p = image.pixels[index];
            pixels.push_back({p.red,p.green,p.blue,p.alpha});
            if (mask) bits += mask->pixels.at(index) ? '1' : '0';
        }
    }
    if (mask) result["bits"] = std::move(bits);
    return result;
}

Json inspectPalette(const ImageSession& session, const Json& args) {
    const auto compiled = session.compile(readImageOptions(args));
    auto result = frameIdentity(session);
    result.update({{"palette",compiled.image.palette},{"transparent_index",compiled.image.transparentIndex},
        {"canvas",{compiled.image.canvasWidth,compiled.image.canvasHeight}},
        {"original_colours",compiled.originalColours},{"resulting_colours",compiled.resultingColours},
        {"quantized",compiled.quantized},{"max_colour_error",compiled.maxColourError},
        {"mean_colour_error",compiled.meanColourError},{"transparency_changes",compiled.transparencyChanges},
        {"layout_changes",compiled.layoutChanges},{"warnings",compiled.warnings}});
    return result;
}

}
