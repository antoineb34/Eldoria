#include "inspection/ReferencePanel.h"

#include <algorithm>
#include <cstdio>
#include <imgui.h>

namespace eld::elforge {
namespace {
using Json = nlohmann::json;
constexpr std::array Status{"study","revision","approved"};
const char* field(const Json& record,const char* name) {
    return record.at(name).get_ref<const std::string&>().c_str();
}
void issue(const std::string& message) {
    if (!message.empty()) ImGui::TextColored({1,.73f,.48f,1},"%s",message.c_str());
}
}

ReferencePanel::ReferencePanel() {
    std::snprintf(path_.data(),path_.size(),"%s",library_.root().c_str());
}

void ReferencePanel::Picture::clear() {
    if (texture) SDL_DestroyTexture(texture);
    *this = {};
}
void ReferencePanel::clear() {
    for (auto& p : pictures_) p.clear();
}

void ReferencePanel::choose(std::string id) {
    current_ = std::move(id);
    pair_ = pinned_ && !control_.empty() && current_ != control_;
    if (pinned_) return;
    if (const auto* item = library_.find(current_)) {
        const auto& variant = item->at("variant").get_ref<const std::string&>();
        if (!variant.empty() && library_.find(variant)) {
            control_ = variant;
            pair_ = true;
        }
    }
}

void ReferencePanel::refresh() {
    clear();
    message_.clear();
    started_ = true;
    if (library_.root() != path_.data()) {
        current_.clear();
        control_.clear();
        pinned_ = pair_ = false;
        library_ = ReferenceLibrary(path_.data());
    }
    try {
        library_.refresh();
        if (!library_.find(control_)) { control_.clear(); pinned_ = pair_ = false; }
        if (!library_.find(current_))
            choose(library_.records().empty() ? "" : field(library_.records().front(),"id"));
    } catch (const std::exception& e) { message_=e.what(); }
}

void ReferencePanel::card(SDL_Renderer* renderer,const std::string& id, Picture& picture,float width) {
    const auto* item = library_.find(id);
    if (!item) return;
    ImGui::PushID(&picture);
    if (ImGui::BeginChild("##Study",{width,0},true)) {
        ImGui::TextWrapped("%s",field(*item,"title"));
        ImGui::TextDisabled("%s   ·   %s",id.c_str(),field(*item,"status"));
        if (renderer && picture.id != id) {
            picture.clear();
            picture.id = id;
            try {
                const auto image = library_.image(id);
                auto* texture = SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STATIC,
                                                   image.width,image.height);
                if (!texture) throw std::runtime_error(SDL_GetError());
                if (!SDL_UpdateTexture(texture,nullptr,image.bytes().data(),image.width*4)) {
                    SDL_DestroyTexture(texture);
                    throw std::runtime_error(SDL_GetError());
                }
                SDL_SetTextureBlendMode(texture,SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(texture,SDL_SCALEMODE_NEAREST);
                picture.texture = texture;
                picture.width = float(image.width);
                picture.height = float(image.height);
            } catch (const std::exception& e) { picture.issue=e.what(); }
        }
        if (picture.texture) {
            const auto space=ImGui::GetContentRegionAvail();
            const float scale=std::min(space.x/picture.width, std::max(120.f,space.y*.66f)/picture.height);
            if (scale>0) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX()+(space.x-scale*picture.width)*.5f);
                ImGui::Image(reinterpret_cast<ImTextureID>(picture.texture),{scale*picture.width,scale*picture.height});
                if (ImGui::IsItemHovered() && scale < 1) {
                    const auto mouse = ImGui::GetMousePos(), begin = ImGui::GetItemRectMin();
                    const float w = std::min(260.f,picture.width), h = std::min(220.f,picture.height);
                    const float x = std::clamp((mouse.x-begin.x)/scale-w/2,0.f,picture.width-w);
                    const float y = std::clamp((mouse.y-begin.y)/scale-h/2,0.f,picture.height-h);
                    ImGui::BeginTooltip();
                    ImGui::Image(reinterpret_cast<ImTextureID>(picture.texture),{w,h},
                        {x/picture.width,y/picture.height},{(x+w)/picture.width,(y+h)/picture.height});
                    ImGui::EndTooltip();
                }
            }
        }
        issue(picture.issue);
        ImGui::TextWrapped("%s",field(*item,"notes"));
        ImGui::SeparatorText("Capture");
        const auto& tags = item->at("tags");
        std::string labels;
        for (const auto& tag : tags) {
            if (!labels.empty()) labels += "  /  ";
            labels += tag.get_ref<const std::string&>();
        }
        ImGui::TextWrapped("%s",labels.c_str());
        for (const auto key : {"camera","asset","source","recipe"})
            if (*field(*item,key)) ImGui::TextWrapped("%s",field(*item,key));
        if (!item->at("reviews").empty()) ImGui::SeparatorText("Review history");
        for (const auto& review : item->at("reviews")) {
            ImGui::TextDisabled("%s   ·   %s",field(review,"at"),field(review,"status"));
            ImGui::TextWrapped("%s",field(review,"notes"));
        }
    }
    ImGui::EndChild();
    ImGui::PopID();
}

void ReferencePanel::addDialog() {
    if (!ImGui::BeginPopupModal("Add reference",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::PushItemWidth(320);
    ImGui::TextDisabled("PNG, JPEG or WebP. Paths are relative to Studio or absolute.");
    ImGui::InputText("Image",image_.data(),image_.size());
    ImGui::InputText("Title",title_.data(),title_.size());
    ImGui::InputText("Source and use",source_.data(),source_.size());
    ImGui::InputText("Camera",camera_.data(),camera_.size());
    ImGui::InputText("Tags, comma separated",tags_.data(),tags_.size());
    ImGui::InputText("Asset (optional)",asset_.data(),asset_.size());
    ImGui::InputText("Recipe (optional)",recipe_.data(),recipe_.size());
    ImGui::InputTextMultiline("Notes",notes_.data(),notes_.size(),{320,75});
    if (!current_.empty()) ImGui::Checkbox("Compare against selected study",&variant_);
    issue(error_);
    if (ImGui::Button("Add study")) {
        try {
            const auto added = library_.add(image_.data(),title_.data(),source_.data(),camera_.data(),notes_.data(),
                                tags_.data(),variant_ ? current_ : "",asset_.data(),recipe_.data());
            if (variant_) pinned_=false;
            choose(added);
            filter_=0;
            query_[0]=0;
            image_[0]=title_[0]=asset_[0]=recipe_[0]=0;
            message_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& e) { error_=e.what(); }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    ImGui::PopItemWidth();
    ImGui::EndPopup();
}

void ReferencePanel::reviewDialog() {
    if (!ImGui::BeginPopupModal("Review reference",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted(current_.c_str());
    ImGui::Combo("Decision",&decision_,"Study\0Needs revision\0Approved\0");
    ImGui::InputTextMultiline("Notes",notes_.data(),notes_.size(),{350,96});
    issue(error_);
    if (ImGui::Button("Save review")) {
        try {
            library_.review(current_,Status[decision_],notes_.data());
            message_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& e) { error_=e.what(); }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void ReferencePanel::render(SDL_Renderer* renderer) {
    if (!started_) refresh();
    ImGui::TextUnformatted("Studio");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::max(100.f,ImGui::GetContentRegionAvail().x-188));
    const auto enter=ImGui::InputText("##StudioRoot",path_.data(),path_.size(),ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Refresh") || enter) refresh();
    ImGui::SameLine();
    if (ImGui::Button("Add image")) {
        notes_[0]=0;
        error_.clear();
        variant_=false;
        ImGui::OpenPopup("Add reference");
    }
    addDialog();
    issue(message_);
    const float rail=std::clamp(ImGui::GetContentRegionAvail().x*.24f,150.f,270.f);
    if (ImGui::BeginChild("##StudyList",{rail,0},true)) {
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##SearchStudies","Search references",query_.data(),query_.size());
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##StudyStatus",&filter_,"All references\0Studies\0Needs revision\0Approved\0");
        const auto keys=library_.search(query_.data(),filter_? Status[filter_-1] : "");
        ImGui::TextDisabled("%zu of %zu",keys.size(),library_.records().size());
        for (const auto& id : keys) {
            const auto* record=library_.find(id);
            ImGui::PushID(id.c_str());
            const auto pos=ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##Ref",id==current_,0,{0,ImGui::GetTextLineHeight()*2+8})) choose(id);
            const auto label=field(*record,"title");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",label);
            auto* draw=ImGui::GetWindowDrawList();
            draw->AddText({pos.x+4,pos.y+3},ImGui::GetColorU32(ImGuiCol_Text),label);
            draw->AddText({pos.x+4,pos.y+ImGui::GetTextLineHeight()+5},ImGui::GetColorU32(ImGuiCol_TextDisabled),id.c_str());
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##StudyView")) {
        if (!current_.empty()) {
            if (ImGui::Button("Review")) {
                notes_[0]=0;
                decision_=0;
                error_.clear();
                ImGui::OpenPopup("Review reference");
            }
            reviewDialog();
            ImGui::SameLine();
            if (pinned_) {
                if (ImGui::Button("Unpin A")) { pinned_=false; control_.clear(); pair_=false; }
            } else if (ImGui::Button("Pin as A")) { control_=current_; pinned_=true; pair_=false; }
            if (!control_.empty()) {
                ImGui::SameLine();
                if (control_!=current_) {
                    ImGui::Checkbox("Compare",&pair_);
                    ImGui::SameLine();
                }
                ImGui::TextDisabled("A  %s",control_.c_str());
            }
            const auto* left=library_.find(control_);
            const auto* right=library_.find(current_);
            if (pair_ && left && right && control_!=current_) {
                if (left->at("camera") != right->at("camera")) ImGui::TextWrapped("Different camera descriptions");
                card(renderer,control_,pictures_[0],(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*.5f);
                ImGui::SameLine();
            }
            card(renderer,current_,pictures_[1],0);
        } else ImGui::TextWrapped("Select a study or add a local reference image.");
    }
    ImGui::EndChild();
}

}
