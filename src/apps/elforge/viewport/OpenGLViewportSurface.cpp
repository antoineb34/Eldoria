#include "viewport/OpenGLViewportSurface.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <exception>
#include <utility>

#include "explorer/CacheExplorerState.h"

#include "render/camera/Projection.h"

namespace eld::elforge {

namespace {

struct CurrentGlContext {
    SDL_Window* window = nullptr;
    SDL_GLContext context = nullptr;
};

CurrentGlContext captureCurrentGlContext() {
    return {
        SDL_GL_GetCurrentWindow(),
        SDL_GL_GetCurrentContext()
    };
}

void restoreGlContext(
    const CurrentGlContext& previous
) {
    if (
        previous.window != nullptr &&
        previous.context != nullptr
    ) {
        SDL_GL_MakeCurrent(
            previous.window,
            previous.context
        );
    }
}

struct MapOverlayPoint {
    float x = 0.0f;
    float y = 0.0f;
    bool valid = false;
};

MapOverlayPoint projectMapOverlayPoint(
    const CacheExplorerState& state,
    const eld::math::Vec3& localPoint
) {
    if (!state.activeMap.has_value()) {
        return {};
    }

    const MapViewState& viewState =
        *state.activeMap;

    const eld::math::Mat4 view =
        eld::render::buildViewMatrix(
            viewState.scene.camera
        );

    const eld::math::Mat4 projection =
        eld::render::buildProjectionMatrix(
            viewState.scene.camera
        );

    const eld::render::ScreenPoint point =
        eld::render::projectPoint(
            localPoint,
            view,
            projection,
            viewState.scene.camera
        );

    return {
        static_cast<float>(state.viewportX) + point.x,
        static_cast<float>(state.viewportY) + point.y,
        point.depth >= viewState.scene.camera.nearPlane &&
            point.depth <= viewState.scene.camera.farPlane
    };
}

void drawMapSelectionCross(
    SDL_Renderer* renderer,
    const MapOverlayPoint& point,
    float radius
) {
    if (!point.valid) {
        return;
    }

    SDL_SetRenderDrawColor(
        renderer,
        255,
        220,
        72,
        255
    );

    SDL_RenderLine(
        renderer,
        point.x - radius,
        point.y,
        point.x + radius,
        point.y
    );

    SDL_RenderLine(
        renderer,
        point.x,
        point.y - radius,
        point.x,
        point.y + radius
    );
}

void drawMapSelectionOverlay(
    SDL_Renderer* renderer,
    const CacheExplorerState& state
) {
    if (!state.activeMap.has_value()) {
        return;
    }

    const MapViewState& viewState =
        *state.activeMap;

    if (state.selectedMapLocationOrdinal &&
        *state.selectedMapLocationOrdinal < viewState.region.locations().size()) {
        const auto &location = viewState.region.location(*state.selectedMapLocationOrdinal);
        SDL_SetRenderDrawColor(renderer, 255, 205, 65, 255);

        for (const auto& range : viewState.pickRanges) {
            if (range.ordinal != *state.selectedMapLocationOrdinal)
                continue;

            const auto& object =
                viewState.scene.objects[range.object];

            if (!object.visible || !object.model)
                continue;

            const auto& mesh = object.model->meshes.at(range.mesh);

            const auto transform =
                eld::render::buildModelMatrix(object.transform);

            const auto project = [&](std::uint32_t index) {
                return projectMapOverlayPoint(
                    state, transform.transformPoint(
                        mesh.vertices[index].position));
            };

            const auto end = std::min(
                mesh.indices.size(),
                range.firstIndex + range.indexCount);

            for (auto i = range.firstIndex; i + 2 < end; i += 3) {
                const auto a = project(mesh.indices[i]);
                const auto b = project(mesh.indices[i + 1]);
                const auto c = project(mesh.indices[i + 2]);

                if (!a.valid || !b.valid || !c.valid)
                    continue;

                SDL_RenderLine(renderer, a.x, a.y, b.x, b.y);
                SDL_RenderLine(renderer, b.x, b.y, c.x, c.y);
                SDL_RenderLine(renderer, c.x, c.y, a.x, a.y);
            }
        }

        drawMapSelectionCross(
            renderer,
            projectMapOverlayPoint(state, viewState.locationPoint(location)),
            6.0f);
        return;
    }

    if (state.selectedMapTile) {
        const auto &selection = *state.selectedMapTile;
        const eld::world::Position position{selection.x, selection.y};
        if (selection.plane < eld::world::Region::PlaneCount && eld::world::Terrain::contains(position)) {
            drawMapSelectionCross(renderer, projectMapOverlayPoint(state, viewState.tilePoint(selection.plane, position)), 7.0f);
        }
    }
}

}

OpenGLViewportSurface::~OpenGLViewportSurface() {
    shutdown();
}

void OpenGLViewportSurface::shutdown() {
    destroyOutputTexture();
    destroyOpenGLContext();
    pixels_.clear();
    flippedPixels_.clear();
    width_ = 0;
    height_ = 0;
    lastFrameWasMap_ = false;
}

bool OpenGLViewportSurface::ensureOpenGLContext(
    int width,
    int height
) {
    if (
        gpuWindow_ != nullptr &&
        gpuContext_ != nullptr &&
        previewRenderer_ != nullptr
    ) {
        if (
            width != width_ ||
            height != height_
        ) {
            SDL_SetWindowSize(
                gpuWindow_,
                std::max(width, 1),
                std::max(height, 1)
            );
            SDL_SyncWindow(gpuWindow_);
        }

        return true;
    }

    if (
        !SDL_GL_SetAttribute(
            SDL_GL_CONTEXT_MAJOR_VERSION,
            3
        ) ||
        !SDL_GL_SetAttribute(
            SDL_GL_CONTEXT_MINOR_VERSION,
            3
        ) ||
        !SDL_GL_SetAttribute(
            SDL_GL_CONTEXT_PROFILE_MASK,
            SDL_GL_CONTEXT_PROFILE_CORE
        ) ||
        !SDL_GL_SetAttribute(
            SDL_GL_DEPTH_SIZE,
            24
        ) ||
        !SDL_GL_SetAttribute(
            SDL_GL_DOUBLEBUFFER,
            1
        )
    ) {
        error_ =
            std::string("OpenGL attributes: ") +
            SDL_GetError();
        return false;
    }

    gpuWindow_ =
        SDL_CreateWindow(
            "ElForge OpenGL Preview Surface",
            std::max(width, 1),
            std::max(height, 1),
            SDL_WINDOW_OPENGL |
                SDL_WINDOW_HIDDEN
        );

    if (gpuWindow_ == nullptr) {
        error_ =
            std::string("OpenGL preview window: ") +
            SDL_GetError();
        return false;
    }

    gpuContext_ =
        SDL_GL_CreateContext(
            gpuWindow_
        );

    if (gpuContext_ == nullptr) {
        error_ =
            std::string("OpenGL preview context: ") +
            SDL_GetError();
        destroyOpenGLContext();
        return false;
    }

    if (!makeContextCurrent()) {
        destroyOpenGLContext();
        return false;
    }

    SDL_GL_SetSwapInterval(0);

    try {
        using eld::render::opengl::OpenGLRenderer;
        previewRenderer_ = std::make_unique<OpenGLRenderer>(
            OpenGLRenderer::Style::UnlitPreview
        );
    }
    catch (const std::exception& exception) {
        error_ = exception.what();
        destroyOpenGLContext();
        return false;
    }

    return true;
}

bool OpenGLViewportSurface::ensureOutputTexture(
    SDL_Renderer* renderer,
    int width,
    int height
) {
    if (
        outputTexture_ != nullptr &&
        outputRenderer_ == renderer &&
        width_ == width &&
        height_ == height
    ) {
        return true;
    }

    destroyOutputTexture();

    outputTexture_ =
        SDL_CreateTexture(
            renderer,
            SDL_PIXELFORMAT_RGBA32,
            SDL_TEXTUREACCESS_STREAMING,
            width,
            height
        );

    if (outputTexture_ == nullptr) {
        error_ =
            std::string("map viewport texture: ") +
            SDL_GetError();
        return false;
    }

    outputRenderer_ = renderer;
    width_ = width;
    height_ = height;

    SDL_SetTextureBlendMode(
        outputTexture_,
        SDL_BLENDMODE_NONE
    );

    SDL_SetTextureScaleMode(
        outputTexture_,
        SDL_SCALEMODE_NEAREST
    );

    return true;
}

bool OpenGLViewportSurface::makeContextCurrent() {
    if (
        gpuWindow_ == nullptr ||
        gpuContext_ == nullptr
    ) {
        return false;
    }

    if (
        !SDL_GL_MakeCurrent(
            gpuWindow_,
            gpuContext_
        )
    ) {
        error_ =
            std::string("SDL_GL_MakeCurrent(preview): ") +
            SDL_GetError();
        return false;
    }

    return true;
}

bool OpenGLViewportSurface::prepareMap(
    SDL_Renderer* renderer,
    CacheExplorerState& state
) {
    if (!state.activeMap.has_value()) {
        return false;
    }

    const int width =
        std::max(
            state.viewportWidth,
            1
        );

    const int height =
        std::max(
            state.viewportHeight,
            1
        );

    const bool dimensionsChanged =
        width != width_ ||
        height != height_ ||
        outputRenderer_ != renderer;

    if (
        lastFrameWasMap_ && !state.mapViewportDirty &&
        !dimensionsChanged &&
        outputTexture_ != nullptr
    ) {
        return true;
    }

    auto& view = *state.activeMap;
    updateMapViewScene(view, state.mapPlane, state.mapShowTerrain, state.mapShowLocs,
        state.mapYaw, state.mapPitch, state.mapDistance, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
    if (!prepare(renderer, view.scene, {0.055f, 0.063f, 0.071f, 1.0f})) {
        return false;
    }
    state.mapViewportDirty = false;
    lastFrameWasMap_ = true;
    return true;
}

bool OpenGLViewportSurface::prepare(
    SDL_Renderer* renderer, const eld::render::RenderScene& scene, eld::math::Vec4 background
) {
    lastFrameWasMap_ = false;
    const auto width = static_cast<int>(scene.camera.viewportWidth);
    const auto height = static_cast<int>(scene.camera.viewportHeight);
    SDL_FlushRenderer(renderer);

    const CurrentGlContext previous =
        captureCurrentGlContext();

    if (!ensureOpenGLContext(width, height)) {
        restoreGlContext(previous);
        return false;
    }

    if (!makeContextCurrent()) {
        restoreGlContext(previous);
        return false;
    }

    if (
        width != width_ ||
        height != height_
    ) {
        SDL_SetWindowSize(
            gpuWindow_,
            width,
            height
        );
        SDL_SyncWindow(gpuWindow_);
    }

    try {
        const auto stats = previewRenderer_->render(scene, {.clearColor = background});
        if (stats.staleModels != 0) {
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER,
                "OpenGL preview skipped %llu stale models",
                static_cast<unsigned long long>(stats.staleModels));
        }

        pixels_.resize(static_cast<std::size_t>(width) * height * 4u);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
        if (glGetError() != GL_NO_ERROR) {
            error_ = "OpenGL viewport readback failed";
            restoreGlContext(previous);
            return false;
        }
    }
    catch (const std::exception& exception) {
        error_ = exception.what();
        restoreGlContext(previous);
        return false;
    }

    restoreGlContext(previous);

    flipReadbackRows(
        width,
        height
    );

    if (
        !ensureOutputTexture(
            renderer,
            width,
            height
        )
    ) {
        return false;
    }

    if (
        !SDL_UpdateTexture(
            outputTexture_,
            nullptr,
            flippedPixels_.data(),
            width * 4
        )
    ) {
        error_ =
            std::string("OpenGL viewport upload: ") +
            SDL_GetError();
        return false;
    }

    error_.clear();
    return true;
}

void OpenGLViewportSurface::draw(
    SDL_Renderer* renderer,
    const CacheExplorerState& state
) const {
    if (
        outputTexture_ == nullptr ||
        renderer == nullptr
    ) {
        return;
    }

    const SDL_Rect clip{
        state.viewportX,
        state.viewportY,
        state.viewportWidth,
        state.viewportHeight
    };

    SDL_SetRenderClipRect(
        renderer,
        &clip
    );

    const SDL_FRect destination{
        static_cast<float>(state.viewportX),
        static_cast<float>(state.viewportY),
        static_cast<float>(state.viewportWidth),
        static_cast<float>(state.viewportHeight)
    };

    SDL_RenderTexture(
        renderer,
        outputTexture_,
        nullptr,
        &destination
    );

    drawMapSelectionOverlay(
        renderer,
        state
    );

    SDL_SetRenderClipRect(
        renderer,
        nullptr
    );
}

const std::string& OpenGLViewportSurface::error() const {
    return error_;
}

void OpenGLViewportSurface::flipReadbackRows(
    int width,
    int height
) {
    const std::size_t rowBytes =
        static_cast<std::size_t>(width) * 4u;

    flippedPixels_.resize(
        pixels_.size()
    );

    for (int y = 0; y < height; ++y) {
        const std::size_t sourceRow =
            static_cast<std::size_t>(
                height - 1 - y
            ) * rowBytes;

        const std::size_t destinationRow =
            static_cast<std::size_t>(y) *
            rowBytes;

        std::memcpy(
            flippedPixels_.data() +
                destinationRow,
            pixels_.data() +
                sourceRow,
            rowBytes
        );
    }
}

void OpenGLViewportSurface::destroyOpenGLContext() {
    if (gpuWindow_ == nullptr && gpuContext_ == nullptr) {
        return;
    }

    const auto previous = captureCurrentGlContext();
    const auto destroyedContext = gpuContext_;

    if (previewRenderer_ && gpuContext_ != nullptr) {
        makeContextCurrent();
    }
    previewRenderer_.reset();

    if (gpuContext_ != nullptr) {
        SDL_GL_DestroyContext(gpuContext_);
        gpuContext_ = nullptr;
    }

    if (previous.context != destroyedContext) {
        restoreGlContext(previous);
    }

    if (gpuWindow_ != nullptr) {
        SDL_DestroyWindow(
            gpuWindow_
        );
        gpuWindow_ = nullptr;
    }
}

void OpenGLViewportSurface::destroyOutputTexture() {
    if (outputTexture_ != nullptr) {
        SDL_DestroyTexture(
            outputTexture_
        );
        outputTexture_ = nullptr;
    }

    outputRenderer_ = nullptr;
}

}
