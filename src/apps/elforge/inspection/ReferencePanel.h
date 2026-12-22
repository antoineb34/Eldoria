#pragma once

#include <array>
#include <string>
#include <SDL3/SDL.h>

#include "inspection/ReferenceLibrary.h"

namespace eld::elforge {
struct CacheExplorerState;

// Only the two displayed studies have GPU resources. Release before SDL
// renderer teardown or replacement, never while a submitted frame uses them.
class ReferencePanel {
public:
    static constexpr auto TabKey = "elforge/references";
    ReferencePanel();
    void render(SDL_Renderer* renderer);
    void cameraMenu(CacheExplorerState& state);
    void clear();

private:
    struct Picture {
        std::string id, issue;
        SDL_Texture* texture = nullptr;
        float width = 0, height = 0;
        void clear();
    };
    void refresh();
    void choose(std::string id);
    void card(SDL_Renderer* renderer, const std::string& id, Picture& picture, float width);
    void addDialog();
    void reviewDialog();
    ReferenceLibrary library_{ReferenceLibrary::defaultRoot()};
    std::array<Picture,2> pictures_;
    bool started_ = false, pair_ = false, pinned_ = false;
    std::array<char,1024> path_{}, image_{}, recipe_{};
    std::array<char,128> query_{}, title_{}, tags_{}, source_{}, camera_{}, asset_{};
    std::array<char,65> bookmark_{};
    std::array<char,1024> notes_{};
    int filter_ = 0, decision_ = 0;
    bool variant_ = false;
    std::string current_, control_, message_, error_, cameraMessage_;
};

}
