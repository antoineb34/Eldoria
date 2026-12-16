#pragma once

#include <SDL3/SDL.h>

#include "observation/LiveObserver.h"
#include "render/camera/Camera.h"

namespace eld::elforge {

class LiveObservationPanel {
public:
    explicit LiveObservationPanel(std::filesystem::path socket);
    ~LiveObservationPanel();

    void prepare(SDL_Renderer* renderer);
    void renderUi();

private:
    LiveObserver observer_;
    std::shared_ptr<const LiveObserver::Frame> visible_;
    SDL_Texture* texture_ = nullptr;
    render::Camera camera_;
    math::Vec3 focus_;
    float yaw_ = .65f;
    float pitch_ = .65f;
    float distance_ = 58.f;
    bool paused_ = false;
    bool follow_ = true;
    bool free_ = false;
    bool manualFocus_ = false;
    bool open_ = true;
    std::string displayError_;
};

}
