#pragma once

#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

#include "observation/DraftObserver.h"

namespace eld::elforge {

struct StudioCamera {
    forge::CaptureView view = forge::CaptureView::Iso;
    std::optional<float> distance;
    std::optional<math::Vec3> focus;
    std::optional<render::Camera> free;
    float yaw = .8f;
    float pitch = .6f;
    float speed = 16.f;

    forge::CaptureRequest request(std::uint32_t width, std::uint32_t height) const;
    void orbit(float dx, float dy);
    void zoom(float wheel, const forge::CaptureScene& scene, const render::Camera& camera);
    void move(const render::Camera& camera, math::Vec3 local);
};

struct StudioPreviewOptions {
    StudioCamera camera;
    std::uint32_t width = 640;
    std::uint32_t height = 400;
    bool compiled = false;
    bool followWorkingArea = true;
    std::optional<world::TerrainOrigin> worldOrigin;
    int worldPlane = 0;
    bool wire = false;
    bool vertices = false;
    bool normals = false;
    double animationTime = 0;
    forge::PreviewKind image = forge::PreviewKind::Modified;
    bool imageSurface = false;
    std::optional<std::size_t> imageFrame;
};

struct PreviewLine {
    math::Vec2 start, end;
    bool normal = false;
};

struct StudioFrame {
    graphics::RgbaImage image;
    std::shared_ptr<const ObservedScene> draft;
    std::optional<render::Camera> camera;
    std::optional<render::ModelBounds> bounds;
    std::vector<PreviewLine> lines;
    std::vector<math::Vec2> points;
    std::vector<std::uint16_t> regions;
    std::optional<world::TerrainOrigin> origin;
    int plane = 0;
    std::optional<math::Vec3> focus;
    std::size_t vertexCount = 0;
    std::size_t triangleCount = 0;
    std::size_t materials = 0;
    std::size_t textures = 0;
    std::chrono::milliseconds elapsed{};
    std::string metadata;
    std::string detail;
    std::string error;
};

StudioFrame renderStudioFrame(std::shared_ptr<const ObservedScene> draft, const StudioPreviewOptions& options);
render::Camera studioPickCamera(render::Camera softwareCamera);
std::optional<math::Vec3> studioPickPosition(const nlohmann::json& hit, const StudioFrame& frame, float x, float y);
std::optional<math::Vec3> pickStudioFocus(const StudioFrame& frame, float x, float y, bool compiled);

// A single running job and one replaceable pending request. Graphics callbacks
// here use the CPU capture path. Only the SDL thread uploads finished pixels.
class StudioPreviewWorker {
public:
    using Work = std::function<StudioFrame()>;
    struct Result {
        std::uint64_t request;
        StudioFrame frame;
    };

    StudioPreviewWorker();
    std::uint64_t submit(Work work);
    void cancelPending();
    std::optional<Result> take();

private:
    struct Job {
        std::uint64_t request;
        Work work;
    };
    void run(std::stop_token stop);

    std::mutex mutex_;
    std::condition_variable_any ready_;
    std::optional<Job> pending_;
    std::optional<Result> completed_;
    std::uint64_t serial_ = 0;
    std::jthread worker_;
};

}
