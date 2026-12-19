#include "app/ElForgeApp.h"
#include "play/PlaySession.h"
#include "live/LiveService.h"

#include <thread>
#include <iostream>

#include <cstdlib>
#include <algorithm>
#include <optional>
#include "apps/content/ProjectContent.h"
#include "world/region/WorldRevisions.h"
#include <utility>
#include <string>
#include "ui/ElForgeTheme.h"
#include "observation/ObservationPanel.h"
#include "diagnostics/DiagnosticsPanel.h"

#include <SDL3/SDL.h>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include "ImGuiTheme.h"
#include "sdl/SdlContext.h"

namespace eld::elforge {

namespace {

constexpr int WindowWidth = 1280;
constexpr int WindowHeight = 720;
constexpr float UiFontSize = 18.0f;

void configureFonts(ImGuiIO& io, const std::filesystem::path& path) {
    if (std::filesystem::is_regular_file(path) &&
        io.Fonts->AddFontFromFileTTF(path.string().c_str(), UiFontSize)) return;
    io.Fonts->AddFontDefault();
}

std::filesystem::path selectedCache(const ForgeOptions& options) {
    if (options.workspace.empty()) return options.cache;
    if (!std::filesystem::is_directory(options.workspace)) {
        throw std::invalid_argument("ElForge workspace does not exist: " + options.workspace.string());
    }
    return eld::forge::WorldRevisions(options.workspace, options.cache, options.revision).cache();
}

}

ElForgeApp::ElForgeApp(ForgeOptions options)
    : options_(std::move(options)),
      cache_(selectedCache(options_)),
      explorer_(cache_,
                app::content::load(options_.project, options_.world, options_.profile).animationBindings,
                options_.output) {}

int ElForgeApp::run() {
    eld::host::SdlContext sdl(
        options_.title.c_str(),
        WindowWidth,
        WindowHeight
    );

    SDL_Window* window = sdl.window();
    SDL_Renderer* renderer = sdl.renderer();

    if (!window || !renderer) {
        return 1;
    }

    IMGUI_CHECKVERSION();

    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    configureFonts(io, options_.font);

    ImGui::StyleColorsDark();
    eld::host::imgui::applyImGuiTheme();
    eld::elforge::ui::applyElForgeTheme(
        eld::elforge::ui::ElForgeTheme::Forest
    );

    ImGui_ImplSDL3_InitForSDLRenderer(
        window,
        renderer
    );

    ImGui_ImplSDLRenderer3_Init(
        renderer
    );

    if (!explorer_.initialize()) {
        return 1;
    }

    // The host outlives its worker thread.
    std::unique_ptr<eld::forge::LiveServiceHost> authoringHost;
    std::jthread authoringThread;

    if (!options_.authoringState.empty()) {
        std::filesystem::create_directories(
            options_.authoringState.parent_path());
        authoringHost =
            std::make_unique<eld::forge::LiveServiceHost>(
                eld::forge::LiveServiceOptions{
                    cache_,
                    options_.authoringState,
                    options_.liveSocket,
                    "editor",
                    options_.project
                });

        authoringThread = std::jthread(
            [host = authoringHost.get()](std::stop_token stop) {
                try {
                    host->run(stop);
                } catch (const std::exception& error) {
                    std::cerr << "[Authoring] "
                              << error.what() << '\n';
                }
            });

        std::cout << "[Authoring] Listening at "
                  << options_.liveSocket << std::endl;
    }

    explorer_.attachAuthoringHost(authoringHost.get());

    // Start in the read-only asset Explorer.
    explorer_.setExplorerMode(true);

    std::string workspace;
    auto project = options_.project;
    if (!options_.observationSources.empty()) {
        const auto* legacy = std::getenv("ELDORIA_FORGE_OBSERVE_WORKSPACE");
        if (options_.workspace.empty() && legacy && *legacy) workspace = legacy;
        else workspace = std::filesystem::canonical(options_.workspace.empty() ? cache_ : options_.workspace).string();
        project = std::filesystem::canonical(project);
    }
    ObservationPanel observation(cache_,options_.observationSources,workspace,project,options_.output,options_.liveSocket);

    std::unique_ptr<DiagnosticsPanel> diagnostics;
    if (!options_.liveSocket.empty()) {
        diagnostics = std::make_unique<DiagnosticsPanel>(options_.liveSocket);
    }
    std::unique_ptr<eld::forge::PlaytestSnapshot> playSnapshot;
    std::string playtestError;
    PlaySession play;

    bool customSpawn = false;
    int spawnX = 3232;
    int spawnY = 3232;
    int spawnPlane = 0;
    bool togglePlayRequested = false;
    std::optional<world::TilePosition> requestedPlayTile;

    const auto togglePlay = [&]() {
        if (play.active()) {
            play.stop();
            playSnapshot.reset();
        } else {
            playtestError.clear();
            std::optional<world::TilePosition> spawn;

            if (requestedPlayTile) {
                spawn = requestedPlayTile;
            } else if (customSpawn) {
                spawn = world::TilePosition{
                    spawnX, spawnY, spawnPlane};
            }

            requestedPlayTile.reset();

            try {
                playSnapshot =
                    explorer_.createPlaytestSnapshot(cache_);

                const auto& playCache = playSnapshot
                    ? playSnapshot->cache()
                    : cache_;

                if (!play.start(renderer, playCache,
                        app::content::load(
                            options_.project,
                            options_.world,
                            options_.profile),
                        spawn)) {
                    playSnapshot.reset();
                }
            } catch (const std::exception& error) {
                playtestError = error.what();

                if (!play.active()) {
                    playSnapshot.reset();
                }
            }
        }
    };

    bool running = true;

    while (running) {
        SDL_Event event;

        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(
                &event
            );


            if (event.type == SDL_EVENT_KEY_DOWN &&
                event.key.key == SDLK_F5 && !event.key.repeat) {
                togglePlayRequested = true;
                continue;
            }

            if (!play.active() &&
                event.type == SDL_EVENT_KEY_DOWN &&
                !event.key.repeat &&
                (event.key.key == SDLK_F1 ||
                 event.key.key == SDLK_F2)) {

                if (observation.isOpen())
                    observation.toggle();

                explorer_.setExplorerMode(
                    event.key.key == SDLK_F1);

                continue;
            }

            if (play.active() && event.type != SDL_EVENT_QUIT) {
                play.handleEvent(event);
                continue;
            }

            if (
                event.type ==
                    SDL_EVENT_KEY_DOWN &&
                event.key.key ==
                    SDLK_F6 &&
                !event.key.repeat
            ) {
                const int direction =
                    (
                        SDL_GetModState() &
                        SDL_KMOD_SHIFT
                    )
                        ? -1
                        : 1;

                eld::elforge::ui::
                    cycleElForgeTheme(
                        direction
                    );

                const std::string title =
                    options_.title + " — " +
                    eld::elforge::ui::
                        elForgeThemeName(
                            eld::elforge::ui::
                                currentElForgeTheme()
                        );

                SDL_SetWindowTitle(
                    window,
                    title.c_str()
                );
            }

            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            }

            if (
                event.type == SDL_EVENT_KEY_DOWN &&
                event.key.key == SDLK_ESCAPE
            ) {
                explorer_.cancelStudioTool();
                continue;
            }

            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F8 && !event.key.repeat) {
                observation.toggle();
            } else if (!observation.isOpen()) {
                explorer_.handleEvent(event);
            }
        }

        if (!running) break;

        if (togglePlayRequested) {
            togglePlayRequested = false;
            togglePlay();
        }
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(45);
            continue;
        }

        // Map views use the real OpenGL backend on a hidden tool surface.
        // Prepare before the SDL renderer starts this frame so the two GL
        // contexts never fight over pending renderer commands.
        if (play.active()) {
            play.prepare(renderer);
        } else if (!observation.isOpen()) {
            explorer_.prepareViewport(renderer);
        }

        if (observation.isOpen())
            observation.prepare(renderer);
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        // Every frame starts on the complete window target.
        SDL_SetRenderTarget(renderer, nullptr);
        SDL_SetRenderViewport(renderer, nullptr);
        SDL_SetRenderClipRect(renderer, nullptr);

        SDL_SetRenderDrawColor(
            renderer,
            18,
            20,
            22,
            255
        );

        SDL_RenderClear(
            renderer
        );

        if (ImGui::BeginMainMenuBar()) {
            ImGui::TextUnformatted("ELDORIA");
            ImGui::SameLine(0, 16);
            ImGui::BeginDisabled(play.active());
            const auto modeButton = [&](const char* label, bool explorerMode, const char* hint) {
                const bool active = !observation.isOpen() && explorer_.explorerMode() == explorerMode;
                ImGui::PushStyleColor(ImGuiCol_Button, active ? ImVec4(.22f,.38f,.31f,1.f) : ImVec4(0,0,0,0));
                const bool clicked = ImGui::Button(label);
                ImGui::PopStyleColor();
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", hint);
                if (clicked) {
                    if (observation.isOpen()) observation.toggle();
                    explorer_.setExplorerMode(explorerMode);
                }
                ImGui::SameLine();
            };
            modeButton("Explorer", true, "Inspect native assets (F1)");
            modeButton("Studio", false, "Create and edit assets and worlds (F2)");
            ImGui::EndDisabled();
            ImGui::Separator();
            if (ImGui::BeginMenu("Gameplay")) {
                const auto selected = explorer_.selectedWorldTile();
                const bool draftOpen = explorer_.hasWorldDraft();

                ImGui::BeginDisabled(
                    play.active() || !selected ||
                    observation.isOpen());

                if (ImGui::MenuItem("Play Here")) {
                    requestedPlayTile = selected;
                    togglePlayRequested = true;
                }

                ImGui::EndDisabled();

                if (selected) {
                    ImGui::TextDisabled(
                        "Selected: %d, %d, plane %d",
                        static_cast<int>(selected->x),
                        static_cast<int>(selected->y),
                        static_cast<int>(selected->plane));
                }

                if (draftOpen) {
                    ImGui::TextDisabled(
                        "Playtest includes publishable project changes");
                }

                ImGui::Separator();

                ImGui::BeginDisabled(play.active());

                ImGui::Checkbox("Custom spawn", &customSpawn);

                if (customSpawn) {
                    ImGui::SetNextItemWidth(150);
                    ImGui::InputInt("X", &spawnX);
                    ImGui::SetNextItemWidth(150);
                    ImGui::InputInt("Y", &spawnY);
                    ImGui::SetNextItemWidth(150);
                    ImGui::InputInt("Plane", &spawnPlane);

                    spawnX = std::clamp(spawnX, 0, 16383);
                    spawnY = std::clamp(spawnY, 0, 16383);
                    spawnPlane = std::clamp(spawnPlane, 0, 3);
                }

                ImGui::EndDisabled();
                ImGui::Separator();

                if (ImGui::MenuItem(
                        play.active() ? "Stop" : "Play",
                        "F5")) {
                    togglePlayRequested = true;
                }
                ImGui::EndMenu();
            }

            ImGui::Separator();
            if (play.active())
                ImGui::TextUnformatted(playSnapshot ? "PROJECT PLAYTEST" : "PLAY MODE");

            if (!playtestError.empty()) {
                ImGui::SameLine();
                ImGui::TextUnformatted(playtestError.c_str());
            }

            if (!play.error().empty()) {
                ImGui::SameLine();
                ImGui::TextUnformatted(play.error().c_str());
            }

            ImGui::EndMainMenuBar();
        }

        const bool observing = observation.isOpen();
        if (play.active()) {
            play.renderUi();
        } else if (observing) {
            observation.renderUi();
        } else {
            explorer_.update();
            explorer_.renderUi();

            if (explorer_.consumePlayRequest())
                togglePlayRequested = true;
        }
        if (diagnostics) diagnostics->renderUi();

        ImGui::Render();

        // Render the scene first.
        // ImGui is the final compositing layer so popups,
        // cards, menus and tooltips always stay above it.
        if (!observing && !play.active())
            explorer_.renderViewport(renderer);

        // Viewport rendering may alter SDL renderer state.
        // Restore the full target before drawing ImGui.
        SDL_SetRenderViewport(
            renderer,
            nullptr
        );

        SDL_SetRenderClipRect(
            renderer,
            nullptr
        );

        ImGui_ImplSDLRenderer3_RenderDrawData(
            ImGui::GetDrawData(),
            renderer
        );

        SDL_RenderPresent(
            renderer
        );

        SDL_Delay(16);
    }

    play.stop();
    playSnapshot.reset();
    diagnostics.reset();
    observation.shutdown();
    explorer_.attachAuthoringHost(nullptr);
    explorer_.shutdown();

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();

    return 0;
}

}
