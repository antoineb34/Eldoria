#include "observation/ObservationPanel.h"

#include <algorithm>
#include <cstdlib>
#include <numbers>

#include <imgui.h>
#include <nlohmann/json.hpp>

namespace eld::elforge {

ObservationPanel::ObservationPanel() {
    const auto* file = std::getenv("ELDORIA_FORGE_OBSERVE_CHECKPOINT");
    if (!file || !*file) {
        open_ = false;
        return;
    }
    const auto* workspace = std::getenv("ELDORIA_FORGE_OBSERVE_WORKSPACE");
    if (!workspace || !*workspace) {
        status_ = "Set ELDORIA_FORGE_OBSERVE_WORKSPACE to the workspace in the checkpoint.";
        return;
    }
    const auto* cache = std::getenv("ELDORIA_FORGE_OBSERVE_CACHE");
    observer_ = std::make_unique<DraftObserver>(cache && *cache ? cache : "cache",file,workspace);
    request_.camera.viewportWidth = 704;
    request_.camera.viewportHeight = 432;
    request_.camera.nearPlane = .5f;
    request_.camera.farPlane = 512;
    request_.view = forge::CaptureView::Iso;
}

ObservationPanel::~ObservationPanel() { shutdown(); }

void ObservationPanel::shutdown() {
    observer_.reset();
    if (texture_) SDL_DestroyTexture(std::exchange(texture_,nullptr));
}

void ObservationPanel::prepare(SDL_Renderer* renderer) {
    if (!observer_ || paused_ || !open_) return;
    const auto latest = observer_->latest();
    const auto candidate = latest.scene;
    if ((!candidate || candidate == attempted_) && !dirty_) return;
    if (!candidate) return;
    attempted_ = candidate;
    dirty_ = false;

    auto request = request_;
    request.style = lit_ ? forge::CaptureStyle::LitWorld : forge::CaptureStyle::SoftwarePreview;
    if (follow_ && candidate->cameraView) {
        request.view = *candidate->cameraView;
    } else {
        request.view = forge::CaptureView::Orbit;
        request.distance = distance_;
    }
    try {
        const auto result = forge::capture(candidate->scene,request);
        const auto& image = result.color;
        using Texture = std::unique_ptr<SDL_Texture,decltype(&SDL_DestroyTexture)>;
        Texture texture(SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STATIC,
                                          image.width,image.height),SDL_DestroyTexture);
        if (!texture || !SDL_UpdateTexture(texture.get(),nullptr,image.pixels.data(),image.width*4)) {
            throw std::runtime_error(SDL_GetError());
        }
        if (observer_->latest().scene != candidate) return;
        SDL_DestroyTexture(texture_);
        texture_ = texture.release();
        visible_ = candidate;
        visibleRequest_ = request;
        selection_.clear();
        status_.clear();
    } catch (const std::exception& error) {
        status_ = error.what();
    }
}

void ObservationPanel::renderUi() {
    if (!open_) {
        if (observer_ && ImGui::IsKeyPressed(ImGuiKey_F8,false)) open_ = true;
        return;
    }
    ImGui::SetNextWindowSize({742,603},ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Draft observation",&open_)) {
        ImGui::Checkbox("Pause",&paused_);
        ImGui::SameLine();
        dirty_ |= ImGui::Checkbox("Follow checkpoint camera",&follow_);
        ImGui::SameLine();
        dirty_ |= ImGui::Checkbox("Lit world",&lit_);
        if (!follow_) {
            dirty_ |= ImGui::SliderAngle("Heading",&request_.orbitYaw,-180,180);
            dirty_ |= ImGui::SliderAngle("Elevation",&request_.orbitPitch,-20,89);
            dirty_ |= ImGui::SliderFloat("Distance",&distance_,4,180);
        }
        if (visible_) {
            ImGui::Text("Visible draft %llu",static_cast<unsigned long long>(visible_->generation));
            ImGui::TextWrapped("%s",visible_->summary.c_str());
        } else ImGui::TextUnformatted("Waiting for a verified checkpoint");
        const auto error = observer_ ? observer_->latest().error : std::string{};
        if (!error.empty()) ImGui::TextWrapped("Checkpoint error: %s",error.c_str());
        if (!status_.empty()) ImGui::TextWrapped("%s",status_.c_str());
        if (texture_) {
            const auto width = std::max(1.f,std::min(704.f,ImGui::GetContentRegionAvail().x));
            const ImVec2 dimensions{width,width*432.f/704.f};
            const auto origin = ImGui::GetCursorScreenPos();
            ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture_)),dimensions);
            if (ImGui::IsItemClicked() && visibleRequest_.style == forge::CaptureStyle::LitWorld) {
                const auto mouse = ImGui::GetMousePos();
                const auto hit = forge::pickCapture(visible_->scene,visibleRequest_,
                    (mouse.x-origin.x)*704.f/dimensions.x,(mouse.y-origin.y)*432.f/dimensions.y);
                selection_ = hit.at("object").is_null() ? hit.at("terrain").dump() : hit.at("object").dump();
            }
            if (!selection_.empty()) ImGui::TextWrapped("%s",selection_.c_str());
        }
    }
    ImGui::End();
}

}
