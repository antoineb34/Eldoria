#include "observation/ObservationPanel.h"

#include <algorithm>
#include <array>
#include <ctime>
#include <fstream>
#include <cctype>
#include <utility>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include "graphics/image/JpegReader.h"
#include "graphics/image/PngReader.h"
#include "graphics/image/PngWriter.h"
#include "observation/StudioViewport.h"

namespace eld::elforge {

namespace {

struct Reference {
    std::string name;
    Texture texture{nullptr, SDL_DestroyTexture};
    std::uint32_t width = 0, height = 0;
    float zoom = 1.f;
    ImVec2 pan{};
};

const char* sourceStatus(ObservationPhase phase) {
    switch (phase) {
    case ObservationPhase::Waiting: return "Waiting";
    case ObservationPhase::Preparing: return "Preparing preview";
    case ObservationPhase::Ready: return "Watching · preview ready";
    case ObservationPhase::Error: return "Source or preview error";
    }
    return "";
}

}

struct ObservationPanel::Studio {
    std::vector<Channel> channels;
    std::shared_ptr<LiveObservation> live;
    LiveObservationSnapshot liveSnapshot;
    std::uint64_t appliedLiveSerial = 0;
    Pane pane;
    std::uint64_t seenEpoch = 0;
    std::uint64_t resumeTicket = 0;
    std::vector<Reference> references;
    std::filesystem::path output;
    std::unique_ptr<StudioPreviewWorker> files;
    std::array<char,1024> referencePath{};
    std::string fileStatus;
    bool fileBusy = false;
    std::string pendingReference;
    std::size_t activeReference = 0;
    std::size_t selected = 0;
    bool open = true;
    bool waitingForAgent = false;
    bool autoSelectAgent = false;
    bool showReference = false;

    void detach() {
        waitingForAgent = false;
        open = false;
        showReference = false;
        pane.invalidate();
    }

    void resume() {
        waitingForAgent = autoSelectAgent;
        open = true;
        pane.paused = false;
        pane.invalidate();
        if (live) resumeTicket = live->refresh();
    }

    void select(std::size_t index, bool automatic = false) {
        autoSelectAgent = automatic;
        waitingForAgent = false;
        selected = index;
        pane.select(index);
        showReference = false;
        if (pane.paused) resume();
    }

    StudioPreviewWorker& fileWorker() {
        if (!files) files = std::make_unique<StudioPreviewWorker>();
        return *files;
    }

    void updateLive() {
        if (!live) return;
        live->readChanges(liveSnapshot);
        if (liveSnapshot.serial == appliedLiveSerial) return;
        appliedLiveSerial = liveSnapshot.serial;
        if (!liveSnapshot.error.empty()) {
            if (!channels.empty() && channels[selected].live) pane.invalidate();
            for (auto& channel : channels) if (channel.live) {
                channel.snapshot = {};
                channel.connection = "Service unavailable";
                channel.operation.clear();
            }
            return;
        }
        if (liveSnapshot.refreshId < resumeTicket) return;
        const bool resynced = seenEpoch != liveSnapshot.resyncEpoch;
        seenEpoch = liveSnapshot.resyncEpoch;
        if (resynced && !channels.empty() && channels[selected].live) pane.invalidate();
        for (auto& channel : channels) {
            if (channel.live && resynced) channel.snapshot = {};
            if (channel.live && std::ranges::none_of(liveSnapshot.agents,[&](const auto& agent) {
                return agent.name == channel.source.name;
            })) {
                channel.snapshot = {};
                channel.connection = "Disconnected";
                channel.operation.clear();
            }
        }
        for (const auto& agent : liveSnapshot.agents) {
            const auto found = std::ranges::find_if(channels,[&](const auto& channel) {
                return channel.live && channel.source.name == agent.name;
            });
            const auto index = static_cast<std::size_t>(found-channels.begin());
            if (found == channels.end()) {
                channels.push_back(Channel{.source={ObservationSource::Kind::Recipe,agent.name,{}},.live=true});
            }
            auto& channel = channels[index];
            channel.role = agent.role;
            channel.connection = agent.connected ? "Connected" : "Disconnected";
            channel.operation = agent.operation;
            if (!agent.draft) {
                channel.snapshot.scene.reset();
                continue;
            }
            const auto& draft = *agent.draft;
            auto& snapshot = channel.snapshot;
            const auto* prior = snapshot.scene ? std::get_if<LiveDraft>(&snapshot.scene->draft) : nullptr;
            if (!prior || *prior != draft) {
                snapshot.scene = std::make_shared<const ObservedScene>(ObservedScene{
                    draft.revision,"Live Forge draft",std::nullopt,draft,draft.name+" · "+draft.family,{}});
                if (snapshot.activity.size() == 64) snapshot.activity.pop_front();
                snapshot.activity.push_back({.generation=draft.revision,.asset=draft.name,.operation="Draft observed",
                    .received=std::chrono::system_clock::now(),.valid=true,.measured=false});
            }
            for (const auto& event : agent.activity) {
                const auto known = std::ranges::any_of(snapshot.activity,[&](const auto& entry){
                    if (event.sourceEvent) return event.sourceEvent == entry.sourceEvent;
                    return entry.generation == event.generation && entry.asset == event.asset &&
                        entry.operation == event.operation && entry.diagnostic == event.diagnostic;
                });
                if (!known) {
                    if (snapshot.activity.size() == 64) snapshot.activity.pop_front();
                    snapshot.activity.push_back(event);
                }
            }
        }
        // Stay with the initially selected author until they go idle. An
        // explicit source choice or a manual detach always takes priority.
        if (autoSelectAgent && open && !waitingForAgent && !pane.paused && !showReference &&
            !liveSnapshot.mostRecent(channels[selected].source.name)) {
            detach();
            waitingForAgent = true;
        }
        if (waitingForAgent) {
            if (const auto* agent = liveSnapshot.mostRecent()) {
                const auto current = std::ranges::find_if(channels,[&](const auto& channel) {
                    return channel.live && channel.source.name == agent->name;
                });
                if (current != channels.end()) {
                    select(static_cast<std::size_t>(current - channels.begin()),true);
                    open = true;
                }
            }
        }
        if (!channels.empty() && channels[selected].live && !channels[selected].snapshot.scene)
            pane.invalidate();
    }

    void prepare(SDL_Renderer* renderer) {
        if (!open && !waitingForAgent) return;
        updateLive();
        if (!open || channels.empty()) return;
        for (auto& channel : channels) if (channel.observer) channel.observer->readChanges(channel.snapshot);
        if (!showReference && (!channels[selected].live ||
            (liveSnapshot.refreshId >= resumeTicket && liveSnapshot.error.empty())))
            pane.prepare(renderer, channels[selected].snapshot, live);
        if (!files) return;
        if (auto completed = files->take()) {
            auto& result = completed->frame;
            fileBusy = false;
            try {
                if (!result.error.empty()) throw std::runtime_error(result.error);
                if (!result.image.pixels.empty()) {
                    references.push_back({std::exchange(pendingReference,{}),upload(renderer,result.image),
                                          result.image.width,result.image.height});
                    activeReference = references.size()-1;
                    fileStatus.clear();
                } else fileStatus = result.detail;
            } catch (const std::exception& error) {
                fileStatus = error.what();
            }
            pendingReference.clear();
        }
    }

    void referenceUi(ImVec2 size) {
        ImGui::BeginChild("References", size, ImGuiChildFlags_Borders);
        ImGui::TextColored(Accent,"References");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##file","Project PNG or JPEG path",referencePath.data(),referencePath.size());
        ImGui::BeginDisabled(fileBusy || references.size() >= 8 || referencePath[0] == '\0');
        if (ImGui::Button("Open image")) {
            const std::filesystem::path path(referencePath.data());
            pendingReference = path.filename().string();
            fileBusy = true;
            fileWorker().submit([path] {
                auto extension = path.extension().string();
                std::ranges::transform(extension, extension.begin(), [](unsigned char c){return std::tolower(c);});
                auto image = extension == ".jpg" || extension == ".jpeg"
                    ? graphics::JpegReader{}.read(path) : graphics::PngReader{}.read(path);
                if (image.pixels.size() > 4096u * 4096u) throw std::runtime_error("Reference exceeds the Studio pixel budget");
                return StudioFrame{.image = std::move(image)};
            });
        }
        ImGui::EndDisabled();
        if (!fileStatus.empty()) ImGui::TextWrapped("%s",fileStatus.c_str());
        if (!references.empty()) {
            auto& ref = references[activeReference];
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##reference",ref.name.c_str())) {
                for (std::size_t i = 0; i < references.size(); ++i) {
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::Selectable(references[i].name.c_str(),i==activeReference)) activeReference = i;
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (ImGui::SmallButton("Reset view")) { ref.zoom = 1; ref.pan = {}; }
            ImGui::SameLine();
            if (ImGui::SmallButton("Close image")) {
                references.erase(references.begin() + static_cast<std::ptrdiff_t>(activeReference));
                activeReference = 0;
            } else {
                const auto canvas = imageCanvas("Reference",ref.texture.get(),ref.width,ref.height,
                    ImGui::GetContentRegionAvail(),ref.zoom,ref.pan,false,true);
                moveImage(canvas,ref.zoom,ref.pan);
            }
        }
        ImGui::EndChild();
    }

    void sidebar(ImVec2 size) {
        ImGui::BeginChild("Sources",size,ImGuiChildFlags_Borders);
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(Accent,"Observation sources");
        ImGui::TextDisabled("%s", live ? "Connected viewer" : "Local files");
        if (live) ImGui::TextWrapped("For editing and takeover, start ElForge with --host-authoring STATE.");
        if (!liveSnapshot.error.empty()) ImGui::TextColored(Warning,"%s",liveSnapshot.error.c_str());
        for (std::size_t i = 0; i < channels.size(); ++i) {
            const auto& channel = channels[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(channel.source.name.c_str(), i == selected)) select(i);
            if (channel.live) {
                ImGui::TextDisabled("%s · %s",channel.role.c_str(),channel.connection.c_str());
                if (!channel.operation.empty()) ImGui::TextColored(Accent,"Executing %s",channel.operation.c_str());
                else if (channel.connection == "Connected") ImGui::TextDisabled("No running operation reported");
            } else {
                ImGui::TextDisabled("%s",sourceStatus(channel.snapshot.phase));
            }
            if (channel.snapshot.scene) ImGui::TextWrapped("%s",channel.snapshot.scene->asset.c_str());
            if (!channel.snapshot.error.empty()) ImGui::TextColored(Warning,"%s",channel.snapshot.error.c_str());
            ImGui::Spacing();
            ImGui::PopID();
        }
        ImGui::Separator();
        const auto& channel = channels[selected];
        if (channel.snapshot.scene) {
            const auto& draft = *channel.snapshot.scene;
            ImGui::Text("Draft %llu",static_cast<unsigned long long>(draft.generation));
            ImGui::TextWrapped("%s",draft.summary.c_str());
            if (const auto* remote = std::get_if<LiveDraft>(&draft.draft))
                ImGui::TextWrapped("%s · %s",remote->owner.c_str(),remote->delivered ? "Committed" :
                    remote->shared ? "Shared" : "Private");
            if (!draft.warning.empty()) ImGui::TextColored(Warning,"%s",draft.warning.c_str());
            if (const auto* model = std::get_if<ObservedModel>(&draft.draft); model && !model->warning.empty())
                ImGui::TextColored(Warning,"%s",model->warning.c_str());
        }
        {
            ImGui::Spacing();
            ImGui::TextColored(Accent,"Recent activity");
            if (ImGui::BeginChild("Activity",{0,0},ImGuiChildFlags_None)) {
                for (auto it = channel.snapshot.activity.rbegin(); it != channel.snapshot.activity.rend(); ++it) {
                    ImGui::PushID(static_cast<int>(std::distance(channel.snapshot.activity.rbegin(),it)));
                    const auto received = std::chrono::system_clock::to_time_t(it->received);
                    std::array<char,16> time{};
                    if (const auto* local = std::localtime(&received)) std::strftime(time.data(),time.size(),"%H:%M:%S",local);
                    ImGui::TextColored(it->valid ? Muted : Warning,"%s · %s",time.data(),it->valid ? "Ready" : "Error");
                    if (it->measured) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("%lld ms",static_cast<long long>(it->preparation.count()));
                    }
                    const auto entry = "Draft " + std::to_string(it->generation) +
                        (it->asset.empty() ? "" : " · " + it->asset);
                    const bool current = channel.snapshot.scene && channel.snapshot.scene->generation == it->generation;
                    ImGui::BeginDisabled(!current || !it->valid);
                    if (ImGui::Selectable(entry.c_str())) select(selected);
                    ImGui::EndDisabled();
                    ImGui::TextWrapped("%s",it->operation.c_str());
                    if (!it->diagnostic.empty()) ImGui::TextColored(Warning,"%s",it->diagnostic.c_str());
                    ImGui::Separator();
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
        }
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
    }

    void capture() {
        if (fileBusy || pane.frame.image.pixels.empty()) return;
        const auto path = (output.empty() ? std::filesystem::path("captures") : output) /
            ("studio-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".png");
        // Share the visible frame without copying its pixel buffer on this thread.
        auto image = std::make_shared<graphics::RgbaImage>();
        *image = std::move(pane.frame.image);
        pane.frame.image.width = image->width;
        pane.frame.image.height = image->height;
        pane.dirty = true;
        fileWorker().submit([path, image = std::move(image), metadata=pane.frame.metadata] {
            std::filesystem::create_directories(path.parent_path());
            graphics::PngWriter{}.write(path,*image);
            if (!metadata.empty()) {
                auto document = nlohmann::json::parse(metadata);
                const auto bytes = image->bytes();
                document["color_sha256"] = forge::contentFingerprint({
                    reinterpret_cast<const char*>(bytes.data()),bytes.size()});
                document["files"]["color"] = std::filesystem::absolute(path).string();
                auto sidecar = path;
                sidecar.replace_extension(".json");
                std::ofstream out(sidecar);
                if (!(out << document.dump(2) << '\n'))
                    throw std::runtime_error("Unable to write capture metadata " + sidecar.string());
            }
            return StudioFrame{.detail = "Saved " + path.string()};
        });
        fileBusy = true;
        fileStatus = "Saving capture…";
    }

    void render() {
        const auto* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        const auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
        if (ImGui::Begin("Live Studio",nullptr,flags)) {
            ImGui::TextColored(Accent,"%s",live ? "LIVE PREVIEW" : "FILE PREVIEW");
            ImGui::SameLine();
            if (ImGui::SmallButton("Cache Explorer  F8")) {
                detach();
                ImGui::End();
                return;
            }
            ImGui::SameLine();
            if (ImGui::Checkbox("Pause preview",&pane.paused) && !pane.paused) resume();
            ImGui::SameLine();
            ImGui::Checkbox("References",&showReference);
            ImGui::SameLine();
            ImGui::BeginDisabled(showReference || fileBusy || pane.frame.image.pixels.empty());
            if (ImGui::SmallButton("Save preview")) capture();
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextDisabled("%.1f ms / UI frame",1000.f/std::max(1.f,ImGui::GetIO().Framerate));
            ImGui::Separator();
            if (!showReference && !fileStatus.empty()) ImGui::TextWrapped("%s",fileStatus.c_str());
            if (channels.empty()) {
                ImGui::TextWrapped("%s",liveSnapshot.error.empty() ? "Waiting for Forge agents" : liveSnapshot.error.c_str());
                if (live) ImGui::TextWrapped("For editing and takeover, start ElForge with --host-authoring STATE.");
                ImGui::End();
                return;
            }
            const auto size = ImGui::GetContentRegionAvail();
            const auto spacing = ImGui::GetStyle().ItemSpacing.x;
            const float left = std::clamp(size.x * .19f, 180.f, 275.f);
            sidebar({left,size.y});
            ImGui::SameLine();
            const ImVec2 main{std::max(1.f,size.x-left-spacing),size.y};
            if (showReference) referenceUi(main);
            else if (channels[selected].live && liveSnapshot.refreshId < resumeTicket)
                ImGui::TextDisabled("Refreshing live preview…");
            else renderPane(pane,channels[selected],main,live);
        }
        ImGui::End();
    }
};

ObservationPanel::ObservationPanel(const std::filesystem::path& cache, std::vector<ObservationSource> sources,
                                   const std::string& workspace, const std::filesystem::path& project,
                                   std::filesystem::path output, std::filesystem::path socket) {
    if (sources.empty() && socket.empty()) return;
    studio_ = std::make_unique<Studio>();
    studio_->output = std::move(output);
    if (!socket.empty()) {
        studio_->live = std::make_shared<LiveObservation>(std::move(socket));
        studio_->open = !sources.empty();
        studio_->autoSelectAgent = studio_->waitingForAgent = sources.empty();
    }
    for (auto& source : sources) {
        auto observer = source.kind == ObservationSource::Kind::Checkpoint
            ? std::make_unique<DraftObserver>(cache,source.file,workspace,forge::prepareDraftCheckpoint,project)
            : std::make_unique<DraftObserver>(DraftObserver::RecipeFile{},cache,source.file);
        studio_->channels.push_back({std::move(source),std::move(observer)});
    }
}

ObservationPanel::~ObservationPanel() = default;

bool ObservationPanel::isOpen() const { return studio_ && studio_->open; }

void ObservationPanel::toggle() {
    if (!studio_) return;
    if (studio_->open) studio_->detach();
    else studio_->resume();
}

void ObservationPanel::browsed() {
    if (studio_) studio_->waitingForAgent = false;
}

void ObservationPanel::prepare(SDL_Renderer* renderer) {
    if (studio_) studio_->prepare(renderer);
}

void ObservationPanel::renderUi() {
    if (isOpen()) studio_->render();
}

void ObservationPanel::shutdown() { studio_.reset(); }

}
