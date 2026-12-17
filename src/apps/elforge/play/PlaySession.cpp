#include "play/PlaySession.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <utility>

#include <imgui.h>
#include <glad/gl.h>

namespace eld::elforge {

namespace {

class ContextGuard {
public:
    ContextGuard()
        : window_(SDL_GL_GetCurrentWindow()),
          context_(SDL_GL_GetCurrentContext()) {}

    ~ContextGuard() {
        SDL_GL_MakeCurrent(window_, context_);
    }

private:
    SDL_Window* window_;
    SDL_GLContext context_;
};

bool contains(const SDL_FRect& r, float x, float y) {
    return r.w > 0 && r.h > 0 &&
        x >= r.x && y >= r.y &&
        x < r.x + r.w && y < r.y + r.h;
}

}

PlaySession::~PlaySession() {
    stop();
}

bool PlaySession::start(
    SDL_Renderer* renderer,
    const std::filesystem::path& cache,
    app::content::ProjectContent project,
    std::optional<world::TilePosition> spawn)
{
    stop();
    error_.clear();

    SDL_FlushRenderer(renderer);

    try {
        {
            ContextGuard guard;

            host_ = std::make_unique<host::SdlOpenGLContext>(
                "ElForge Play Surface",
                client::ClassicLayout::Width,
                client::ClassicLayout::Height,
                3, 3, true);

            if (!host_->valid() || !host_->makeCurrent()) {
                throw std::runtime_error(
                    "Cannot create gameplay OpenGL context");
            }

            host_->setSwapInterval(0);

            SDL_GetWindowSizeInPixels(
                host_->window(), &width_, &height_);

            if (width_ <= 0 || height_ <= 0) {
                throw std::runtime_error(
                    "Invalid gameplay surface dimensions");
            }

            server_ = std::make_unique<client::ClientSession>(
                project.compatibilityId);

            client_ = std::make_unique<client::Client>(
                *host_, *server_, false,
                "ElForge Play",
                std::move(project),
                client::GameplayInput{},
                cache, spawn, false);

            if (!client_->initialize()) {
                throw std::runtime_error(
                    "Gameplay initialization failed");
            }

            client_->resizeViewport(
                width_, height_, width_, height_);
        }

        texture_ = SDL_CreateTexture(
            renderer, SDL_PIXELFORMAT_RGBA32,
            SDL_TEXTUREACCESS_STREAMING,
            width_, height_);

        if (!texture_) {
            throw std::runtime_error(SDL_GetError());
        }

        SDL_SetTextureBlendMode(
            texture_, SDL_BLENDMODE_NONE);

        SDL_SetTextureScaleMode(
            texture_, SDL_SCALEMODE_NEAREST);

        previousTicks_ = SDL_GetTicksNS();

        return true;
    }
    catch (const std::exception& e) {
        error_ = e.what();
        stop();
        return false;
    }
}

void PlaySession::stop() {
    {
        ContextGuard guard;

        if (host_ && client_ && !host_->makeCurrent()) {
            throw std::runtime_error(
                "Cannot activate gameplay context for cleanup");
        }

        client_.reset();
        server_.reset();
        host_.reset();
    }

    if (texture_) {
        SDL_DestroyTexture(texture_);
        texture_ = nullptr;
    }

    pixels_.clear();
    flipped_.clear();
    bounds_ = {};
    focused_ = false;
    dragging_ = false;
}

void PlaySession::prepare(SDL_Renderer* renderer) {
    if (!active()) return;

    SDL_FlushRenderer(renderer);

    {
        ContextGuard guard;

        if (!host_->makeCurrent()) {
            error_ = "Cannot activate gameplay context";
            return;
        }

        const auto now = SDL_GetTicksNS();

        const float dt = std::min(
            static_cast<float>(now - previousTicks_) / 1e9f,
            0.1f);

        previousTicks_ = now;

        float x = 0;
        float y = 0;
        SDL_GetMouseState(&x, &y);

        if (bounds_.w > 0 && bounds_.h > 0) {
            client_->setPointerPosition(
                (x - bounds_.x) * width_ / bounds_.w,
                (y - bounds_.y) * height_ / bounds_.h);
        }

        client_->beginFrame(dt);

        static constexpr std::array<bool, SDL_SCANCODE_COUNT>
            inactiveKeys{};

        const auto frame = client_->advanceFrame(
            dt, focused_ ? SDL_GetKeyboardState(nullptr)
                         : inactiveKeys.data());

        if (!frame) return;

        pixels_.resize(
            static_cast<std::size_t>(width_) * height_ * 4);

        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glReadBuffer(GL_BACK);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);

        glReadPixels(
            0, 0, width_, height_,
            GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());

        if (glGetError() != GL_NO_ERROR) {
            error_ = "Gameplay framebuffer readback failed";
            return;
        }
    }

    flipped_.resize(pixels_.size());

    const auto stride = static_cast<std::size_t>(width_) * 4;

    for (int y = 0; y < height_; ++y) {
        std::memcpy(
            flipped_.data() + y * stride,
            pixels_.data() + (height_ - 1 - y) * stride,
            stride);
    }

    if (!SDL_UpdateTexture(
            texture_, nullptr, flipped_.data(), width_ * 4)) {
        error_ = SDL_GetError();
    }
}

void PlaySession::handleEvent(const SDL_Event& original) {
    if (!active()) return;

    if (bounds_.w <= 0 || bounds_.h <= 0) return;

    SDL_Event event = original;

    const auto translate = [&](float& x, float& y) {
        x = (x - bounds_.x) * width_ / bounds_.w;
        y = (y - bounds_.y) * height_ / bounds_.h;
    };

    switch (event.type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        focused_ = contains(
            bounds_, event.button.x, event.button.y);

        if (!focused_) return;

        if (event.button.button == SDL_BUTTON_MIDDLE) {
            dragging_ = true;
        }

        translate(event.button.x, event.button.y);
        break;

    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (!focused_ && !dragging_) return;

        if (event.button.button == SDL_BUTTON_MIDDLE) {
            dragging_ = false;
        }

        translate(event.button.x, event.button.y);
        break;

    case SDL_EVENT_MOUSE_MOTION:
        if (!dragging_ && !contains(
                bounds_, event.motion.x, event.motion.y)) {
            return;
        }

        translate(event.motion.x, event.motion.y);
        event.motion.xrel *= width_ / bounds_.w;
        event.motion.yrel *= height_ / bounds_.h;
        break;

    case SDL_EVENT_MOUSE_WHEEL:
        if (!contains(
                bounds_, event.wheel.mouse_x,
                event.wheel.mouse_y)) return;

        translate(event.wheel.mouse_x, event.wheel.mouse_y);
        break;

    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (!focused_) return;
        break;

    default:
        return;
    }

    ContextGuard guard;

    if (!host_->makeCurrent()) {
        error_ = "Cannot activate gameplay context for input";
        return;
    }

    bool running = true;
    client_->handleEvent(event, running);
}

void PlaySession::renderUi() {
    if (!active()) return;

    if (!ImGui::Begin("Gameplay")) {
        bounds_ = {};
        focused_ = false;
        ImGui::End();
        return;
    }

    if (!error_.empty()) {
        ImGui::TextWrapped("%s", error_.c_str());
    }

    const auto available = ImGui::GetContentRegionAvail();

    const float scale = std::min(
        available.x / width_,
        available.y / height_);

    if (scale > 0 && texture_) {
        const auto pos = ImGui::GetCursorScreenPos();

        bounds_ = {
            pos.x, pos.y,
            width_ * scale,
            height_ * scale
        };

        ImGui::Image(
            (ImTextureID)(intptr_t)texture_,
            ImVec2(bounds_.w, bounds_.h));
    } else {
        bounds_ = {};
    }

    ImGui::End();
}

}
