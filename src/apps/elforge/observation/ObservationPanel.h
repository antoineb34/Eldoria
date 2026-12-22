#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

namespace eld::elforge {

struct ObservationSource {
    enum class Kind { Checkpoint, Recipe };
    Kind kind;
    std::string name;
    std::filesystem::path file;
};

class ObservationPanel {
public:
    ObservationPanel(const std::filesystem::path& cache, std::vector<ObservationSource> sources,
                     const std::string& workspace, const std::filesystem::path& project,
                     std::filesystem::path output, std::filesystem::path socket);
    ~ObservationPanel();
    bool available() const { return studio_ != nullptr; }
    bool isOpen() const;
    void browsed();
    void toggle();
    void prepare(SDL_Renderer* renderer);
    void renderUi();
    void shutdown();

private:
    struct Studio;
    std::unique_ptr<Studio> studio_;
};

}
