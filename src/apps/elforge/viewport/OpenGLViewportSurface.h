#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "render/backend/opengl/OpenGLRenderer.h"


namespace eld::elforge {

struct CacheExplorerState;

class OpenGLViewportSurface {
public:
    OpenGLViewportSurface() = default;
    ~OpenGLViewportSurface();

    OpenGLViewportSurface(
        const OpenGLViewportSurface&
    ) = delete;

    OpenGLViewportSurface& operator=(
        const OpenGLViewportSurface&
    ) = delete;

    void shutdown();

    bool prepareMap(SDL_Renderer* renderer, CacheExplorerState& state);
    bool prepare(SDL_Renderer* renderer, const eld::render::RenderScene& scene, eld::math::Vec4 background);

    void draw(
        SDL_Renderer* renderer,
        const CacheExplorerState& state
    ) const;

    const std::string& error() const;

private:
    bool ensureOpenGLContext(
        int width,
        int height
    );

    bool ensureOutputTexture(
        SDL_Renderer* renderer,
        int width,
        int height
    );

    bool makeContextCurrent();
    void destroyOpenGLContext();
    void destroyOutputTexture();

    void flipReadbackRows(
        int width,
        int height
    );

    SDL_Window* gpuWindow_ = nullptr;
    SDL_GLContext gpuContext_ = nullptr;

    std::unique_ptr<eld::render::opengl::OpenGLRenderer> previewRenderer_;

    SDL_Texture* outputTexture_ = nullptr;
    SDL_Renderer* outputRenderer_ = nullptr;

    int width_ = 0;
    int height_ = 0;
    bool lastFrameWasMap_ = false;

    std::vector<std::uint8_t> pixels_;
    std::vector<std::uint8_t> flippedPixels_;

    std::string error_;
};

}
