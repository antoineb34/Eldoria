#include "observation/LiveObservationPanel.h"

#include <algorithm>
#include <array>
#include <cmath>

#include <imgui.h>

#include "render/camera/CameraView.h"

namespace eld::elforge {
namespace {
using nlohmann::json;

json vector(math::Vec3 p) { return json::array({p.x,p.y,p.z}); }

}

LiveObservationPanel::LiveObservationPanel(std::filesystem::path socket) : observer_(std::move(socket)) {}
LiveObservationPanel::~LiveObservationPanel() { if (texture_) SDL_DestroyTexture(texture_); }

void LiveObservationPanel::prepare(SDL_Renderer* renderer) {
    const auto frame = observer_.latest().frame;
    if (!frame || visible_ == frame || !open_) return;
    const auto& image = frame->pixels;
    using Texture = std::unique_ptr<SDL_Texture,decltype(&SDL_DestroyTexture)>;
    Texture next(SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STATIC,
                                    image.width,image.height),SDL_DestroyTexture);
    if (!next || !SDL_UpdateTexture(next.get(),nullptr,image.pixels.data(),image.width*4)) {
        displayError_ = SDL_GetError();
        return;
    }
    SDL_DestroyTexture(texture_);
    texture_ = next.release();
    visible_ = frame;
    displayError_.clear();
}

void LiveObservationPanel::renderUi() {
    if (!open_) {
        if (ImGui::IsKeyPressed(ImGuiKey_F8,false)) open_ = true;
        else return;
    }
    const auto latest = observer_.latest();
    ImGui::SetNextWindowSize({744,665},ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Live Forge",&open_)) {
        ImGui::TextUnformatted(latest.connected ? "Connected to Forge" : "Connecting to Forge");
        if (!latest.error.empty()) ImGui::TextWrapped("%s",latest.error.c_str());
        if (!displayError_.empty()) ImGui::TextWrapped("%s",displayError_.c_str());
        if (latest.status.is_object()) {
            const auto& world = latest.status.at("world");
            if (world.is_string()) {
                const auto& draft = latest.status.at("drafts").at(world.get<std::string>());
                ImGui::Text("Draft revision %llu",static_cast<unsigned long long>(draft.at("revision").get<std::uint64_t>()));
            } else ImGui::TextUnformatted("Waiting for the shared world draft");
            if (ImGui::TreeNode("Agents")) {
                for (const auto& agent : latest.status.at("agents")) {
                    ImGui::BulletText("%s · %s",agent.at("agent").get_ref<const std::string&>().c_str(),
                                      agent.at("connected") == true ? "recently active" : "away");
                }
                ImGui::TreePop();
            }
            if (ImGui::TreeNode("Operations")) {
                for (const auto& operation : latest.status.at("operations")) {
                    ImGui::BulletText("%s · %s",operation.at("kind").get_ref<const std::string&>().c_str(),
                                      operation.at("state").get_ref<const std::string&>().c_str());
                    if (operation.contains("message")) ImGui::TextWrapped("%s",operation.at("message").get_ref<const std::string&>().c_str());
                }
                ImGui::TreePop();
            }
            if (ImGui::TreeNode("Recent errors")) {
                for (const auto& error : latest.status.at("errors")) {
                    ImGui::BulletText("%s",error.at("message").get_ref<const std::string&>().c_str());
                }
                ImGui::TreePop();
            }
        }
        ImGui::Checkbox("Pause preview",&paused_);
        ImGui::SameLine();
        if (ImGui::Checkbox("Follow working area",&follow_) && follow_) {
            free_ = false;
            manualFocus_ = false;
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("Free camera",&free_) && free_) {
            follow_ = false;
            if (visible_) {
                const auto& eye = visible_->capture.at("camera");
                const auto position = eye.at("position").get<std::array<float,3>>();
                const auto rotation = eye.at("rotation_radians").get<std::array<float,3>>();
                camera_.position = {position[0],position[1],position[2]};
                camera_.rotation = {rotation[0],rotation[1],rotation[2]};
            }
        }
        if (texture_) {
            if (visible_->capture.contains("warnings") && ImGui::TreeNode("Preview warnings")) {
                for (const auto& warning : visible_->capture.at("warnings")) {
                    ImGui::TextWrapped("%s",warning.get_ref<const std::string&>().c_str());
                }
                ImGui::TreePop();
            }
            const auto width = std::max(1.f,std::min(704.f,ImGui::GetContentRegionAvail().x));
            ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture_)),{width,width*432.f/704.f});
            if (ImGui::IsItemHovered()) {
                const auto& io = ImGui::GetIO();
                distance_ = std::clamp(distance_ * std::pow(.87f, io.MouseWheel),4.f,220.f);
                const auto view = render::buildCameraView(camera_);
                if (free_) {
                    if (ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
                        camera_.rotation.x = std::clamp(camera_.rotation.x-io.MouseDelta.y*.006f,-1.5f,1.5f);
                        camera_.rotation.y -= io.MouseDelta.x*.006f;
                    }
                    const auto step = 20.f * io.DeltaTime;
                    camera_.position = camera_.position + view.forward * ((ImGui::IsKeyDown(ImGuiKey_W)-ImGui::IsKeyDown(ImGuiKey_S))*step + io.MouseWheel*2);
                    camera_.position = camera_.position + view.right * ((ImGui::IsKeyDown(ImGuiKey_D)-ImGui::IsKeyDown(ImGuiKey_A))*step);
                    camera_.position.y += (ImGui::IsKeyDown(ImGuiKey_E)-ImGui::IsKeyDown(ImGuiKey_Q))*step;
                } else {
                    if (ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
                        yaw_ -= io.MouseDelta.x * .007f;
                        pitch_ = std::clamp(pitch_ + io.MouseDelta.y * .007f,-.55f,1.5f);
                    }
                    if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                        if (!manualFocus_) {
                            const auto& eye = visible_->capture.at("camera");
                            const auto position = eye.at("position").get<std::array<float,3>>();
                            const auto rotation = eye.at("rotation_radians").get<std::array<float,3>>();
                            camera_.position = {position[0],position[1],position[2]};
                            camera_.rotation = {rotation[0],rotation[1],rotation[2]};
                            focus_ = camera_.position + render::buildCameraView(camera_).forward * distance_;
                            manualFocus_ = true;
                            follow_ = false;
                        }
                        const auto pan = render::buildCameraView(camera_);
                        focus_ = focus_ + pan.right * (-io.MouseDelta.x * distance_ / width);
                        focus_ = focus_ + pan.up * (io.MouseDelta.y * distance_ / width);
                    }
                }
                ImGui::SetItemTooltip("Right drag to orbit or look, middle drag to pan, scroll to zoom. Free camera uses WASD and Q/E.");
            }
        }
        json camera{{"style","lit_world"},{"view",free_ ? "explicit" : "orbit"},{"width",704u},{"height",432u},
            {"near",.5f},{"far",512.f},{"distance",distance_},{"orbit_yaw",yaw_},{"orbit_pitch",pitch_}};
        if (free_) {
            camera["position"] = vector(camera_.position);
            camera["rotation_radians"] = vector(camera_.rotation);
        } else if (manualFocus_) camera["focus"] = vector(focus_);
        if (!follow_ && visible_ && visible_->capture.at("origin").is_array()) {
            const auto origin = visible_->capture.at("origin").get<std::array<unsigned,2>>();
            camera["region"] = origin[0]/64*256 + origin[1]/64;
            camera["plane"] = visible_->capture.at("effective_plane");
        }
        observer_.camera(std::move(camera), follow_, paused_);
    }
    ImGui::End();
}

}
