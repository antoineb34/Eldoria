#include "app/ElForgeApp.h"
#include "play/PlaytestRuns.h"
#include "play/PlaytestProject.h"
#include "play/PlaytestRequest.h"
#include "session/Validation.h"
#include "live/LiveService.h"
#include "live/LiveWorkspace.h"
#include "observation/LiveObservation.h"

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
#include "inspection/CacheProfilePanel.h"

#include <SDL3/SDL.h>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include "platform/ui/Theme.h"
#include "app/SdlContext.h"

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
                options_.output) { explorer_.setGameplayContext(options_.world,options_.profile); }

int ElForgeApp::run() {
    eld::elforge::SdlContext sdl(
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
    eld::platform::ui::applyTheme();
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
                    options_.worldBuilder,
                    options_.project
                });

        // Reserve the local participant before accepting external joins.
        authoringHost->access([](auto& workspace) { (void)workspace.localEditorSession(); });
    }

    explorer_.attachAuthoringHost(authoringHost.get());

    // A hosted observer drives the existing document viewport. Only external
    // connections and explicit file watches use the standalone preview panel.
    std::unique_ptr<LiveObservation> hostedObservation;

    explorer_.setDocumentInspection(true);

    std::string workspace;
    auto project = options_.project;
    if (!options_.observationSources.empty()) {
        const auto* legacy = std::getenv("ELDORIA_FORGE_OBSERVE_WORKSPACE");
        if (options_.workspace.empty() && legacy && *legacy) workspace = legacy;
        else workspace = std::filesystem::canonical(options_.workspace.empty() ? cache_ : options_.workspace).string();
        project = std::filesystem::canonical(project);
    }
    ObservationPanel observation(cache_,options_.observationSources,workspace,project,options_.output,
        authoringHost ? std::filesystem::path{} : options_.liveSocket);

    CacheProfilePanel cacheProfile(cache_);
    std::unique_ptr<DiagnosticsPanel> diagnostics;
    if (!options_.liveSocket.empty()) {
        diagnostics = std::make_unique<DiagnosticsPanel>(options_.liveSocket);
    }
    PlaytestRuns plays;
    std::function<std::vector<std::string>()> participants;
    if (authoringHost) {
        participants = [&] {
            std::vector<std::string> names;
            authoringHost->tryAccess([&](auto& workspace) {
                const auto status = workspace.status();
                for (const auto& agent : status.at("agents"))
                    if (agent.at("agent") != status.at("local_editor") && agent.value("connected", false))
                        names.push_back(agent.at("agent").template get<std::string>());
            });
            return names;
        };
    }
    explorer_.setPlaytestRenderer([&](std::uint64_t id) { plays.render(id, participants); });
    const auto profiles = playtestProfiles(options_.project, options_.world);
    bool serverBacked = bool(authoringHost);
    bool committed = bool(authoringHost);
    std::uint64_t selectedPreview = 0;
    std::optional<PlaytestLaunch> pendingPlay;
    std::string playtestError;

    bool customSpawn = false;
    int spawnX = 3232;
    int spawnY = 3232;
    int spawnPlane = 0;
    bool newPlayRequested = false;
    std::optional<world::TilePosition> requestedPlayTile;

    std::vector<CacheExplorer::PlaytestIssue> playtestOmissions;
    std::optional<std::string> openOmittedDraft;
    std::optional<world::TilePosition> reviewedSpawn;
    bool reviewPending = false, openPlaytestReview = false;
    bool startReviewedPlaytest = false, openPlaytestError = false;
    const auto reportPlaytestError = [&](std::string message) {
        playtestError = std::move(message);
        std::cerr << "[Playtest] " << playtestError << '\n';
        openPlaytestError = true;
    };

    // Both launchers pin the same two views. An agent's choice of profile
    // must never change the document currently selected in the Inspector.
    const auto prepareLaunch = [&](const std::string& profile, bool committedOnly, bool online,
                                    std::optional<world::TilePosition> spawn,
                                    std::vector<CacheExplorer::PlaytestIssue>& omissions,
                                    std::uint64_t previewId, const std::string& agent) {
        auto prepared = explorer_.preparePlaytestSnapshot(cache_, committedOnly, profile, previewId, agent);
        PlaytestLaunch launch;
        launch.snapshot = std::move(prepared.snapshot);
        launch.project = freezePlaytestProject(options_.project, launch.snapshot->cache().parent_path() / "content",
            explorer_.gameplayWorld(), profile, prepared.gameplay, committedOnly);
        launch.spawn = spawn.value_or(launch.project.initialTile);
        launch.serverBacked = online;
        launch.nativeRevision = prepared.nativeRevision;
        launch.working = !committedOnly;
        launch.previewId = previewId;
        launch.pendingGameplay = prepared.gameplay.value("dirty", false);
        launch.revisions = std::string(committedOnly ? "Committed  |  Native commit " : "Working  |  Native revision ") +
                           std::to_string(launch.nativeRevision);
        if (previewId) launch.revisions += "  |  Linked preview " + std::to_string(previewId);
        if (prepared.gameplay.value("open", false)) {
            launch.gameplayRevision = prepared.gameplay.at(
                committedOnly ? "gameplay_commit_revision" : "revision").get<std::uint64_t>();
            launch.revisions += committedOnly ? "  |  Gameplay commit " : "  |  Gameplay revision ";
            launch.revisions += std::to_string(*launch.gameplayRevision);
        } else launch.revisions += "  |  Source profile";
        if (committedOnly && launch.pendingGameplay)
            launch.revisions += "  |  Pending gameplay changes excluded";
        omissions = std::move(prepared.omittedDrafts);
        for (const auto& issue : omissions)
            launch.omissions.push_back(issue.draft + " " + issue.reason);
        return launch;
    };
    const auto showTab = [&](std::uint64_t id) {
        explorer_.openPlaytestTab(id, plays.label(id));
        plays.focus(id);
    };
    const auto launchTab = [&](PlaytestLaunch launch, const std::string& controller) {
        const auto profile = launch.project.profile;
        const auto revisions = launch.revisions;
        const bool online = launch.serverBacked;
        for (const auto& issue : launch.omissions)
            std::cerr << "[Playtest] Omitted change: " << issue << '\n';
        const auto id = plays.launch(renderer, std::move(launch), controller);
        try {
            showTab(id);
        } catch (...) {
            plays.close(id);
            throw;
        }
        const auto spawn = plays.startTile(id).value();
        std::cerr << "[Playtest] " << profile << " " << revisions << " at " << spawn.x << ", "
                  << spawn.y << ", plane " << spawn.plane << (online ? " (local server)\n" : " (offline)\n");
        return id;
    };
    const auto startPreparedPlaytest = [&]() {
        if (!pendingPlay) return;
        auto launch = std::move(*pendingPlay);
        pendingPlay.reset();
        reviewedSpawn.reset();
        try {
            launchTab(std::move(launch), {});
        } catch (const std::exception& error) {
            reportPlaytestError(error.what());
        }
    };

    const auto newPlaytest = [&]() {
        if (reviewPending || observation.isOpen()) return;
        playtestError.clear();
        playtestOmissions.clear();
        try {
            const auto here = std::exchange(requestedPlayTile, std::nullopt);
            const auto custom = customSpawn ? std::optional{world::TilePosition{spawnX, spawnY, spawnPlane}}
                                            : plays.startTile(explorer_.activePlaytestTab());
            const auto spawn = choosePlaytestSpawn(here, custom, explorer_.selectedPlayTile(), explorer_.viewingMap());
            plays.focus(std::nullopt);
            pendingPlay = prepareLaunch(explorer_.gameplayProfile(), committed, serverBacked, spawn, playtestOmissions, selectedPreview, {});
            if (!playtestOmissions.empty()) {
                reviewedSpawn = pendingPlay->spawn;
                reviewPending = openPlaytestReview = true;
                return;
            }
            startPreparedPlaytest();
        } catch (const std::exception& error) {
            pendingPlay.reset();
            reportPlaytestError(error.what());
        }
    };

    const PlaytestNavigation navigation{
        [&](const PlaytestCommand& cmd, const std::string& agent) {
            const auto& profile = cmd.profile.empty() ? explorer_.gameplayProfile() : cmd.profile;
            if (std::ranges::find(profiles, profile) == profiles.end())
                throw forge::ForgeError(forge::ErrorKind::Target, "Unknown gameplay profile " + profile);
            plays.focus(std::nullopt);
            std::vector<CacheExplorer::PlaytestIssue> omissions;
            auto launch = prepareLaunch(profile, !cmd.working, true, cmd.spawn, omissions, cmd.previewId, agent);
            if (!omissions.empty()) {
                // An automated run must never claim to have tested omitted edits.
                throw forge::ForgeError(forge::ErrorKind::Compilation,
                    "Incomplete working snapshot (" + std::to_string(omissions.size()) + " omitted). " +
                    launch.omissions.front() + ". Fix the draft or test committed content");
            }
            launch.nearNpc = cmd.nearNpc;
            return launchTab(std::move(launch), agent);
        },
        showTab,
        [&](std::uint64_t id) { explorer_.closePlaytestTab(id); }
    };
    if (authoringHost) {
        authoringHost->setPlaytestHandler([&](const std::string& agent, const nlohmann::json& request) {
            const auto cmd = PlaytestCommand::parse(request);
            if (cmd.action == "start" || cmd.action == "focus" || cmd.action == "close" || cmd.submitsInput()) {
                const bool modal = ImGui::GetFrameCount() > 0 && ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
                if (observation.isOpen() || reviewPending || modal || (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED))
                    throw forge::ForgeError(forge::ErrorKind::Conflict, "Return to the editor and finish any open dialog first");
                if ((cmd.action == "start" || cmd.action == "focus") &&
                    (ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive()))
                    throw forge::ForgeError(forge::ErrorKind::Conflict, "Finish the active editor gesture before switching tabs");
            }
            return plays.control(agent, cmd, request, navigation);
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
        hostedObservation = std::make_unique<LiveObservation>(options_.liveSocket);
        explorer_.attachLiveObservation(hostedObservation.get());
    }

    bool running = true;

    while (running) {
        SDL_Event event;

        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(
                &event
            );


            if (!observation.isOpen() && (event.type == SDL_EVENT_KEY_DOWN ||
                                           event.type == SDL_EVENT_MOUSE_BUTTON_DOWN))
                observation.browsed();

            if (event.type == SDL_EVENT_KEY_DOWN &&
                event.key.key == SDLK_F5 && !event.key.repeat) {
                if (event.key.mod & SDL_KMOD_CTRL) {
                    if (!explorer_.activePlaytestTab() && !observation.isOpen())
                        explorer_.handleEvent(event);
                } else if (!observation.isOpen()) newPlayRequested = true;
                continue;
            }

            if (!explorer_.activePlaytestTab() &&
                event.type == SDL_EVENT_KEY_DOWN &&
                !event.key.repeat &&
                event.key.key == SDLK_F1) {

                if (observation.isOpen())
                    observation.toggle();

                continue;
            }

            if (explorer_.activePlaytestTab() && !observation.isOpen() && event.type != SDL_EVENT_QUIT) {
                plays.handleEvent(event);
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
                if (hostedObservation && !observation.isOpen()) explorer_.resumeFollow();
                else observation.toggle();
            } else if (!observation.isOpen()) {
                explorer_.handleEvent(event);
            }
        }

        if (!running) break;

        if (openOmittedDraft) {
            const auto name = *std::exchange(openOmittedDraft, std::nullopt);
            try { explorer_.openPlaytestDraft(name); }
            catch (const std::exception& error) { reportPlaytestError(error.what()); }
        }
        if (startReviewedPlaytest) {
            startReviewedPlaytest = false;
            newPlayRequested = false;
            startPreparedPlaytest();
        } else if (newPlayRequested) {
            newPlayRequested = false;
            newPlaytest();
        }
        // One command per frame, before any new draw data references a tab.
        // The handler may re-enter the host to pin a workspace snapshot.
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
            plays.focus(std::nullopt);
            if (authoringHost) authoringHost->pumpPlaytest();
            SDL_Delay(45);
            continue;
        }

        if (authoringHost) authoringHost->pumpPlaytest();

        // Map views use the real OpenGL backend on a hidden tool surface.
        // Prepare before the SDL renderer starts this frame so the two GL
        // contexts never fight over pending renderer commands.
        const auto activePlay = explorer_.activePlaytestTab();
        plays.focus(observation.isOpen() || reviewPending ? std::nullopt : activePlay);
        if (activePlay && !observation.isOpen()) {
            plays.prepare(renderer);
        } else {
            observation.prepare(renderer);
            if (!observation.isOpen()) explorer_.prepareViewport(renderer);
        }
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
            ImGui::BeginDisabled(activePlay.has_value());
            if (observation.isOpen()) {
                if (ImGui::Button("Editor")) observation.toggle();
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Return to editor (F1)");
            } else if (observation.available()) {
                const bool watch = hostedObservation ? ImGui::Button("Watch files") : ImGui::Button("Watch  F8");
                if (watch) observation.toggle();
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Resume from the latest preview");
            }
            ImGui::EndDisabled();
            ImGui::Separator();
            if (ImGui::BeginMenu("Gameplay")) {
                ImGui::BeginDisabled(observation.isOpen() || reviewPending);
                ImGui::TextDisabled("New playtest settings");
                ImGui::SetNextItemWidth(180);
                if (ImGui::BeginCombo("Profile", explorer_.gameplayProfile().c_str())) {
                    for (const auto& profile : profiles)
                        if (ImGui::Selectable(profile.c_str(), profile == explorer_.gameplayProfile()))
                            explorer_.setGameplayContext(options_.world, profile);
                    ImGui::EndCombo();
                }
                ImGui::Checkbox("Local server", &serverBacked);
                if (!serverBacked) ImGui::TextDisabled("Offline map preview only");
                if (ImGui::Checkbox("Committed only", &committed)) selectedPreview = 0;
                if (authoringHost) {
                    const auto current = selectedPreview ? std::to_string(selectedPreview) : "None";
                    ImGui::SetNextItemWidth(185);
                    if (ImGui::BeginCombo("Linked preview",current.c_str())) {
                        if (ImGui::Selectable("None",!selectedPreview)) selectedPreview = 0;
                        nlohmann::json scenes;
                        if (!authoringHost->tryAccess([&](auto& workspace){ scenes = workspace.previewList(); }))
                            ImGui::TextDisabled("Forge is busy");
                        for (const auto& scene : scenes) {
                            const auto id = scene.at("preview_id").get<std::uint64_t>();
                            const auto label = scene.at("owner").get<std::string>() + " · " +
                                scene.at("maps").dump() + " · " + std::to_string(id);
                            if (ImGui::Selectable(label.c_str(),selectedPreview == id)) {
                                selectedPreview = id;
                                committed = false;
                            }
                        }
                        ImGui::EndCombo();
                    }
                }
                ImGui::TextDisabled("%s", committed ? "Excludes draft edits and uncommitted spawns"
                                                  : selectedPreview ? "Selected assets plus working gameplay"
                                                                    : "Include available working changes");
                ImGui::Separator();
                const auto selected = explorer_.viewingMap() ? explorer_.selectedPlayTile() : std::nullopt;
                if (ImGui::MenuItem("Play Here", nullptr, false, selected.has_value())) {
                    requestedPlayTile = selected;
                    newPlayRequested = true;
                }
                if (selected)
                    ImGui::TextDisabled("Selected: %d, %d, plane %d", selected->x, selected->y, selected->plane);

                ImGui::Checkbox("Custom spawn", &customSpawn);
                if (!customSpawn) {
                    if (activePlay) ImGui::TextDisabled("F5 reuses this tab's start tile");
                    else if (selected) ImGui::TextDisabled("F5 uses selected tile");
                    else if (explorer_.viewingMap()) ImGui::TextDisabled("Select a map tile first");
                    else ImGui::TextDisabled("F5 uses project start");
                }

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

                ImGui::Separator();
                if (ImGui::MenuItem("New playtest", "F5")) newPlayRequested = true;
                ImGui::EndDisabled();
                ImGui::EndMenu();
            }

            if (!activePlay) cacheProfile.renderMenu();
            if (!playtestError.empty()) {
                ImGui::Separator();
                if (ImGui::SmallButton("Playtest error")) openPlaytestError = true;
            }

            ImGui::EndMainMenuBar();
        }

        const bool observing = observation.isOpen();
        if (observing) {
            observation.renderUi();
        } else {
            explorer_.update();
            explorer_.renderUi();

            if (explorer_.consumePlayRequest())
                newPlayRequested = true;
        }
        if (!explorer_.activePlaytestTab()) cacheProfile.renderUi();
        if (diagnostics) diagnostics->renderUi();

        if (std::exchange(openPlaytestReview,false)) ImGui::OpenPopup("Playtest review");
        if (ImGui::BeginPopupModal("Playtest review",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            const auto reviewWidth = std::min(650.f, ImGui::GetMainViewport()->WorkSize.x*.75f);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+reviewWidth);
            ImGui::TextWrapped("Some draft changes are not in the native playtest cache. Open a draft to resolve and commit it, or play the available content. Your drafts and source cache stay unchanged.");
            if (reviewedSpawn)
                ImGui::Text("Spawn: %d, %d, plane %d", reviewedSpawn->x, reviewedSpawn->y, reviewedSpawn->plane);
            else ImGui::TextUnformatted("Spawn: project start");
            ImGui::Text("%zu omitted changes",playtestOmissions.size());
            ImGui::BeginChild("##PlaytestOmissions",ImVec2(reviewWidth,std::min(220.f,ImGui::GetMainViewport()->WorkSize.y*.35f)),true);
            for (std::size_t i = 0; i < playtestOmissions.size(); ++i) {
                const auto& issue = playtestOmissions[i];
                ImGui::PushID(static_cast<int>(i));
                if (!issue.draft.empty()) ImGui::TextUnformatted(issue.draft.c_str());
                ImGui::TextWrapped("%s",issue.reason.c_str());
                if (!issue.draft.empty() && ImGui::Button("Open draft"))
                    openOmittedDraft = issue.draft;
                ImGui::Separator();
                ImGui::PopID();
            }
            ImGui::EndChild();
            if (openOmittedDraft) {
                reviewPending = false;
                pendingPlay.reset();
                playtestOmissions.clear();
                reviewedSpawn.reset();
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::Button("Play available changes")) {
                reviewPending = false;
                startReviewedPlaytest = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel playtest")) {
                reviewPending = false;
                pendingPlay.reset();
                playtestOmissions.clear();
                reviewedSpawn.reset();
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopTextWrapPos();
            ImGui::EndPopup();
        }
        if (std::exchange(openPlaytestError,false)) ImGui::OpenPopup("Playtest failed");
        if (ImGui::BeginPopupModal("Playtest failed",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+std::min(650.f,ImGui::GetMainViewport()->WorkSize.x*.75f));
            ImGui::TextWrapped("%s",playtestError.c_str());
            if (ImGui::Button("Close playtest error")) ImGui::CloseCurrentPopup();
            ImGui::PopTextWrapPos();
            ImGui::EndPopup();
        }

        ImGui::Render();

        // Render the scene first.
        // ImGui is the final compositing layer so popups,
        // cards, menus and tooltips always stay above it.
        if (!observing && !activePlay && !explorer_.activePlaytestTab())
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

        // The frame may still reference textures from a tab closed this frame.
        for (const auto id : explorer_.takeClosedPlaytests()) plays.close(id);
        plays.focus(observing || reviewPending ? std::nullopt : explorer_.activePlaytestTab());
        SDL_Delay(16);
    }

    if (authoringHost) authoringHost->stop();
    explorer_.setPlaytestRenderer({});
    plays.clear();
    pendingPlay.reset();
    diagnostics.reset();
    observation.shutdown();
    explorer_.attachLiveObservation(nullptr);
    hostedObservation.reset();
    explorer_.attachAuthoringHost(nullptr);
    explorer_.shutdown();

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();

    return 0;
}

}
