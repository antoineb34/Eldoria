#include "observation/StudioPreview.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <utility>

#include <nlohmann/json.hpp>

#include "image/ImageSession.h"
#include "model/ModelSession.h"
#include "render/backend/software/SoftwareMeshProjector.h"
#include "render/picking/SceneRay.h"
#include "render/scene/Pose.h"

namespace eld::elforge {

namespace {

math::Vec3 forward(const render::Camera& camera) {
    const auto pitch = camera.rotation.x;
    const auto yaw = camera.rotation.y;
    return {std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
}

const forge::CaptureScene& sceneFor(const StudioDraft& draft, bool compiled) {
    if (const auto* world = std::get_if<forge::CaptureScene>(&draft)) return *world;
    const auto& model = std::get<ObservedModel>(draft);
    return compiled && model.compiled ? *model.compiled : model.editable;
}

forge::CaptureScene onSurface(const forge::ImageSession& session) {
    const auto& image = session.draft();
    const float aspect = static_cast<float>(image.width) / image.height;
    const float w = std::min(1.f, aspect);
    const float h = std::min(1.f, 1.f / aspect);
    render::RenderModel model;
    model.materials.push_back({.texture = session.previewTexture(), .alphaMode = render::AlphaMode::Blended,
                               .doubleSided = true, .unlit = true});
    model.meshes.push_back({
        .vertices = {{{-w,-h,0},{0,0,1},{0,1}}, {{w,-h,0},{0,0,1},{1,1}},
                     {{w,h,0},{0,0,1},{1,0}}, {{-w,h,0},{0,0,1},{0,0}}},
        .indices = {0,1,2,0,2,3},
        .sections = {{0,6,0}}
    });
    return forge::modelCaptureScene({.model = render::RenderModel::create(std::move(model))}, {});
}

void addDiagnostics(StudioFrame& frame, const forge::CaptureScene& scene, const StudioPreviewOptions& options) {
    constexpr std::size_t Limit = 10000;
    const auto& camera = *frame.camera;
    const auto view = render::buildViewMatrix(camera);
    const auto projection = render::buildProjectionMatrix(camera);
    for (const auto& object : scene.scene.objects) {
        if (!object.visible || !object.model) continue;
        frame.materials += object.model->materials.size();
        frame.textures += std::ranges::count_if(object.model->materials, [](const auto& material) {
            return material.texture != nullptr;
        });
        for (std::size_t meshIndex = 0; meshIndex < object.model->meshes.size(); ++meshIndex) {
            const auto& mesh = object.model->meshes[meshIndex];
            frame.vertexCount += mesh.vertices.size();
            frame.triangleCount += mesh.indices.size() / 3;
            if (scene.origin || (!options.wire && !options.vertices && !options.normals)) continue;
            const auto posed = object.pose ? render::deformVertices(mesh,object.pose->meshes()[meshIndex])
                : std::vector<render::RenderVertex>{};
            const auto& source = object.pose ? posed : mesh.vertices;
            const auto projected = render::SoftwareMeshProjector{}.project(source, object.transform, camera);
            const auto& vertices = projected.vertices;
            const auto xy = [](const auto& vertex) { return math::Vec2{vertex.screen.x, vertex.screen.y}; };
            if (options.wire) {
                for (std::size_t i = 0; i + 2 < mesh.indices.size() && frame.lines.size() < Limit; i += 3) {
                    for (std::size_t edge = 0; edge < 3; ++edge) {
                        const auto& a = vertices[mesh.indices[i + edge]];
                        const auto& b = vertices[mesh.indices[i + (edge + 1) % 3]];
                        if (a.valid && b.valid) frame.lines.push_back({xy(a), xy(b)});
                    }
                }
            }
            const auto transform = render::buildModelMatrix(object.transform);
            const auto scale = scene.bounds ? (scene.bounds->maximum - scene.bounds->minimum).length() * .035f : 1.f;
            for (std::size_t i = 0; i < vertices.size(); ++i) {
                if (!vertices[i].valid) continue;
                if (options.vertices && frame.points.size() < Limit) frame.points.push_back(xy(vertices[i]));
                if (options.normals && frame.lines.size() < Limit) {
                    const auto& vertex = source[i];
                    const auto end = render::projectPoint(
                        transform.transformPoint(vertex.position + vertex.normal * scale), view, projection, camera);
                    if (end.depth >= camera.nearPlane && std::isfinite(end.x) && std::isfinite(end.y))
                        frame.lines.push_back({xy(vertices[i]), {end.x,end.y}, true});
                }
            }
        }
    }
}

}

forge::CaptureRequest StudioCamera::request(std::uint32_t width, std::uint32_t height) const {
    forge::CaptureRequest result;
    result.style = forge::CaptureStyle::SoftwarePreview;
    result.background = {24,33,41,255};
    result.view = free ? forge::CaptureView::Explicit : view;
    result.camera = free.value_or(render::Camera{.nearPlane = .025f, .farPlane = 10000.f});
    result.camera.viewportWidth = width;
    result.camera.viewportHeight = height;
    result.orbitYaw = yaw;
    result.orbitPitch = pitch;
    result.distance = distance;
    result.focus = focus;
    return result;
}

void StudioCamera::orbit(float dx, float dy) {
    if (!free) {
        if (view != forge::CaptureView::Orbit) {
            switch (view) {
            case forge::CaptureView::Front: yaw = 0; pitch = 0; break;
            case forge::CaptureView::Back: yaw = std::numbers::pi_v<float>; pitch = 0; break;
            case forge::CaptureView::Left: yaw = -std::numbers::pi_v<float> / 2; pitch = 0; break;
            case forge::CaptureView::Right: yaw = std::numbers::pi_v<float> / 2; pitch = 0; break;
            case forge::CaptureView::Top: yaw = 0; pitch = 1.53f; break;
            case forge::CaptureView::Ground: yaw = .2f; pitch = .09f; break;
            default: yaw = .7854f; pitch = .6155f; break;
            }
        }
        view = forge::CaptureView::Orbit;
        yaw -= dx * .008f;
        pitch = std::clamp(pitch + dy * .008f, -1.53f, 1.53f);
        return;
    }
    free->rotation.y += dx * .008f;
    free->rotation.x = std::clamp(free->rotation.x + dy * .008f, -1.53f, 1.53f);
}

void StudioCamera::zoom(float wheel, const forge::CaptureScene& scene, const render::Camera& camera) {
    if (free) {
        free->position = free->position + forward(*free) * (wheel * speed * .15f);
        return;
    }
    const auto centre = focus.value_or(scene.focus.value_or(scene.bounds
        ? (scene.bounds->minimum + scene.bounds->maximum) * .5f : math::Vec3{}));
    const auto current = distance.value_or((camera.position - centre).length());
    distance = std::clamp(current * std::pow(.83f, wheel), .08f, camera.farPlane * .95f);
}

void StudioCamera::move(const render::Camera& camera, math::Vec3 local) {
    if (!free) free = camera;
    const auto direction = forward(*free);
    const math::Vec3 right{std::cos(free->rotation.y),0,-std::sin(free->rotation.y)};
    free->position = free->position + right * local.x + math::Vec3{0,local.y,0} + direction * local.z;
}

StudioFrame renderStudioFrame(std::shared_ptr<const ObservedScene> draft, const StudioPreviewOptions& options) {
    StudioFrame frame{.draft = std::move(draft)};
    const auto& content = frame.draft->draft;
    std::optional<forge::CaptureScene> temporary;
    if (const auto* image = std::get_if<ObservedImage>(&content)) {
        if (!options.imageSurface) {
            frame.image = options.imageFrame ? image->session->previewFrame(*options.imageFrame)
                : image->session->preview({.kind = options.image}).pixels;
            return frame;
        }
        temporary = onSurface(*image->session);
    }
    if (const auto* model = std::get_if<ObservedModel>(&content);
        model && !options.compiled && model->animation) {
        auto playback = *model->animation;
        playback.player.seekMilliseconds(options.animationTime);
        temporary = forge::modelCaptureScene(playback.object(), model->editable.revision);
    }
    const auto& scene = temporary ? *temporary : sceneFor(content, options.compiled);
    const auto request = options.camera.request(options.width, options.height);
    auto capture = forge::capture(scene, request);
    auto metadata = forge::captureMetadata(scene,request,capture);
    if (const auto* model = std::get_if<ObservedModel>(&content); model && !options.compiled && model->animation) {
        metadata["animation_clip"] = model->clip;
        metadata["animation_time_ms"] = options.animationTime;
    }
    frame.metadata = metadata.dump();
    frame.image = std::move(capture.color);
    frame.camera = capture.camera;
    frame.bounds = scene.bounds;
    frame.origin = scene.origin;
    frame.focus = scene.focus;
    std::set<std::uint16_t> regions;
    for (const auto& object : scene.objects) {
        if (object.region) regions.insert(*object.region);
    }
    frame.regions.assign(regions.begin(), regions.end());
    addDiagnostics(frame, scene, options);
    return frame;
}

render::Camera studioPickCamera(render::Camera camera) {
    // The software camera looks along +Z. Lit picking uses -Z with
    // the opposite horizontal screen basis for the equivalent world ray.
    camera.rotation.x = -camera.rotation.x;
    camera.rotation.y += std::numbers::pi_v<float>;
    return camera;
}

std::optional<math::Vec3> studioPickPosition(const nlohmann::json& hit, const StudioFrame& frame, float x, float y) {
    const auto camera = studioPickCamera(*frame.camera);
    const auto ray = render::makeSceneRay(camera,camera.viewportWidth-x,y);
    if (!ray) return {};
    const auto& object = hit.at("object");
    if (!object.is_null()) return ray->origin + ray->direction * object.at("depth").get<float>();
    const auto& terrain = hit.at("terrain");
    if (terrain.is_null() || !frame.origin) return {};
    const auto& p = terrain.at("world_position");
    return math::Vec3{p.at(0).get<float>() - frame.origin->x,p.at(2).get<float>(),
                      frame.origin->y - p.at(1).get<float>()};
}

std::optional<math::Vec3> pickStudioFocus(const StudioFrame& frame, float x, float y, bool compiled) {
    if (!frame.camera || !frame.draft || std::holds_alternative<ObservedImage>(frame.draft->draft)) return {};
    const auto& scene = sceneFor(frame.draft->draft, compiled);
    const auto camera = studioPickCamera(*frame.camera);
    const auto hit = forge::pickCapture(scene, {.style = forge::CaptureStyle::LitWorld,
        .view = forge::CaptureView::Explicit, .camera = camera}, camera.viewportWidth - x, y);
    return studioPickPosition(hit,frame,x,y);
}

StudioPreviewWorker::StudioPreviewWorker() : worker_([this](std::stop_token stop) { run(stop); }) {}

std::uint64_t StudioPreviewWorker::submit(Work work) {
    const std::lock_guard lock(mutex_);
    pending_ = Job{++serial_, std::move(work)};
    ready_.notify_one();
    return serial_;
}

void StudioPreviewWorker::cancelPending() {
    const std::lock_guard lock(mutex_);
    pending_.reset();
    completed_.reset();
}

std::optional<StudioPreviewWorker::Result> StudioPreviewWorker::take() {
    const std::lock_guard lock(mutex_);
    return std::exchange(completed_, std::nullopt);
}

void StudioPreviewWorker::run(std::stop_token stop) {
    while (!stop.stop_requested()) {
        Job job;
        {
            std::unique_lock lock(mutex_);
            if (!ready_.wait(lock, stop, [&] { return pending_.has_value(); })) return;
            job = std::move(*pending_);
            pending_.reset();
        }
        const auto start = std::chrono::steady_clock::now();
        StudioFrame frame;
        try {
            frame = job.work();
        } catch (const std::exception& error) {
            frame.error = error.what();
        }
        frame.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
        const std::lock_guard lock(mutex_);
        completed_ = Result{job.request, std::move(frame)};
    }
}

}
