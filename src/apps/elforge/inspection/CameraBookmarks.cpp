#include "inspection/CameraBookmarks.h"

#include <cstdio>
#include <imgui.h>
#include "explorer/CacheExplorerState.h"
#include "inspection/ReferencePanel.h"

namespace eld::elforge {
namespace {
nlohmann::json currentCamera(const CacheExplorerState& state) {
    if (state.viewportWidth <= 0 || state.viewportHeight <= 0)
        throw std::runtime_error("Open the map or model viewport before saving a camera.");
    const auto w=unsigned(state.viewportWidth), h=unsigned(state.viewportHeight);
    nlohmann::json spec;
    if (state.activeMap) {
        const auto& view = *state.activeMap;
        spec = bookmarks::map(view.scene.camera,w,h,view.indexEntry.regionId,state.mapPlane,view.cameraOffset,
                    view.averagePlaneHeights.at(state.mapPlane),state.mapYaw,state.mapPitch,state.mapDistance);
    } else {
        spec = bookmarks::model(state.camera,w,h,state.viewportCameraDistance);
    }
    forge::resolveCamera({},forge::parseCaptureRequest(spec));
    return spec;
}

void restore(CacheExplorerState& state, const nlohmann::json& spec) {
    const auto request = forge::parseCaptureRequest(spec);
    const auto camera = forge::resolveCamera({},request);
    if (!request.distance || !std::isfinite(*request.distance) || *request.distance<=0)
        throw std::runtime_error("Expected a positive camera distance.");
    if (state.activeMap) {
        auto& view = *state.activeMap;
        if (!spec.contains("region") || spec.at("region")!=view.indexEntry.regionId ||
            !spec.contains("plane") || !spec.at("plane").is_number_unsigned() ||
            spec.at("plane")>=view.averagePlaneHeights.size())
            throw std::runtime_error("Choose a camera from this map region.");
        const auto plane = spec.at("plane").get<std::size_t>();
        const auto pose = bookmarks::mapPose(request,camera,view.averagePlaneHeights.at(plane));
        if (state.mapPlane != plane) {
            state.selectedMapTile.reset();
            state.selectedMapLocationOrdinal.reset();
        }
        state.mapPlane = plane;
        state.mapYaw = pose.yaw;
        state.mapPitch = pose.pitch;
        state.mapDistance = pose.distance;
        view.cameraOffset = pose.offset;
        view.scene.camera = camera;
        state.mapViewportDirty = true;
    } else {
        if (request.style==forge::CaptureStyle::LitWorld || request.view!=forge::CaptureView::Explicit)
            throw std::runtime_error("Choose an explicit model bookmark.");
        const float p=camera.rotation.x, y=camera.rotation.y;
        const math::Vec3 forward{std::cos(p)*std::sin(y),-std::sin(p),std::cos(p)*std::cos(y)};
        state.camera = camera;
        state.viewportCameraDistance = *request.distance;
        state.viewportCameraPivot = camera.position+forward * *request.distance;
        state.viewerAutoOrbit = false;
    }
}
}

void ReferencePanel::cameraMenu(CacheExplorerState& state) {
    if (!ImGui::BeginMenu("Camera bookmarks",state.activeMap || state.activeRenderModel)) return;
    ImGui::TextDisabled("Studio / work / cameras");
    ImGui::SetNextItemWidth(245);
    if (ImGui::InputText("Name",bookmark_.data(),bookmark_.size())) cameraMessage_.clear();
    if (ImGui::BeginCombo("Saved","Choose a camera")) {
        try {
            std::vector<std::string> names;
            for (const auto& item : std::filesystem::directory_iterator(library_.cameraPath("example").parent_path()))
                if (item.path().extension()==".json" && item.is_regular_file() && !item.is_symlink())
                    names.push_back(item.path().stem().string());
            std::ranges::sort(names);
            if (names.empty()) ImGui::TextDisabled("No saved cameras");
            for (const auto& name : names) {
                if (name.size()>=bookmark_.size()) continue;
                if (ImGui::Selectable(name.c_str(),name==bookmark_.data())) {
                    std::snprintf(bookmark_.data(),bookmark_.size(),"%s",name.c_str());
                    cameraMessage_.clear();
                }
            }
        } catch (const std::exception& e) { cameraMessage_=e.what(); }
        ImGui::EndCombo();
    }
    try {
        if (ImGui::Button("Save new")) {
            library_.saveCamera(bookmark_.data(),currentCamera(state));
            cameraMessage_="Saved "+library_.cameraPath(bookmark_.data()).string();
        }
        ImGui::SameLine();
        if (ImGui::Button("Restore")) {
            restore(state,library_.loadCamera(bookmark_.data()));
            cameraMessage_="Restored camera in this viewport.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Copy capture JSON")) {
            ImGui::SetClipboardText(currentCamera(state).dump(2).c_str());
            cameraMessage_="Copied Forge capture request.";
        }
    } catch (const std::exception& e) { cameraMessage_=e.what(); }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+320);
    if (!cameraMessage_.empty()) ImGui::TextUnformatted(cameraMessage_.c_str());
    ImGui::TextDisabled("Saves camera framing only. Forge maps use world lighting. Set the Studio folder in References.");
    ImGui::PopTextWrapPos();
    ImGui::EndMenu();
}
}
