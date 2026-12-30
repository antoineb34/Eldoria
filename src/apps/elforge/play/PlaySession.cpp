#include "play/PlaySession.h"
#include "apps/elclient/Client.h"
#include "image/PngWriter.h"
#include "apps/elclient/network/ClientSession.h"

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
    explicit ContextGuard(SDL_GLContext closing = nullptr)
        : window_(SDL_GL_GetCurrentWindow()),
          context_(SDL_GL_GetCurrentContext()) {
        if (closing && context_ == closing) {
            window_ = nullptr;
            context_ = nullptr;
        }
    }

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

PlaySession::PlaySession() = default;

PlaySession::~PlaySession() {
    stop();
}

bool PlaySession::start(
    SDL_Renderer* renderer,
    const std::filesystem::path& cache,
    app::content::ProjectContent project,
    std::optional<world::TilePosition> spawn,
    std::optional<std::uint16_t> port)
{
    stop();
    error_.clear();

    SDL_FlushRenderer(renderer);

    try {
        {
            ContextGuard guard;

            window_.emplace("ElForge Play Surface",
                            client::ClassicLayout::Width,
                            client::ClassicLayout::Height,
                            platform::Window::Offscreen);
            display_ = std::make_unique<render::opengl::Context>(*window_);

            if (!display_->makeCurrent()) {
                throw std::runtime_error(
                    "Cannot create gameplay OpenGL context");
            }

            display_->setSwapInterval(0);

            SDL_GetWindowSizeInPixels(
                window_->native(), &width_, &height_);

            if (width_ <= 0 || height_ <= 0) {
                throw std::runtime_error(
                    "Invalid gameplay surface dimensions");
            }

            server_ = std::make_unique<client::ClientSession>(
                project.compatibilityId);

            const auto requested = spawn.value_or(project.initialTile);
            client_ = std::make_unique<client::Client>(
                *window_, *server_, port.has_value(),
                "ElForge Play",
                std::move(project),
                client::GameplayInput{},
                cache, spawn, false);

            if (port) server_->connect("127.0.0.1", *port);
            if (!client_->initialize()) {
                throw std::runtime_error(
                    "Gameplay initialization failed");
            }

            client_->resizeViewport(
                width_, height_, width_, height_);

            if (port) {
                // The first server tick supplies the actual player tile. The
                // client's ordinary join deadline also bounds this startup.
                while (!joinedSpawn_) {
                    client_->beginFrame(0.f);
                    if (!client_->disconnectReason().empty())
                        throw std::runtime_error("Playtest join failed: " + client_->disconnectReason());
                    joinedSpawn_ = client_->confirmedTile();
                    if (!joinedSpawn_) SDL_Delay(2);
                }
                if (*joinedSpawn_ != requested) {
                    const auto tile = [](const world::TilePosition& p) {
                        return std::to_string(p.x) + ", " + std::to_string(p.y) +
                            ", plane " + std::to_string(p.plane);
                    };
                    throw std::runtime_error("Requested " + tile(requested) +
                        " but the server joined at " + tile(*joinedSpawn_));
                }
            }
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

void PlaySession::deactivate() noexcept {
    acceptsInput_ = focused_ = dragging_ = false;
    bounds_ = {};
    previousTicks_ = 0;
    if (client_) client_->releaseInput();
}

void PlaySession::stop() noexcept {
    deactivate();
    joinedSpawn_.reset();
    frameTick_.reset();
    {
        ContextGuard guard(display_ ? display_->native() : nullptr);
        if (display_ && client_ && !display_->makeCurrent())
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Cannot restore playtest GL context during cleanup: %s", SDL_GetError());

        client_.reset();
        server_.reset();
        display_.reset();
        window_.reset();
    }

    if (texture_) {
        SDL_DestroyTexture(texture_);
        texture_ = nullptr;
    }

    pixels_.clear();
    flipped_.clear();
}

void PlaySession::prepare(SDL_Renderer* renderer) {
    if (!active() || !error_.empty()) return;
    try {
        prepareFrame(renderer);
    } catch (const std::exception& e) {
        error_ = e.what();
    }
    if (!error_.empty()) deactivate();
}

void PlaySession::prepareFrame(SDL_Renderer* renderer) {
    SDL_FlushRenderer(renderer);

    {
        ContextGuard guard;

        if (!display_->makeCurrent()) {
            error_ = "Cannot activate gameplay context";
            return;
        }

        const auto now = SDL_GetTicksNS();

        const float dt = previousTicks_ == 0 ? 0.f : std::min(
            static_cast<float>(now - previousTicks_) / 1e9f,
            0.1f);

        previousTicks_ = now;

        float x = 0;
        float y = 0;
        SDL_GetMouseState(&x, &y);

        if (acceptsInput_ && bounds_.w > 0 && bounds_.h > 0) {
            client_->setPointerPosition(
                (x - bounds_.x) * width_ / bounds_.w,
                (y - bounds_.y) * height_ / bounds_.h);
        }

        client_->beginFrame(dt);
        if (!client_->disconnectReason().empty())
            throw std::runtime_error("Playtest disconnected: " + client_->disconnectReason());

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
        return;
    }
    frameTick_ = tick();
}

std::uint32_t PlaySession::tick() const noexcept {
    return client_ ? client_->playtestTick() : 0;
}

nlohmann::json PlaySession::inspect(int radius) const {
    if (!client_ || !joinedSpawn_) throw std::runtime_error("No connected playtest player");
    return client_->playtestInspect(radius);
}

nlohmann::json PlaySession::act(const nlohmann::json& command) {
    if (!client_ || !joinedSpawn_) throw std::runtime_error("No connected playtest player");
    auto result = client_->playtestAct(command);
    // Never hand a caller the previous camera's frame after an orbit change.
    if (result.value("camera_updated",false)) frameTick_.reset();
    return result;
}

forge::LiveReply PlaySession::capture() const {
    // Read the exact, already flipped game image presented in the tab. Never
    // include another window, the rest of the editor or the user's desktop.
    if (!frameTick_ || flipped_.empty())
        throw std::runtime_error("No rendered playtest frame yet. Focus the tab and retry");
    graphics::RgbaImage image;
    image.width = static_cast<std::uint32_t>(width_);
    image.height = static_cast<std::uint32_t>(height_);
    image.pixels.resize(static_cast<std::size_t>(width_) * height_);
    for (std::size_t i = 0; i < image.pixels.size(); ++i) {
        auto color = graphics::Rgba::fromBytes(flipped_.data() + 4 * i);
        color.alpha = 255; // The tab texture is displayed with blending disabled.
        image.pixels[i] = color;
    }
    return {{{"width",width_},{"height",height_},{"frame_tick",*frameTick_}},
            graphics::PngWriter{}.encode(image)};
}

void PlaySession::handleEvent(const SDL_Event& original) {
    if (!active() || !acceptsInput_ || !error_.empty()) return;

    if (original.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        deactivate();
        return;
    }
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

    if (!display_->makeCurrent()) {
        error_ = "Cannot activate gameplay context for input";
        return;
    }

    bool running = true;
    try {
        client_->handleEvent(event, running);
    } catch (const std::exception& e) {
        error_ = e.what();
        deactivate();
    }
}

void PlaySession::renderUi(bool manual) {
    if (!error_.empty()) {
        ImGui::TextWrapped("%s", error_.c_str());
        deactivate();
        return;
    }
    if (!active()) return;

    const auto available = ImGui::GetContentRegionAvail();
    const float scale = std::min(available.x / width_, available.y / height_);
    if (scale <= 0 || !texture_) {
        deactivate();
        return;
    }

    // The editor owns the tab and its child. Keep the game aspect ratio and
    // translate SDL pointer input using only the centered image rectangle.
    const auto pos = ImGui::GetCursorScreenPos();
    const ImVec2 size{width_ * scale, height_ * scale};
    ImGui::SetCursorScreenPos({
        pos.x + (available.x - size.x) * .5f,
        pos.y + (available.y - size.y) * .5f
    });
    ImGui::Image((ImTextureID)(intptr_t)texture_, size);

    if (!manual) return;
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        deactivate();
        return;
    }
    const auto topLeft = ImGui::GetItemRectMin();
    bounds_ = {topLeft.x, topLeft.y, size.x, size.y};
    acceptsInput_ = true;
}

}
