#include "../../../../diagnostics/Profile.h"

#include "capture/SceneCapture.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <map>
#include <tuple>

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include "graphics/model/ModelLibrary.h"
#include "graphics/region/RegionBuilder.h"
#include "graphics/region/picking/TerrainPicker.h"
#include "inspection/WorldInspection.h"
#include "model/ModelPicking.h"
#include "render/backend/opengl/OpenGLRenderer.h"
#include "render/backend/software/SoftwareRenderer.h"
#include "render/camera/CameraView.h"
#include "render/scene/Raycast.h"
#include "render/model/Pose.h"

namespace eld::forge {
namespace {

using nlohmann::json;
using namespace render;
using graphics::RgbaImage;
constexpr auto Pi = std::numbers::pi_v<float>;

auto xyz(math::Vec3 v) { return std::array{v.x,v.y,v.z}; }
auto rgba(graphics::Rgba v) { return std::array{v.red,v.green,v.blue,v.alpha}; }

bool finite(math::Vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

void requireEnvironment(const std::optional<Environment>& value) {
    if (!value) return;
    if (!finite(value->ambientLight) || !finite(value->sunlightColor) || !finite(value->sunlightDirection) ||
        !finite(value->fogColor) || !std::isfinite(value->waterTimeSeconds) ||
        std::abs(value->sunlightDirection.length() - 1.f) > .001f) {
        throw std::invalid_argument("Capture environment requires finite values and a unit sun direction");
    }
}

void extendBounds(CaptureScene& scene, const eld::render::Object& object) {
    if (!object.model)
        return;

    const auto& bounds = object.pose ? object.pose->bounds() : object.model->bounds;
    if (!bounds) return;

    if (!finite(bounds->minimum) ||
        !finite(bounds->maximum))
        return;

    const auto matrix = buildModelMatrix(object.transform);
    for (auto x : {bounds->minimum.x,bounds->maximum.x}) {
        for (auto y : {bounds->minimum.y,bounds->maximum.y}) {
            for (auto z : {bounds->minimum.z,bounds->maximum.z}) {
                const auto p = matrix.transformPoint({x,y,z});
                if (!finite(p))
                    continue;

                if (!scene.bounds) scene.bounds = ModelBounds{p,p};
                auto& [lo,hi] = *scene.bounds;
                lo = {std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
                hi = {std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
            }
        }
    }
}

RgbaImage makeImage(const Camera& camera) {
    return {camera.viewportWidth,camera.viewportHeight,
            std::vector<graphics::Rgba>(std::size_t(camera.viewportWidth)*camera.viewportHeight)};
}

RgbaImage visualizeDepth(const Camera& camera, const std::vector<float>& depth) {
    auto output = makeImage(camera);
    for (std::size_t i=0; i<depth.size(); ++i) {
        const float relative = std::isfinite(depth[i]) ?
            std::clamp((depth[i] - camera.nearPlane) / (camera.farPlane - camera.nearPlane),0.f,1.f) : 1.f;
        const auto shade = static_cast<std::uint8_t>(std::lround(255.f * (1.f-relative)));
        output.pixels[i] = {shade,shade,shade,255};
    }
    return output;
}

// Capturing from a CLI or viewport uses a dedicated context on the caller's
// thread. Restore the SDL context that was current before the capture.
class CaptureContext {
public:
    explicit CaptureContext(const Camera& camera)
        : previousWindow_(SDL_GL_GetCurrentWindow()), previous_(SDL_GL_GetCurrentContext()) {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,24);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,0);
        window_ = SDL_CreateWindow("Forge capture",camera.viewportWidth,camera.viewportHeight,
                                   SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        if (window_) context_ = SDL_GL_CreateContext(window_);
        if (!window_ || !context_) {
            const std::string message = SDL_GetError();
            close();
            throw std::runtime_error("Unable to create capture OpenGL context: "+message);
        }
        int width = 0, height = 0;
        if (!SDL_GetWindowSizeInPixels(window_,&width,&height) ||
            width != int(camera.viewportWidth) || height != int(camera.viewportHeight)) {
            close();
            throw std::runtime_error("Capture drawable does not match the requested dimensions");
        }
    }

    CaptureContext(const CaptureContext&) = delete;
    CaptureContext& operator=(const CaptureContext&) = delete;
    ~CaptureContext() { close(); }

private:
    void close() {
        if (context_) SDL_GL_DestroyContext(context_);
        if (window_) SDL_DestroyWindow(window_);
        if (previous_) SDL_GL_MakeCurrent(previousWindow_, previous_);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

    SDL_Window* previousWindow_;
    SDL_GLContext previous_;
    SDL_Window* window_ = nullptr;
    SDL_GLContext context_ = nullptr;
};

template<class T>
void flip(std::vector<T>& data, const Camera& camera) {
    for (std::size_t y=0; y<camera.viewportHeight/2; ++y) {
        auto row = data.begin() + y*camera.viewportWidth;
        std::swap_ranges(row,row+camera.viewportWidth,data.begin()+(camera.viewportHeight-1-y)*camera.viewportWidth);
    }
}

void openGLCapture(const eld::render::Scene& scene, const CaptureRequest& request, CaptureResult& result,
                   opengl::OpenGLRenderer& renderer) {
    using GL = opengl::OpenGLRenderer;
    const auto readString = [](GLenum field) {
        const auto* value = glGetString(field);
        return value ? std::string(reinterpret_cast<const char*>(value)) : std::string{};
    };
    result.renderer = readString(GL_RENDERER);
    result.driver = readString(GL_VERSION);
    result.vendor = readString(GL_VENDOR);
    glPixelStorei(GL_PACK_ALIGNMENT,1);
    const auto color = request.background;
    const math::Vec4 background{color.red/255.f,color.green/255.f,color.blue/255.f,color.alpha/255.f};
    const auto draw = [&](GL::FrameOptions options) {
        renderer.render(scene,options);
        auto image = makeImage(scene.camera);
        glReadPixels(0,0,image.width,image.height,GL_RGBA,GL_UNSIGNED_BYTE,image.pixels.data());
        flip(image.pixels,scene.camera);
        if (glGetError() != GL_NO_ERROR) throw std::runtime_error("OpenGL capture readback failed");
        return image;
    };
    result.color = draw({.clearColor=background});
    if (request.depth) {
        const auto& cam = scene.camera;
        result.linearDepth.resize(result.color.pixels.size());
        glReadPixels(0,0,cam.viewportWidth,cam.viewportHeight,GL_DEPTH_COMPONENT,GL_FLOAT,result.linearDepth.data());
        if (glGetError() != GL_NO_ERROR) throw std::runtime_error("OpenGL depth readback failed");
        flip(result.linearDepth,cam);
        for (auto& depth : result.linearDepth) {
            if (depth >= 1.f) depth = std::numeric_limits<float>::infinity();
            else {
                const double projected = request.style == CaptureStyle::OpenGLPreview ? 2.0*depth-1.0 : depth;
                depth = static_cast<float>(double(cam.farPlane)*cam.nearPlane /
                        (double(cam.farPlane) - projected*(cam.farPlane-cam.nearPlane)));
            }
        }
        result.depth = visualizeDepth(cam,result.linearDepth);
    }
    if (request.wireframe) result.wireframe = draw({.polygonMode=GL::PolygonMode::Wireframe,.clearColor=background});
    if (request.normals) result.normals = draw({.clearColor={0,0,0,1},.diagnostic=GL::DiagnosticPass::Normals});
    if (request.identification) {
        std::vector<GL::IdentificationRange> ranges;
        result.identification = draw({.clearColor={0,0,0,1},.diagnostic=GL::DiagnosticPass::Identifiers,.identification=&ranges});
        for (const auto& r : ranges) {
            result.identifiers.push_back({r.firstId,r.object,r.mesh,r.material,r.firstIndex,r.triangleCount});
        }
    }
}

json rangeMetadata(const CaptureObject& object) {
    json placements = json::array();
    for (const auto& p : object.placements) {
        placements.push_back({{"first_index",p.firstIndex},{"index_count",p.indexCount},{"definition",p.definition},
            {"source_plane",p.sourcePlane},{"ordinal",p.ordinal},
            {"draft_placement",p.draftId ? json(std::to_string(*p.draftId)) : json(nullptr)},
            {"draft_group",p.group ? json(std::to_string(*p.group)) : json(nullptr)}});
    }
    return placements;
}

}

struct WorldCapture::Resources {
    Resources(const cache::Cache& cache, const WorldInspection& source)
        : inspection(source), textureStore(cache), textures(textureStore), modelStore(cache),
          models(modelStore, textures), builder(inspection.floors(), modelStore, textures, models) {}

    CaptureScene regionScene(std::uint16_t id, world::TerrainOrigin origin, int plane) {
        CaptureScene result;
        const auto& world = inspection.world();
        const auto& region = *world.region(id);
        auto built = builder.build(region,origin,{.plane=std::size_t(plane)});
        if (built.terrain && built.terrain->object.model) {
            result.objects.push_back({.region=id,.terrainSourcePlanes=std::move(built.terrain->sourcePlanes)});
            extendBounds(result,built.terrain->object);
            result.scene.objects.push_back(std::move(built.terrain->object));
        }
        for (std::size_t i=0; i<built.scenery.objects.size(); ++i) {
            const auto& authored = built.scenery.placements.at(i);
            auto& object = built.scenery.objects[i];

            if (!object.model)
                continue;

            CaptureObject meaning{.region=id};
            const auto add = [&](std::size_t ordinal, std::uint32_t first, std::uint32_t count) {
                const auto& location = region.location(ordinal);
                meaning.placements.push_back({first,count,location.id,location.sourcePlane,ordinal});
            };
            if (authored.direct) add(*authored.direct,0,std::numeric_limits<std::uint32_t>::max());
            for (const auto& range : authored.ranges) add(range.locationIndex,range.firstIndex,range.indexCount);
            result.objects.push_back(std::move(meaning));
            extendBounds(result,object);
            result.scene.objects.push_back(std::move(object));
        }
        return result;
    }

    const WorldInspection& inspection;
    assets::image::TextureStore textureStore;
    graphics::TextureLibrary textures;
    assets::model::ModelStore modelStore;
    graphics::ModelLibrary models;
    graphics::RegionBuilder builder;
    std::optional<std::pair<std::uint16_t, int>> view;
    std::map<std::uint16_t, CaptureScene> regions;
    std::size_t built = 0;
};

WorldCapture::WorldCapture(const cache::Cache& cache, const WorldInspection& inspection)
    : resources_(std::make_unique<Resources>(cache, inspection)) {}
WorldCapture::~WorldCapture() = default;

void WorldCapture::invalidate(const std::set<std::uint16_t>& regions) {
    for (const auto id : regions) resources_->regions.erase(id);
}

std::size_t WorldCapture::builtRegions() const { return resources_->built; }

CaptureScene WorldCapture::scene(std::uint16_t centre, int plane, std::string revision) {
    auto& resources = *resources_;
    const auto& world = resources.inspection.world();
    const auto* central = world.region(centre);
    if (!central || plane < 0 || plane > 3) throw ForgeError(ErrorKind::Target, "Capture region or plane is absent");
    const auto origin = central->origin();
    CaptureScene result{.revision=std::move(revision), .origin=world::TerrainOrigin{origin.x+32,origin.y+32},
                        .plane=plane, .focus=math::Vec3{0,central->plane(plane).terrain().corner({32,32}).height,0}};
    if (resources.view != std::pair{centre, plane}) {
        resources.view = {centre, plane};
        resources.regions.clear();
    }
    auto ids = world.loadedRegionIds();
    std::ranges::sort(ids);
    for (const auto id : ids) {
        auto found = resources.regions.find(id);
        eld::diagnostics::renderCacheLookup(found != resources.regions.end());
        if (found == resources.regions.end()) {
            found = resources.regions.emplace(id, resources.regionScene(id, *result.origin, plane)).first;
            ++resources.built;
        }
        const auto& part = found->second;
        for (auto meaning : part.objects) {
            for (auto& range : meaning.placements) {
                if (const auto p = resources.inspection.session().placementAt(id,range.ordinal)) {
                    range.draftId = static_cast<std::uint64_t>(p->id);
                    if (const auto* group = resources.inspection.session().groupFor(p->id)) {
                        range.group = static_cast<std::uint64_t>(group->id);
                    }
                }
            }
            result.objects.push_back(std::move(meaning));
        }
        for (const auto& object : part.scene.objects) {
            extendBounds(result, object);
            result.scene.objects.push_back(object);
        }
    }
    return result;
}

CaptureScene worldCaptureScene(const cache::Cache& cache, const WorldInspection& inspection,
                               std::uint16_t centre, int plane, std::string revision) {
    return WorldCapture(cache, inspection).scene(centre, plane, std::move(revision));
}

CaptureScene modelCaptureScene(eld::render::Object object, std::string revision, std::optional<std::uint16_t> modelId) {
    CaptureScene scene{.revision=std::move(revision),.modelId=modelId};
    if (!object.model) throw ForgeError(ErrorKind::Target,"Model preview has no render model");
    extendBounds(scene,object);
    scene.scene.objects.push_back(std::move(object));
    scene.objects.emplace_back();
    return scene;
}

Camera resolveCamera(const CaptureScene& scene, const CaptureRequest& request) {
    auto camera = request.camera;
    if (!camera.viewportWidth || !camera.viewportHeight || camera.viewportWidth > 2048 ||
        camera.viewportHeight > 2048 || !(camera.nearPlane > 0 && camera.farPlane > camera.nearPlane) ||
        !(camera.verticalFov > .05f && camera.verticalFov < Pi-.05f) || !std::isfinite(camera.farPlane) ||
        camera.farPlane > 1000000.f || !finite(camera.position) || !finite(camera.rotation)) {
        throw std::invalid_argument("Invalid capture viewport, perspective, or clipping range");
    }
    requireEnvironment(request.environment);
    const bool lit = request.style == CaptureStyle::LitWorld;
    if (request.view == CaptureView::Explicit) {
        if (lit && camera.rotation.z != 0) throw std::invalid_argument("LitWorld cameras do not support roll");
        return camera;
    }
    const auto bounds = scene.bounds.value_or(ModelBounds{{-1,-1,-1},{1,1,1}});
    const auto center = request.focus.value_or(scene.focus.value_or((bounds.minimum+bounds.maximum)*.5f));
    if (!finite(center)) throw std::invalid_argument("Capture focus is invalid");
    const auto radius = std::max({.1f,(bounds.maximum-center).length(),(bounds.minimum-center).length()});
    const auto horizontalFov = std::atan(std::tan(camera.verticalFov/2)*camera.viewportWidth/camera.viewportHeight);
    const auto fit = radius/std::sin(std::min(horizontalFov,camera.verticalFov/2))*1.12f + camera.nearPlane;
    const auto distance = request.distance.value_or(scene.origin ? 82.f : fit);
    if (!(distance > camera.nearPlane && distance < camera.farPlane)) {
        throw std::invalid_argument("Capture distance must lie within the clipping range");
    }
    math::Vec3 from;
    switch (request.view) {
    case CaptureView::Front: from={0,0,1}; break;
    case CaptureView::Back: from={0,0,-1}; break;
    case CaptureView::Left: from={-1,0,0}; break;
    case CaptureView::Right: from={1,0,0}; break;
    case CaptureView::Top: from={0,1,0}; break;
    case CaptureView::ThreeQuarter: from={.6f,.57f,1}; break;
    case CaptureView::Iso: from={1,1,1}; break;
    case CaptureView::Ground: from={.2f,.09f,1}; break;
    case CaptureView::Seam: from={1,.9f,0}; break;
    case CaptureView::Orbit:
        from={std::cos(request.orbitPitch)*std::sin(request.orbitYaw),std::sin(request.orbitPitch),
              std::cos(request.orbitPitch)*std::cos(request.orbitYaw)};
        break;
    case CaptureView::Explicit: break;
    }
    if (!finite(from)) throw std::invalid_argument("Capture orbit is invalid");
    const auto forward = from.normalized()*-1.f;
    auto focus = center;
    if (request.view == CaptureView::Seam && !request.focus && scene.origin) focus.x += 32;
    const auto orbit = request.view == CaptureView::Ground && !request.distance ? 16.f : distance;
    camera.position = focus-forward*orbit;
    camera.rotation = {std::asin(std::clamp(lit ? forward.y : -forward.y,-1.f,1.f)),
        from.x == 0 && from.z == 0 ? 0.f : std::atan2(lit ? -forward.x : forward.x,lit ? -forward.z : forward.z),0};
    return camera;
}

struct CaptureRenderer::Resources {
    std::optional<std::tuple<unsigned, unsigned, CaptureStyle>> dimensions;
    std::unique_ptr<CaptureContext> context;
    std::unique_ptr<opengl::OpenGLRenderer> renderer;
};

CaptureRenderer::CaptureRenderer() : resources_(std::make_unique<Resources>()) {}
CaptureRenderer::~CaptureRenderer() = default;

CaptureResult capture(const CaptureScene& submitted, const CaptureRequest& request) {
    return CaptureRenderer{}.render(submitted, request);
}

CaptureResult CaptureRenderer::render(const CaptureScene& submitted, const CaptureRequest& request) {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::Rendering);
    eld::render::Scene scene = submitted.scene;
    scene.camera = resolveCamera(submitted,request);
    if (request.environment && request.style != CaptureStyle::LitWorld) {
        throw std::invalid_argument("Render environments require the LitWorld style");
    }
    scene.environment = request.environment;
    CaptureResult result{.camera=scene.camera};
    // Preview projection expects native model winding. A world capture uses
    // scene axes (Z south) instead: terrain is upward-facing, and each placed
    // model has the Z reflection from locationRenderTransform, baked into
    // batched triangles or still in the instance transform. Correct culling
    // here without changing index order, placement ranges or LitWorld.
    const bool worldPreview = submitted.origin.has_value();
    if (request.style != CaptureStyle::SoftwarePreview) {
        auto& state = *resources_;
        const auto dimensions = std::tuple{scene.camera.viewportWidth, scene.camera.viewportHeight, request.style};
        if (state.dimensions != dimensions) {
            state.renderer.reset();
            state.context.reset();
            state.dimensions.reset();
            state.context = std::make_unique<CaptureContext>(scene.camera);
            using GL = opengl::OpenGLRenderer;
            state.renderer = std::make_unique<GL>(request.style == CaptureStyle::LitWorld
                ? GL::Style::LitWorld : GL::Style::UnlitPreview);
            state.dimensions = dimensions;
        }
        // The private capture context can be reused for a model after a map.
        if (request.style == CaptureStyle::OpenGLPreview) glFrontFace(worldPreview ? GL_CW : GL_CCW);
        openGLCapture(scene, request, result, *state.renderer);
        return result;
    }
    if (request.normals || request.identification || request.wireframe) {
        throw std::invalid_argument("Normals, identification and wireframe require an OpenGL capture");
    }
    const auto bg = request.background;
    using Winding = SoftwareRenderer::Winding;
    const std::vector<Winding> winding(worldPreview ? scene.objects.size() : 0, Winding::Reversed);
    const auto frame = SoftwareRenderer{}.render(scene,{bg.red,bg.green,bg.blue,bg.alpha},winding);
    result.renderer = "Eldoria SoftwareRenderer";
    result.driver = "CPU";
    result.color = makeImage(scene.camera);
    for (std::size_t i=0; i<result.color.pixels.size(); ++i) {
        const auto& pixel = frame.color().data()[i];
        result.color.pixels[i] = {pixel.red,pixel.green,pixel.blue,pixel.alpha};
    }
    if (request.depth) {
        result.linearDepth.reserve(result.color.pixels.size());
        for (std::uint32_t y=0; y<scene.camera.viewportHeight; ++y) {
            for (std::uint32_t x=0; x<scene.camera.viewportWidth; ++x) {
                result.linearDepth.push_back(frame.depth().at(x,y));
            }
        }
        result.depth = visualizeDepth(scene.camera,result.linearDepth);
    }
    return result;
}

json captureMetadata(const CaptureScene& scene, const CaptureRequest& request, const CaptureResult& result) {
    const auto& c = result.camera;
    json output{{"format","eldoria.capture"},{"version",1},{"revision",scene.revision},
       {"renderer",result.renderer},{"driver",result.driver},{"vendor",result.vendor},
       {"style",request.style==CaptureStyle::LitWorld ? "lit_world" : request.style==CaptureStyle::OpenGLPreview ? "gl_preview" : "software_preview"},
       {"dimensions",{c.viewportWidth,c.viewportHeight}},{"projection","perspective"},
       {"camera",{{"position",xyz(c.position)},{"rotation_radians",xyz(c.rotation)},{"vertical_fov_radians",c.verticalFov},
                  {"near",c.nearPlane},{"far",c.farPlane}}},{"background_rgba",rgba(request.background)},
       {"coordinates","scene X east, Y up, Z south; screen origin top left"},
       {"origin",scene.origin ? json::array({scene.origin->x,scene.origin->y}) : json(nullptr)},
       {"effective_plane",scene.plane ? json(*scene.plane) : json(nullptr)}};
    output["bounds"] = scene.bounds ? json{{"min",xyz(scene.bounds->minimum)},{"max",xyz(scene.bounds->maximum)}} : json(nullptr);
    if (scene.modelId) output["model"] = *scene.modelId;
    output["environment"] = nullptr;
    if (request.environment) {
        const auto& e = *request.environment;
        output["environment"] = {{"ambient",xyz(e.ambientLight)},{"sun_colour",xyz(e.sunlightColor)},
            {"sun_direction",xyz(e.sunlightDirection)},{"fog",xyz(e.fogColor)},{"shadows",e.shadows},
            {"pixel_mipmaps",e.pixelMipmaps},{"water_time_seconds",e.waterTimeSeconds}};
    }
    if (request.depth) output["depth"] = {{"units","positive linear forward view depth"},{"missing","infinity"},
                                           {"visualization","near white, far and missing black"}};
    if (request.normals) output["normals"] = "scene-space signed XYZ remapped to RGB";
    if (request.identification) {
        auto& id = output["identification"];
        id = {{"encoding","R + 256 G + 65536 B; 0 background"},
              {"policy","masked < 0.5 and zero-alpha blended fragments are skipped; surviving fragments depth-test without blending"},
              {"ranges",json::array()},{"objects",json::array()}};
        for (const auto& r : result.identifiers) id["ranges"].push_back({{"first_id",r.firstId},{"object",r.object},
            {"mesh",r.mesh},{"first_index",r.firstIndex},{"triangle_count",r.triangleCount},
            {"material",r.material ? json(*r.material) : json(nullptr)}});
        for (std::size_t i=0; i<scene.objects.size(); ++i) {
            const auto& obj = scene.objects[i];
            id["objects"].push_back({{"object",i},{"region",obj.region ? json(*obj.region) : json(nullptr)},
                {"terrain_source_planes_by_mesh",obj.terrainSourcePlanes},{"placement_ranges",rangeMetadata(obj)}});
        }
    }
    if (scene.origin) output["warnings"] = {"Static region submission. Actors, dynamic effects and client UI are absent."};
    return output;
}

std::optional<ScreenPoint> projectCapture(const CaptureScene& scene, const CaptureRequest& request, math::Vec3 point) {
    const auto cam = resolveCamera(scene,request);
    if (!finite(point)) throw std::invalid_argument("Projected point must be finite");
    if (request.style != CaptureStyle::LitWorld) {
        const auto projected = projectPoint(point,buildViewMatrix(cam),buildProjectionMatrix(cam),cam);
        if (projected.depth < cam.nearPlane || projected.depth > cam.farPlane) return std::nullopt;
        return projected;
    }
    const auto view = buildCameraView(cam);
    const auto offset = point-cam.position;
    const auto depth = offset.dot(view.forward);
    if (depth < cam.nearPlane || depth > cam.farPlane) return std::nullopt;
    return ScreenPoint{(.5f+.5f*offset.dot(view.right)*view.horizontalProjectionScale/depth)*cam.viewportWidth,
                       (.5f-.5f*offset.dot(view.up)*view.verticalProjectionScale/depth)*cam.viewportHeight,depth};
}

json pickCapture(const CaptureScene& input, const CaptureRequest& request, float x, float y) {
    if (input.origin && request.style != CaptureStyle::LitWorld)
        throw std::invalid_argument("Terrain picking requires LitWorld");
    const auto projection = request.style == CaptureStyle::SoftwarePreview ? RaycastProjection::SoftwarePreview :
        request.style == CaptureStyle::OpenGLPreview ? RaycastProjection::OpenGLPreview : RaycastProjection::LitWorld;
    auto scene = input.scene;
    scene.camera = resolveCamera(input,request);
    json output{{"revision",input.revision},{"pixel",{x,y}},{"object",nullptr},{"terrain",nullptr}};
    if (!input.origin) output["geometry"] = nullptr;
    // Match the display pixel used by the editor for both the triangle hit
    // and the subsequent nearest edge and vertex tests.
    if (projection != RaycastProjection::LitWorld) {
        x = std::floor(x) + .5f;
        y = std::floor(y) + .5f;
    }
    if (const auto hit = raycast(scene,x,y,projection)) {
        if (!input.origin && request.style != CaptureStyle::LitWorld) {
            if (const auto polygon = projectModelFace(scene,*hit)) {
                const auto nearest = [&](ElementKind kind) {
                    const auto id = polygon->pick(kind,x,y);
                    return id ? json(*id) : json(nullptr);
                };
                output["geometry"] = {{"mesh",polygon->mesh},{"face",polygon->face},
                    {"vertex",nearest(ElementKind::Vertex)},{"edge",nearest(ElementKind::Edge)}};
            }
        }
        output["object"] = {{"index",hit->objectIndex},{"mesh",hit->meshIndex},{"first_index",hit->firstIndex},{"depth",hit->depth}};
        if (hit->objectIndex < input.objects.size()) {
            const auto& obj = input.objects[hit->objectIndex];
            if (obj.region) output["object"]["region"] = *obj.region;
            for (const auto& p : obj.placements) {
                if (hit->firstIndex >= p.firstIndex && hit->firstIndex-p.firstIndex < p.indexCount) {
                    output["object"]["definition"] = p.definition;
                    output["object"]["placement"] = p.draftId ? json(std::to_string(*p.draftId)) : json(nullptr);
                    break;
                }
            }
        }
    }
    if (input.origin && input.plane) {
        std::vector<graphics::TerrainPickSurface> surfaces;
        for (std::size_t i=0; i<input.objects.size(); ++i) {
            const auto& layers = input.objects[i].terrainSourcePlanes;
            const auto& object = scene.objects.at(i);
            if (!layers.empty()) surfaces.push_back({*object.model,object.transform.position,*input.plane,layers});
        }
        if (const auto hit = graphics::TerrainPicker{}.pickLayer(surfaces,scene.camera,*input.origin,x,y)) {
            output["terrain"] = {{"tile",{hit->tile.x,hit->tile.y}},{"effective_plane",hit->tile.plane},
                                  {"source_plane",hit->sourcePlane},{"world_position",xyz(hit->worldPosition)}};
        }
    }
    return output;
}

}
