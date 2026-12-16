#pragma once

#include <imgui.h>

#include "graphics/animation/AnimationPlayer.h"
#include "observation/LiveObservation.h"
#include "observation/ObservationPanel.h"

namespace eld::elforge {

using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;

inline constexpr ImVec4 Muted{.53f,.66f,.70f,1};
inline constexpr ImVec4 Accent{.52f,.85f,.71f,1};
inline constexpr ImVec4 Warning{1.f,.68f,.34f,1};

struct Channel {
    ObservationSource source;
    std::unique_ptr<DraftObserver> observer;
    DraftObservation snapshot;
    bool live = false;
    std::string role;
    std::string connection;
    std::string operation;
};

struct Pane {
    StudioPreviewOptions options;
    std::unique_ptr<StudioPreviewWorker> worker;
    StudioFrame frame;
    Texture texture{nullptr, SDL_DestroyTexture};
    std::shared_ptr<const ObservedScene> requested;
    std::uint64_t minimumRequest = 0;
    std::uint64_t lastRequest = 0;
    std::string error;
    std::chrono::steady_clock::time_point requestedAt;
    bool dirty = true;
    bool paused = false;
    bool pinned = false;
    bool followCamera = true;
    bool grid = false;
    float imageZoom = 1.f;
    ImVec2 imagePan{};
    std::size_t channel = 0;
    std::optional<graphics::AnimationPlayer> player;
    std::vector<StudioCamera> bookmarks;
    int frameNumber = 0;

    void cancel();
    void select(std::size_t next);
    void prepare(SDL_Renderer* renderer, const DraftObservation& snapshot,
                 const std::shared_ptr<LiveObservation>& live);
};

struct Canvas {
    ImVec2 origin;
    ImVec2 size;
    bool hovered;
};

Texture upload(SDL_Renderer* renderer, const graphics::RgbaImage& image);
bool isWorld(const StudioDraft& draft);
Canvas imageCanvas(const char* id, SDL_Texture* texture, std::uint32_t width, std::uint32_t height,
                   ImVec2 available, float zoom = 1.f, ImVec2 pan = {}, bool grid = false, bool alpha = false);
void moveImage(const Canvas& canvas, float& zoom, ImVec2& pan);
void renderPane(Pane& pane, const std::vector<Channel>& channels, ImVec2 size, bool compact, bool canPin,
                const std::shared_ptr<LiveObservation>& live);

}
