#include "CanvasRenderer.h"

#include <algorithm>

#include <cstddef>
#include <stdexcept>
#include <string>

namespace eld::client {
namespace {

constexpr auto VertexShader = R"(
#version 330 core
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 tint;
uniform vec2 drawableSize;
out vec2 imageCoordinates;
out vec4 color;
void main() {
    gl_Position = vec4(position / drawableSize * vec2(2.0, -2.0) + vec2(-1.0, 1.0), 0.0, 1.0);
    imageCoordinates = uv;
    color = tint;
}
)";

constexpr auto FragmentShader = R"(
#version 330 core
in vec2 imageCoordinates;
in vec4 color;
uniform sampler2D image;
out vec4 fragment;
void main() {
    fragment = color * texture(image, imageCoordinates);
}
)";

GLuint compile(GLenum type, const char* source) {
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        char details[1024]{};
        glGetShaderInfoLog(shader, sizeof(details), nullptr, details);
        glDeleteShader(shader);
        throw std::runtime_error(std::string("Interface shader compilation failed: ") + details);
    }
    return shader;
}

void setTextureFiltering() {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

} // namespace

CanvasRenderer::~CanvasRenderer() {
    // GL names are local to each tab's context. If that context was lost,
    // its destruction releases the resources without touching another tab.
    if (program_ != 0 && context_ == SDL_GL_GetCurrentContext()) {
        glDeleteProgram(program_);
        glDeleteVertexArrays(1, &vao_);
        glDeleteBuffers(1, &verticesBuffer_);
        glDeleteFramebuffers(1, &worldFramebuffer_);
        glDeleteRenderbuffers(1, &worldDepth_);
        glDeleteTextures(1, &worldTexture_);
        glDeleteTextures(static_cast<GLsizei>(textures_.size()), textures_.data());
    }
}

void CanvasRenderer::initialize() {
    context_ = SDL_GL_GetCurrentContext();
    const GLuint vertex = compile(GL_VERTEX_SHADER, VertexShader);
    GLuint fragment;
    try {
        fragment = compile(GL_FRAGMENT_SHADER, FragmentShader);
    } catch (...) {
        glDeleteShader(vertex);
        throw;
    }
    program_ = glCreateProgram();
    glAttachShader(program_, vertex);
    glAttachShader(program_, fragment);
    glLinkProgram(program_);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked = GL_FALSE;
    glGetProgramiv(program_, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        throw std::runtime_error("Interface shader linking failed");
    }

    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &verticesBuffer_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, verticesBuffer_);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<const void*>(offsetof(Vertex, u)));
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<const void*>(offsetof(Vertex, red)));
    for (GLuint attribute = 0; attribute < 3; ++attribute) {
        glEnableVertexAttribArray(attribute);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glGenFramebuffers(1, &worldFramebuffer_);
    glGenTextures(1, &worldTexture_);
    glGenRenderbuffers(1, &worldDepth_);
    whiteTexture_ = upload(eld::graphics::RgbaImage{1, 1, {{255, 255, 255, 255}}});
}

void CanvasRenderer::beginWorld(int width, int height) {
    if (program_ == 0) {
        initialize();
    }
    glBindFramebuffer(GL_FRAMEBUFFER, worldFramebuffer_);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    if (width == worldWidth_ && height == worldHeight_) {
        return;
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, worldTexture_);
    setTextureFiltering();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, worldTexture_, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, worldDepth_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, worldDepth_);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        throw std::runtime_error("Interface world framebuffer is incomplete");
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    worldWidth_ = width;
    worldHeight_ = height;
}

void CanvasRenderer::beginFrame(const CanvasTransform& transform) {
    transform_ = transform;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, transform.drawableWidth(), transform.drawableHeight());
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.025f, 0.023f, 0.02f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(program_);
    glUniform1i(glGetUniformLocation(program_, "image"), 0);
    glUniform2f(glGetUniformLocation(program_, "drawableSize"),
                transform.drawableWidth(), transform.drawableHeight());
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, verticesBuffer_);
}

std::vector<std::uint8_t> CanvasRenderer::readWorldRgb() const {
    std::vector<std::uint8_t> pixels(std::size_t(worldWidth_) * worldHeight_ * 3);
    GLint previousReadFramebuffer = 0;
    GLint previousPackAlignment = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousReadFramebuffer);
    glGetIntegerv(GL_PACK_ALIGNMENT, &previousPackAlignment);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, worldFramebuffer_);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, worldWidth_, worldHeight_, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    glPixelStorei(GL_PACK_ALIGNMENT, previousPackAlignment);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousReadFramebuffer));
    return pixels;
}

void CanvasRenderer::drawWorld(InterfaceRect bounds) {
    draw(bounds, worldTexture_, {0.0f, 1.0f, 1.0f, 0.0f});
}

void CanvasRenderer::fill(InterfaceRect bounds, std::uint32_t rgba) {
    draw(bounds, whiteTexture_, {}, rgba);
}

void CanvasRenderer::draw(InterfaceRect bounds, GLuint texture, TextureRegion uv,
                          std::uint32_t rgba) {
    const auto pixels = transform_.drawable(bounds);
    if (pixels.width <= 0 || pixels.height <= 0 || texture == 0) {
        return;
    }
    if (texture != batchTexture_) {
        flush();
        batchTexture_ = texture;
    }
    const auto vertex = [rgba](int x, int y, float u, float v) {
        constexpr float scale = 1.0f / 255.0f;
        return Vertex{static_cast<float>(x), static_cast<float>(y), u, v,
            ((rgba >> 24) & 255) * scale, ((rgba >> 16) & 255) * scale,
            ((rgba >> 8) & 255) * scale, (rgba & 255) * scale};
    };
    const auto topLeft = vertex(pixels.x, pixels.y, uv.left, uv.top);
    const auto topRight = vertex(pixels.x + pixels.width, pixels.y, uv.right, uv.top);
    const auto bottomLeft = vertex(pixels.x, pixels.y + pixels.height, uv.left, uv.bottom);
    const auto bottomRight = vertex(pixels.x + pixels.width, pixels.y + pixels.height,
                                    uv.right, uv.bottom);
    vertices_.insert(vertices_.end(), {topLeft, bottomLeft, topRight, topRight, bottomLeft, bottomRight});
}

void CanvasRenderer::clip(InterfaceRect bounds) {
    flush();
    const auto pixels = transform_.drawable(bounds);
    glEnable(GL_SCISSOR_TEST);
    glScissor(pixels.x, transform_.drawableHeight() - pixels.y - pixels.height,
              pixels.width, pixels.height);
}

void CanvasRenderer::clearClip() {
    flush();
    glDisable(GL_SCISSOR_TEST);
}

void CanvasRenderer::endFrame() {
    clearClip();
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
}

GLuint CanvasRenderer::upload(const eld::graphics::RgbaImage& image) {
    if (image.width == 0 || image.height == 0 ||
        image.pixels.size() != static_cast<std::size_t>(image.width) * image.height) {
        return 0;
    }
    return upload(image.width, image.height, image.bytes());
}

GLuint CanvasRenderer::upload(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba) {
    GLuint texture;
    glGenTextures(1, &texture);
    textures_.push_back(texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    setTextureFiltering();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    return texture;
}

void CanvasRenderer::release(GLuint texture) {
    const auto found = std::find(textures_.begin(), textures_.end(), texture);
    if (found == textures_.end()) return;
    flush();
    glDeleteTextures(1, &texture);
    textures_.erase(found);
    if (batchTexture_ == texture) batchTexture_ = 0;
}

void CanvasRenderer::updatePixels(GLuint texture, const eld::graphics::RgbaImage& image) {
    flush();
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, image.width, image.height,
                    GL_RGBA, GL_UNSIGNED_BYTE, image.pixels.data());
}

void CanvasRenderer::flush() {
    if (!vertices_.empty()) {
        glBindTexture(GL_TEXTURE_2D, batchTexture_);
        glBufferData(GL_ARRAY_BUFFER, vertices_.size() * sizeof(Vertex), vertices_.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices_.size()));
        vertices_.clear();
    }
}

} // namespace eld::client
