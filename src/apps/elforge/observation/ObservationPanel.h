#pragma once

#include <memory>

#include <SDL3/SDL.h>

#include "observation/DraftObserver.h"

namespace eld::elforge {

class ObservationPanel {
public:
    ObservationPanel(const std::filesystem::path& cache, const std::filesystem::path& checkpoint,
                     std::string workspace, const std::filesystem::path& project);
    ~ObservationPanel();
    void prepare(SDL_Renderer* renderer);
    void renderUi();
    void shutdown();

private:
    std::unique_ptr<DraftObserver> observer_;
    std::shared_ptr<const ObservedScene> visible_;
    std::shared_ptr<const ObservedScene> attempted_;
    forge::CaptureRequest request_;
    forge::CaptureRequest visibleRequest_;
    SDL_Texture* texture_ = nullptr;
    std::string status_;
    std::string selection_;
    float distance_ = 80.f;
    bool follow_ = true;
    bool dirty_ = false;
    bool paused_ = false;
    bool open_ = true;
    bool lit_ = true;
};

}
