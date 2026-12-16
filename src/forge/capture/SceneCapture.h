#pragma once

#include <filesystem>
#include <optional>
#include <string>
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

// Same bytes produce the same revision label. The caller selects an immutable
// or disposable cache; this fingerprint does not lock a live writer.
std::string cacheFingerprint(const std::filesystem::path& root);
std::string contentFingerprint(std::string_view bytes);
std::string recipeFingerprint(const CommandSequence& recipe);

}
