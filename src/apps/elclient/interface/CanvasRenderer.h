#pragma once

#include <cstdint>
#include <vector>

#include <glad/gl.h>
#include <SDL3/SDL_video.h>

#include "ClassicLayout.h"
#include "image/RgbaImage.h"

namespace eld::client {

struct TextureRegion {
    float left = 0.0f;
    float top = 0.0f;
    float right = 1.0f;
    float bottom = 1.0f;
};

class CanvasRenderer {
public:
    CanvasRenderer() = default;
    ~CanvasRenderer();

    CanvasRenderer(const CanvasRenderer&) = delete;
    CanvasRenderer& operator=(const CanvasRenderer&) = delete;

    void beginWorld(int width, int height);
    std::vector<std::uint8_t> readWorldRgb() const;
    void beginFrame(const CanvasTransform& transform);
    void drawWorld(InterfaceRect bounds);
    void fill(InterfaceRect bounds, std::uint32_t rgba);
    void draw(InterfaceRect bounds, GLuint texture, TextureRegion uv = {},
              std::uint32_t rgba = 0xffffffff);
    void clip(InterfaceRect bounds);
    void clearClip();
    void endFrame();
    GLuint upload(const eld::graphics::RgbaImage& image);
    void release(GLuint texture);
    void updatePixels(GLuint texture, const eld::graphics::RgbaImage& image);

private:
    struct Vertex {
        float x;
        float y;
        float u;
        float v;
        float red;
        float green;
        float blue;
        float alpha;
    };

    GLuint upload(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba);
    void initialize();
    void flush();

    CanvasTransform transform_;
    SDL_GLContext context_ = nullptr;
    GLuint program_ = 0;
    GLuint vao_ = 0;
    GLuint verticesBuffer_ = 0;
    GLuint whiteTexture_ = 0;
    GLuint worldFramebuffer_ = 0;
    GLuint worldTexture_ = 0;
    GLuint worldDepth_ = 0;
    int worldWidth_ = 0;
    int worldHeight_ = 0;
    GLuint batchTexture_ = 0;
    std::vector<Vertex> vertices_;
    std::vector<GLuint> textures_;
};

} // namespace eld::client
