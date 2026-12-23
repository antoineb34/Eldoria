#pragma once

#include "publication/CacheFingerprint.h"

#include <filesystem>
#include <memory>
#include <set>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "graphics/image/RgbaImage.h"
#include "render/camera/Projection.h"
#include "render/scene/RenderScene.h"
#include "world/Position.h"

namespace eld::cache { class Cache; }

namespace eld::forge {

class WorldInspection;
struct CommandSequence;

enum class CaptureStyle { SoftwarePreview, OpenGLPreview, LitWorld };
enum class CaptureView { Front, Back, Left, Right, Top, ThreeQuarter, Iso, Ground, Orbit, Seam, Explicit };

struct CaptureRequest {
    CaptureStyle style = CaptureStyle::LitWorld;
    CaptureView view = CaptureView::ThreeQuarter;
    render::Camera camera;
    graphics::Rgba background{25,51,76,255};
    std::optional<render::Environment> environment;
    float orbitYaw = .65f;
    float orbitPitch = .65f;
    std::optional<float> distance;
    std::optional<math::Vec3> focus;
    bool depth = false;
    bool normals = false;
    bool identification = false;
    bool wireframe = false;
};

struct PlacementRange {
    std::uint32_t firstIndex;
    std::uint32_t indexCount;
    std::uint16_t definition;
    std::uint8_t sourcePlane;
    std::size_t ordinal;
    std::optional<std::uint64_t> draftId;
    std::optional<std::uint64_t> group;
};

struct CaptureObject {
    std::optional<std::uint16_t> region;
    std::vector<int> terrainSourcePlanes;
    std::vector<PlacementRange> placements;
};

struct CaptureScene {
    render::RenderScene scene;
    std::vector<CaptureObject> objects;
    std::string revision;
    std::optional<world::TerrainOrigin> origin;
    std::optional<int> plane;
    std::optional<math::Vec3> focus;
    std::optional<render::ModelBounds> bounds;
    std::optional<std::uint16_t> modelId;
};

struct CaptureIdentification {
    std::uint32_t firstId;
    std::size_t object;
    std::size_t mesh;
    std::optional<std::uint32_t> material;
    std::uint32_t firstIndex;
    std::uint32_t triangleCount;
};

struct CaptureResult {
    graphics::RgbaImage color;
    graphics::RgbaImage depth;
    graphics::RgbaImage normals;
    graphics::RgbaImage identification;
    graphics::RgbaImage wireframe;
    std::vector<float> linearDepth;
    std::vector<CaptureIdentification> identifiers;
    render::Camera camera;
    std::string renderer;
    std::string driver;
    std::string vendor;
};

class WorldCapture {
public:
    WorldCapture(const cache::Cache& cache, const WorldInspection& inspection);
    ~WorldCapture();
    void invalidate(const std::set<std::uint16_t>& regions);
    CaptureScene scene(std::uint16_t centre, int plane, std::string revision);
    std::size_t builtRegions() const;

private:
    struct Resources;
    std::unique_ptr<Resources> resources_;
};

// Keep one capture context and its weak GPU model cache on the owning thread.
class CaptureRenderer {
public:
    CaptureRenderer();
    ~CaptureRenderer();
    CaptureResult render(const CaptureScene& scene, const CaptureRequest& request);

private:
    struct Resources;
    std::unique_ptr<Resources> resources_;
};

CaptureView parseCaptureView(std::string_view name);
CaptureRequest parseCaptureRequest(const nlohmann::json& spec);
CaptureScene worldCaptureScene(const cache::Cache& cache, const WorldInspection& inspection,
                               std::uint16_t centre, int plane, std::string revision);
CaptureScene modelCaptureScene(render::RenderObject object, std::string revision,
                               std::optional<std::uint16_t> modelId = {});
render::Camera resolveCamera(const CaptureScene& scene, const CaptureRequest& request);
CaptureResult capture(const CaptureScene& scene, const CaptureRequest& request);
nlohmann::json captureMetadata(const CaptureScene& scene, const CaptureRequest& request, const CaptureResult& result);
nlohmann::json pickCapture(const CaptureScene& scene, const CaptureRequest& request, float x, float y);
std::optional<render::ScreenPoint> projectCapture(const CaptureScene& scene, const CaptureRequest& request,
                                                 math::Vec3 scenePoint);

std::string contentFingerprint(std::string_view bytes);
std::string recipeFingerprint(const CommandSequence& recipe);

}
