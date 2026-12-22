#include "live/AnimationInspection.h"
#include <cmath>
#include "explorer/CacheExplorer.h"
#include "viewport/ViewerCamera.h"
#include "ui/IconButton.h"
#include "ui/PropertyTable.h"
#include "explorer/AssetNavigation.h"
#include "assets/model/ModelEncoder.h"
#include "graphics/model/CompiledFace.h"
#include "graphics/model/ModelAttributes.h"
#include "ui/InspectorCategories.h"

#include <algorithm>
#include <limits>
#include <unordered_set>

#include <imgui.h>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "live/LiveWorkspace.h"
#include "publication/CompileOptions.h"
#include <nlohmann/json.hpp>
#include "render/scene/Pose.h"

namespace eld::elforge {
namespace {

// Show the exact native swatch before an edit. Replaying the RGB command
// then passes strict compilation without turning on lossy import options.
math::Vec3 nativeColorSwatch(const float* rgb) {
    const auto packed = graphics::quantizeNativeColor({
        std::clamp(rgb[0],0.f,1.f),std::clamp(rgb[1],0.f,1.f),std::clamp(rgb[2],0.f,1.f)});
    const auto color = graphics::expandNativeColor(packed,0);
    const math::Vec3 result{color.x,color.y,color.z};
    const auto origin = ImGui::GetCursorScreenPos();
    const auto side = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddRectFilled(origin,{origin.x+side,origin.y+side},
        ImGui::GetColorU32(ImVec4(color.x,color.y,color.z,1)));
    ImGui::Dummy({side,side});
    ImGui::SameLine();
    ImGui::TextDisabled("Native color %u",unsigned(graphics::quantizeNativeColor(result)));
    return result;
}

}


void CacheExplorer::renderSharedDraftMenu() {
    if (!authoringHost_) return;
    try {
        discoverSharedStudioAssets();
        if (!authoringHost_->tryAccess([&](forge::live::Workspace& workspace) {
            const auto status=workspace.status();
            if (ImGui::BeginMenu("Handoff requests",!status.at("handoff_requests").empty())) {
                for (const auto& request : status.at("handoff_requests")) {
                    if (request.at("owner") != status.at("local_editor")) continue;
                    const auto name = request.at("draft").get<std::string>();
                    const auto requester = request.at("requester").get<std::string>();
                    const auto& target = status.at("drafts").at(name).at("target");
                    ImGui::PushID(requester.c_str());
                    ImGui::Text("%s · %s · revision %s",name.c_str(),requester.c_str(),
                                request.at("revision").dump().c_str());
                    if (target.at("type")=="world") ImGui::Text("Regions %s",target.at("regions").dump().c_str());
                    if (ImGui::MenuItem("Approve handoff")) {
                        // The owner explicitly confirms the observed revision. No
                        // transfer occurs when merely displaying a request.
                        const auto result = workspace.run({{"op","take_over"},{"draft",name},
                            {"id","editor-request-" + status.at("change").dump()},
                            {"session",workspace.localEditorSession()},
                            {"revision",request.at("revision")},{"generation",request.at("generation")},
                            {"assignee",requester}});
                        followMessage_ = result.value("ok",false) ? requester + " controls " + name
                            : result.value("message","Handoff rejected");
                    }
                    ImGui::PopID();
                }
                ImGui::EndMenu();
            }
            renderAuxiliaryDraftMenu(workspace);
            if (ImGui::BeginMenu("Maps")) {
                for (const auto& [name,summary]:status.at("drafts").items()) {
                    if (summary.value("delivered",false) || summary.at("target").at("type")!="world") continue;
                    if (!ImGui::BeginMenu((name + " · " + summary.at("owner").get<std::string>()).c_str())) continue;
                    for (const auto& value : summary.at("target").at("regions")) {
                        const auto id = value.get<std::uint16_t>();
                        const auto* node = assetnav::find(state_.rootNode,{eld::asset::AssetKind::Region,id});
                        if (ImGui::MenuItem(("Region " + std::to_string(id)).c_str(),nullptr,false,node != nullptr)) {
                            rememberExplorerDocument();
                            state_.selection = assetnav::selection(*node);
                            editableRegionDocuments_.insert(state_.selection.key);
                            pinCurrentDocument();
                        }
                    }
                    if (!summary.value("independent_world",false)) {
                        const bool clean = summary.at("owner")==status.at("local_editor") &&
                            !summary.value("can_undo",false) && !summary.value("can_redo",false);
                        if (ImGui::MenuItem("Release clean legacy world",nullptr,false,clean)) {
                            const auto result = workspace.run({{"op","abandon_document"},{"draft",name},
                                {"id","editor-release-world-" + status.at("change").dump()},
                                {"session",workspace.localEditorSession()},{"revision",summary.at("revision")}});
                            cacheReloadStatus_ = result.value("ok",false) ? "Released legacy world claims"
                                : result.value("message","Could not release legacy world");
                        }
                    }
                    const auto selected = state_.selection.regionId;
                    const bool canInclude = summary.value("independent_world",false) &&
                        summary.at("owner")==status.at("local_editor") &&
                        state_.selection.type==CacheTreeNodeType::MapRegion && selected>=0 &&
                        !workspace.worldRevision(static_cast<std::uint16_t>(selected));
                    if (ImGui::MenuItem("Include selected region",nullptr,false,canInclude)) {
                        const auto result = workspace.run({{"op","expand_world"},{"draft",name},
                            {"id","editor-include-" + status.at("change").dump()},
                            {"session",workspace.localEditorSession()},
                            {"revision",summary.at("revision")},{"regions",nlohmann::json::array({selected})}});
                        if (result.value("ok",false)) {
                            editableRegionDocuments_.insert(state_.selection.key);
                            pinCurrentDocument();
                        } else cacheReloadStatus_ = result.value("message","Expansion rejected");
                    }
                    ImGui::EndMenu();
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Models")) {
                for (const auto& [name,summary]:status.at("drafts").items()) {
                    if (summary.value("delivered",false)) continue;
                    const auto revision=workspace.modelRevision(name);
                    if (!revision) continue;
                    if (ImGui::MenuItem(name.c_str())) {
                        if (state_.selection.key == "forge/shared-model/" + name) {
                            pinCurrentDocument();
                        } else {
                            beginModelRequest(eld::studio::Workspace::Modeling);
                            studioRequestedModelDraft_=name;
                        }
                    }
                }
                ImGui::EndMenu();
            }
        })) ImGui::TextDisabled("Forge busy");
        if (ImGui::BeginMenu("Asset definitions")) {
            for (const auto& selection:studioCreatedAssets_) {
                if (ImGui::MenuItem((selection.label+"###"+selection.key).c_str())) {
                    state_.selection=selection;
                    pinCurrentDocument();
                }
            }
            ImGui::EndMenu();
        }
    } catch (const std::exception& error) {
        ImGui::TextWrapped("%s",error.what());
    }
}

void CacheExplorer::renderSharedModelForge(bool docked) {
    using namespace eld::forge;
    using Json = nlohmann::json;
    using ui::Icon;
    using ui::iconButton;
    const bool animationWorkspace = studio_.workspace == eld::studio::Workspace::Animation;
    auto& clipId = modelView_.clip;
    auto& animationRevision = modelView_.clipRevision;
    std::optional<ModelAnimationPreview> nextAnimation;
    if (!animationWorkspace && modelAnimationPreview_) {
        modelAnimationPreview_.reset();
        state_.activePose.reset();
        sharedModelPreviewRevision_ = UINT64_MAX;
    }
    const bool appearanceWorkspace = studio_.workspace == eld::studio::Workspace::Materials;
    auto& selectedMesh = state_.studioSelectedMesh;
    state_.studioMoveAllowed = false;
    state_.studioDragPreview.reset();

    auto& tools = modelView_.tools;
    auto& uvTextureId = tools.textureId;
    static std::optional<assets::model::ModelId> requestedModel;
    static bool dockOpen[3]={false,false,true};
    static float dockHeight[3]={110.f,110.f,150.f};
    static int family=0;
    static int page=0;
    static int previousLibraryWorkspace=-1;
    const int libraryWorkspace=appearanceWorkspace?1:animationWorkspace?2:0;
    if (previousLibraryWorkspace!=libraryWorkspace) { family=appearanceWorkspace?1:0; page=0; previousLibraryWorkspace=libraryWorkspace; }
    auto& modelBinaryRequested = modelView_.binary;
    const bool modelBinary=docked && modelBinaryRequested;
    const int inspectorColumn=2;
    struct TimelineRow { std::string label; std::vector<double> keys; };
    std::vector<TimelineRow> timelineRows;
    double timelineDuration=0.;
    bool& libraryOpen=dockOpen[libraryWorkspace];
    float& libraryHeight=dockHeight[libraryWorkspace];
    const float height = std::max(1.f, ImGui::GetContentRegionAvail().y - (docked ? (libraryOpen ? std::min(libraryHeight,ImGui::GetContentRegionAvail().y*.40f)+30.f : 30.f) : 0.f));
    const float panelHeight = std::max(1.f, height - ImGui::GetFrameHeightWithSpacing()*2.f - 4.f);
    bool inspectorPanel = false;
    if (docked) {
        if (!ImGui::BeginTable(appearanceWorkspace?"MaterialsLayout":"ModelingLayout",3,
                ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV |
                ImGuiTableFlags_SizingStretchProp)) return;
        ImGui::TableSetupColumn("Scene", ImGuiTableColumnFlags_WidthStretch,appearanceWorkspace?.15f:.19f);
        ImGui::TableSetupColumn("Viewport", ImGuiTableColumnFlags_WidthStretch,appearanceWorkspace?.45f:.55f);
        ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthStretch,appearanceWorkspace?.40f:.26f);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::BeginChild("##ModelDocumentsScroll", ImVec2(0,panelHeight), false);
        ImGui::PushItemWidth(-1.f);
        ImGui::TextUnformatted("Scene");
        ImGui::Separator();
    }
    std::shared_ptr<const render::RenderModel> preview;
    bool frame = false;
    bool modelEditable=false;
    try {
        const bool accessed = authoringHost_->tryAccess([&](auto& workspace) {
            const auto status = workspace.status();
            const auto change=status.at("change").template get<std::uint64_t>();
            const auto project=status.at("project").template get<std::string>();
            if (projectTexturePreviewChange_!=change || projectTexturePreviewProject_!=project) {
                for (const auto& [id,texture]:projectTexturePreviews_)
                    if (texture) SDL_DestroyTexture(texture);
                projectTexturePreviews_.clear();
                projectTexturePreviewChange_=change;
                projectTexturePreviewProject_=project;
            }
            const auto projectTexture=[&](std::uint16_t id)->SDL_Texture* {
                if (const auto it=projectTexturePreviews_.find(id);it!=projectTexturePreviews_.end())
                    return it->second;
                if (!thumbnailRenderer_) return nullptr;
                std::shared_ptr<const eld::render::Texture> pixels;
                try {
                    pixels=projectTextures().find(id);
                } catch (const std::exception&) {
                    return nullptr;
                }
                if (!pixels) return nullptr;
                auto* texture=SDL_CreateTexture(thumbnailRenderer_,SDL_PIXELFORMAT_RGBA32,
                    SDL_TEXTUREACCESS_STATIC,pixels->width,pixels->height);
                if (!texture) return nullptr;
                if (!SDL_UpdateTexture(texture,nullptr,pixels->rgba.data(),pixels->width*4)) {
                    SDL_DestroyTexture(texture);
                    return nullptr;
                }
                SDL_SetTextureBlendMode(texture,SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(texture,SDL_SCALEMODE_NEAREST);
                projectTexturePreviews_[id]=texture;
                return texture;
            };
            const auto& drafts = status.at("drafts");
            const auto session = workspace.localEditorSession();
            const auto request = [&](Json value) {
                value["session"] = session;
                const auto result = workspace.run(value);
                if (!result.value("ok", false))
                    throw std::runtime_error(result.value("message", "Model command rejected"));
                return result;
            };
            const auto attach = [&](const std::string& name) {
                const auto key = "forge/shared-model/" + name;
                if (state_.selection.key != key) {
                    state_.selection = {.type=CacheTreeNodeType::Model, .label=name, .key=key};
                    pinCurrentDocument();
                    lastSelectedKey_ = key;
                    handleSelectionChanged();
                }
                state_.studioGeometryAction=0;
                state_.studioPendingMove.reset();
                state_.sharedTransformDrag.reset();
                sharedModelName_ = name;
                sharedModelPreviewRevision_ = UINT64_MAX;
            };
            const auto open = [&](ModelTarget target) {
                // Attaching to a private agent draft must not transfer authority.
                if (const auto existing = workspace.editorDocument(CommandTarget{target})) {
                    attach(*existing);
                    return;
                }
                const auto encoded = Json::parse(CommandWriter{}.write(CommandSequence{target,{}}));
                std::string name;
                for (unsigned i=1;;++i) {
                    name = "studio-model-" + std::to_string(change)+"-"+std::to_string(i);
                    if (!drafts.contains(name)) break;
                }
                const auto opened = request({{"op","open"},{"draft",name},{"id","open-"+name},
                    {"target",encoded.at("target")},{"shared",true},{"document",true}});
                attach(opened.at("draft").template get<std::string>());
            };
            if (studioRequestedNativeModel_) {
                const auto native=std::exchange(studioRequestedNativeModel_,std::nullopt);
                open(StoredModel{*native});
            }
            if (studioRequestedModelDraft_) {
                const auto name = *studioRequestedModelDraft_;
                studioRequestedModelDraft_.reset();
                const auto revision=workspace.modelRevision(name);
                if (!revision)
                    throw std::runtime_error("Model draft is unavailable");
                attach(name);
            }
            if (!docked) {
                if (ImGui::Button("New model")) open(NewModel{});
                ImGui::SameLine();
                if (ImGui::Button("Open selected model")) {
                    const auto& selected=state_.selection;
                    if (selected.type!=CacheTreeNodeType::Model || selected.fileId<0 || selected.fileId>65535)
                        throw std::runtime_error("Select a native model first");
                    open(StoredModel{static_cast<assets::model::ModelId>(selected.fileId)});
                }
            }
            if (requestedModel) {
                const auto id=*requestedModel; requestedModel.reset(); open(StoredModel{id});
            }
            if (sharedModelName_.empty()) return;
            const auto revision = workspace.documentRevision(sharedModelName_);
            if (!revision) throw std::runtime_error("Shared model no longer exists");
            const auto& document = workspace.modelInspection(sharedModelName_).draft().document;
            const bool frozen = revision->delivered;
            if (frozen) {
                for (const auto& asset:workspace.publishedAssets()) if (asset.name==sharedModelName_)
                    if (const auto* model=std::get_if<StoredModel>(&asset.identity))
                        ImGui::Text("Committed model #%u",unsigned(model->id));
            } else ImGui::TextDisabled("%s · r%llu",documentDraftStatus(sharedModelName_),static_cast<unsigned long long>(revision->revision));
            if (auto picked = std::exchange(pendingNpcModel_,std::nullopt);
                picked && picked->draft == sharedModelName_) {
                studio_.activate(picked->context);
                modelView_.workspace = picked->context;
                modelView_.binary = false;
                state_.studioElements.clear();
                if (picked->nativeFace && picked->revision == revision->revision) {
                    if (const auto face = graphics::compiledFace(document,*picked->nativeFace)) {
                        selectedMesh = modelView_.mesh = face->mesh;
                        state_.studioElementMode = true;
                        state_.studioBoxSelect = false;
                        state_.studioElementKind = 2;
                        state_.studioElements = {face->face};
                        state_.studioElementRevision = revision->revision;
                    }
                } else if (picked->nativeFace) {
                    modelForgeStatus_ = "The model changed. Select the face again.";
                }
            }
            bool waitingForPrivateEdit = false;
            if (const auto entry = drafts.find(sharedModelName_);
                entry != drafts.end() && entry->contains("npc_link") && entry->at("npc_link").is_object()) {
                const auto& link = entry->at("npc_link");
                ImGui::TextWrapped("NPC #%u · %s %u",link.at("id").template get<unsigned>(),
                    link.at("part") == "head" ? "Dialogue head" : "Body model",
                    link.at("slot").template get<unsigned>() + 1);
                waitingForPrivateEdit = !frozen && !link.value("active",false);
                if (waitingForPrivateEdit)
                    ImGui::TextWrapped("Edit the model to link a private copy.");
                else if (!frozen) ImGui::TextDisabled("Private copy linked");
            }
            // Use the revision actually displayed, not a silently refreshed revision.
            const bool stale = frozen || state_.studioModelRevision != revision->revision ||
                sharedModelPreviewRevision_ != revision->previewRevision;
            modelEditable=!frozen;
            const auto send = [&](const char* op, Json extra = Json::object()) {
                extra["op"] = op;
                extra["draft"] = sharedModelName_;
                extra["revision"] = revision->revision;
                // An agent-supplied draft name can itself occupy all 64
                // identifier characters. Use the pinned workspace version.
                extra["id"] = std::string("studio-model-")+op+"-"+std::to_string(change);
                request(std::move(extra));
                pinCurrentDocument();
                modelForgeStatus_ = "Edit applied";
            };
            state_.studioModelRevision = revision->revision;
            state_.studioMoveAllowed = false;
            if (auto move = std::exchange(state_.studioPendingMove, std::nullopt)) {
                if (!stale && move->key == "forge/shared-model/"+sharedModelName_ &&
                    move->revision == revision->revision && selectedMesh == move->mesh) {
                    const auto selection = "studio-move-"+std::to_string(move->mesh);
                    GeometryTransform transform = TranslateGeometry{move->offset};
                    if (move->mode == ViewportGizmoMode::Rotate)
                        transform = RotateGeometry{move->offset, move->pivot};
                    else if (move->mode == ViewportGizmoMode::Scale)
                        transform = ScaleGeometry{move->offset, move->pivot};
                    GeometryQuery query=AllGeometry{};
                    if (!move->vertices.empty()) query=GeometryIds{move->vertices};
                    const auto sequence = CommandSequence{ModelTarget{NewModel{}}, {
                        ModelCommand{SelectGeometry{selection,NamedGeometry{move->mesh},ElementKind::Vertex,query}},
                        ModelCommand{TransformGeometry{selection,transform}}}};
                    const auto encoded = Json::parse(CommandWriter{}.write(sequence));
                    send("apply",{{"commands",encoded.at("commands")}});
                } else {
                    modelForgeStatus_ = "Move cancelled: document changed";
                }
                return;
            }
            ImGui::BeginDisabled(stale);
            const auto primitive = tools.primitive(document);
            ImGui::BeginDisabled(!revision->canUndo);
            bool undo = iconButton("ModelUndo",Icon::Undo,"Undo model edit");
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!revision->canRedo);
            bool redo = iconButton("ModelRedo",Icon::Redo,"Redo model edit");
            ImGui::EndDisabled();
            bool policy = false;

            if (ImGui::CollapsingHeader("Session settings")) {
                const auto saved = documentSaveStates_.find(sharedModelName_);
                ImGui::BeginDisabled(saved == documentSaveStates_.end() || !saved->second.owned);
                policy = ImGui::Button(
                    "Enable collaborative history");
                ImGui::EndDisabled();
            }
            ImGui::EndDisabled();
            if (primitive) {
                const auto sequence = CommandSequence{ModelTarget{NewModel{}},
                    {ModelCommand{*primitive}}};
                const auto encoded = Json::parse(CommandWriter{}.write(sequence));
                send("apply",{{"commands",encoded.at("commands")}});
            } else if (undo) send("undo");
            else if (redo) send("redo");
            else if (policy) send("history_policy",{{"policy","collaborative"}});
            ImGui::Spacing();
            ImGui::Separator();

            const auto& currentDocument =
                workspace.modelInspection(
                    sharedModelName_).draft().document;

            if (primitive && !currentDocument.meshes.empty()) selectedMesh=currentDocument.meshes.back().id;
            if (selectedMesh && std::none_of(currentDocument.meshes.begin(),currentDocument.meshes.end(),
                    [&](const auto& mesh){return mesh.id==*selectedMesh;})) selectedMesh.reset();
            if (!selectedMesh && !currentDocument.meshes.empty()) selectedMesh=currentDocument.meshes.front().id;
            if (currentDocument.meshes.empty())
                ImGui::TextDisabled("No geometry");

            for (const auto& mesh : currentDocument.meshes) {
                ImGui::PushID(static_cast<int>(mesh.id));

                if (ImGui::Selectable(
                        mesh.name.c_str(),
                        selectedMesh == mesh.id)) {
                    if (selectedMesh != mesh.id) state_.studioElements.clear();
                    selectedMesh = mesh.id;
                }

                ImGui::PopID();
            }

            if (docked) {
                ImGui::PopItemWidth();
                ImGui::EndChild();
                ImGui::TableSetColumnIndex(inspectorColumn);
                ImGui::BeginChild("##ModelInspectorScroll", ImVec2(0,panelHeight), false);
                ImGui::PushItemWidth(-1.f);
                inspectorPanel = true;
                if (ImGui::Selectable("Inspector",!modelBinary,0,ImVec2(90,0))) modelBinaryRequested=false;
                ImGui::SameLine();
                if (ImGui::Selectable("Binary",modelBinary,0,ImVec2(70,0))) modelBinaryRequested=true;
                ImGui::Separator();
            }
            Json options = Json::object();
            if (!frozen) {
                const auto current=workspace.modelRevision(sharedModelName_);
                if (current) options = tools.nativeOptions(workspace.modelInspection(sharedModelName_),current->previewRevision);
                if (renderAssetCommit(workspace,sharedModelName_,revision->revision,
                        !waitingForPrivateEdit && !stale && current && current->revision==revision->revision &&
                        !state_.sharedTransformDrag && !state_.studioPendingMove,modelForgeStatus_,&options,tools.nativeReady())) {
                    // Delivery releases the authoring session and invalidates currentDocument.
                    modelEditable=false;
                    return;
                }
            } else {
                ImGui::TextDisabled("Committed to project · read-only");
                if (modelBinary) options = workspace.committedOptions(sharedModelName_);
            }
            if (modelBinary) {
                // Exactly the payload generated by the native compiler. Never
                // fabricate byte offsets for an editable-only model document.
                state_.studioElementMode=false;
                const auto current=workspace.modelRevision(sharedModelName_);
                if (current) {
                    const CacheSelection binarySelection{.type=CacheTreeNodeType::Model,
                        .label=sharedModelName_,.key="forge/shared-model/"+sharedModelName_+"/encoding/"+options.dump()};
                    ImGui::TextDisabled("Compiled native model");
                    static std::string failureKey, failureMessage;
                    static std::uint64_t failureRevision=UINT64_MAX, failureChange=UINT64_MAX;
                    try {
                        if (failureKey==project+"/"+binarySelection.key && failureRevision==current->revision && failureChange==change && !failureMessage.empty())
                            throw std::runtime_error(failureMessage);
                        if (hexInspector_.needsDefinitionDraft(assets_.cache(),binarySelection,current->revision)) {
                            const auto compiled=workspace.modelInspection(sharedModelName_).compileWithReport(readModelOptions(options));
                            hexInspector_.setDefinitionDraft(CacheTreeNodeType::Model,current->revision,
                                assets::model::ModelEncoder{}.encode(compiled.model));
                        }
                        hexInspector_.render(assets_.cache(),binarySelection);
                    } catch (const std::exception& error) {
                        hexInspector_.clearDefinitionDraft();
                        failureKey=project+"/"+binarySelection.key;
                        failureRevision=current->revision;
                        failureChange=change;
                        failureMessage=error.what();
                        ImGui::TextWrapped("Native encoding unavailable: %s",error.what());
                    }
                }
            } else if (animationWorkspace) {
                state_.studioMoveAllowed = false;
                state_.studioElementMode = false;
                const auto animRevision = workspace.modelRevision(sharedModelName_);
                if (!animRevision || animationRevision != animRevision->revision) {
                    modelView_.resumeClip.reset();
                    animationRevision = animRevision ? animRevision->revision : UINT64_MAX;
                    modelAnimationPreview_.reset();
                    state_.activePose.reset();
                    sharedModelPreviewRevision_ = UINT64_MAX;
                }
                ImGui::TextUnformatted("Animation clips");
                static char clipName[96] = "Idle";
                ImGui::InputText("##NewClip",clipName,sizeof(clipName));
                ImGui::BeginDisabled(stale || !animRevision || animRevision->revision != revision->revision || !clipName[0]);
                const bool createClip = ImGui::Button("Create clip",ImVec2(-1,0));
                ImGui::EndDisabled();
                for (const auto& clip : currentDocument.animations) {
                    ImGui::PushID(static_cast<int>(clip.id));
                    if (ImGui::Selectable(clip.name.c_str(),clipId == clip.id)) {
                        clipId = clip.id;
                        modelView_.resumeClip.reset();
                        modelAnimationPreview_.reset();
                        state_.activePose.reset();
                        sharedModelPreviewRevision_ = UINT64_MAX;
                    }
                    ImGui::PopID();
                }
                const auto clip = std::find_if(currentDocument.animations.begin(),currentDocument.animations.end(),
                    [&](const auto& c){return clipId == c.id;});
                if (clip != currentDocument.animations.end()) {
                    double duration = clip->duration.value_or(0.0);
                    for (const auto& track : clip->tracks)
                        for (const auto& key : track.keys) duration=std::max(duration,key.time);
                    ImGui::Text("%.2f seconds | %zu tracks",duration,clip->tracks.size());
                    ImGui::BeginDisabled(currentDocument.meshes.empty() || duration <= 0.0);
                    const bool previewClip = ImGui::Button("Preview clip",ImVec2(-1,0));
                    ImGui::EndDisabled();
                    const auto resume = std::exchange(modelView_.resumeClip, std::nullopt);
                    if ((previewClip || resume) && !currentDocument.meshes.empty() && duration > 0.0) {
                        nextAnimation.emplace(workspace.modelAnimationPreview(sharedModelName_,NamedGeometry{clip->id}));
                        if (resume && !previewClip) resume->restore(nextAnimation->player);
                        else nextAnimation->player.pause();
                    }
                    if (modelAnimationPreview_) {
                        auto& player=modelAnimationPreview_->player;
                        if (ImGui::Button(player.isPlaying()?"Pause":"Play")) player.setPlaying(!player.isPlaying());
                        ImGui::SameLine();
                        if (ImGui::Button("Restart")) {player.restart();state_.activePose=modelAnimationPreview_->object().pose;}
                        bool loop=player.isLooping();
                        if (ImGui::Checkbox("Loop",&loop)) player.setLooping(loop);
                        float speed=player.speed();
                        if (ImGui::SliderFloat("##Speed",&speed,.25f,2.f,"Speed %.2fx")) player.setSpeed(speed);
                        double time=player.sampleMilliseconds()/1000.0, zero=0.0;
                        if (ImGui::SliderScalar("##Time",ImGuiDataType_Double,&time,&zero,&duration,"%.3f s")) {
                            player.pause();player.seekMilliseconds(time*1000.0);state_.activePose=modelAnimationPreview_->object().pose;
                        }
                    }
                    if (ImGui::TreeNode("Native frame compatibility")) {
                        ImGui::TextWrapped("Use the model ID of the matching bind mesh. This checks stepped "
                                           "translations at 20 ms intervals. The clip stays on the model.");
                        auto& binding=modelView_.clipBinding;
                        ImGui::TextUnformatted("Binding model ID");
                        ImGui::InputInt("##ClipBinding",&binding,0,0);
                        const auto key=std::to_string(revision->previewRevision)+"/"+std::to_string(clip->id)+
                            "/"+std::to_string(binding)+"/"+options.dump();
                        ImGui::BeginDisabled(stale || binding<0 || binding>UINT16_MAX);
                        if (ImGui::Button("Check native frames",ImVec2(-1,0))) {
                            modelView_.clipCheckKey=key;
                            try {
                                const auto result=live::inspectClip(workspace.modelInspection(sharedModelName_),
                                    {{"clip",clip->id},{"binding",static_cast<std::uint16_t>(binding)},{"options",options}});
                                modelView_.clipCheckResult=std::to_string(result.at("cycles").size())+
                                    " provisional frames · "+std::to_string(result.at("bytes").size())+" bytes";
                            } catch (const std::exception& error) { modelView_.clipCheckResult=error.what(); }
                        }
                        ImGui::EndDisabled();
                        if (modelView_.clipCheckKey==key) ImGui::TextWrapped("%s",modelView_.clipCheckResult.c_str());
                        ImGui::TreePop();
                    }
                    ImGui::Separator();
                    timelineDuration=duration;
                    for (const auto& track : clip->tracks) {
                        const auto node=std::find_if(currentDocument.nodes.begin(),currentDocument.nodes.end(),[&](const auto& n){return n.id==track.node;});
                        const char* property=track.property==graphics::model::TrackProperty::Translation?"Position":track.property==graphics::model::TrackProperty::Rotation?"Rotation":"Scale";
                        TimelineRow row{std::string(node==currentDocument.nodes.end()?"Unknown node":node->name.c_str())+" / "+property,{}};
                        for (const auto& key:track.keys) row.keys.push_back(key.time);
                        timelineRows.push_back(std::move(row));
                    }
                }
                ImGui::Separator();
                ImGui::TextUnformatted("Rig inspection");
                for (const auto& skeleton:currentDocument.skeletons) {
                    ImGui::PushID(static_cast<int>(skeleton.id));
                    if (ImGui::TreeNode(skeleton.name.c_str())) {
                        for (const auto& joint:skeleton.joints) ImGui::BulletText("%s (#%u)",joint.name.c_str(),static_cast<unsigned>(joint.id));
                        ImGui::TreePop();
                    }
                    ImGui::PopID();
                }
                if (currentDocument.skeletons.empty()) ImGui::TextDisabled("No skeletons authored.");
                if (createClip) {
                    const auto sequence=CommandSequence{ModelTarget{NewModel{}},{ModelCommand{AnimationCommand{CreateClip{clipName}}}}};
                    const auto encoded=Json::parse(CommandWriter{}.write(sequence));
                    send("apply",{{"commands",encoded.at("commands")}});
                }
            } else {
            const auto selected = std::find_if(
                currentDocument.meshes.begin(),
                currentDocument.meshes.end(),
                [&](const auto& mesh) {
                    return selectedMesh == mesh.id;
                });

            if (selected != currentDocument.meshes.end()) {
                const auto meshId = selected->id;
                // First implementation: one rigid root instance with identity basis.
                unsigned instances = 0;
                bool compatible = true;
                for (const auto& node : currentDocument.nodes) {
                    if (node.mesh != meshId) continue;
                    ++instances;
                    const auto& t = node.transform;
                    compatible = compatible && !node.parent && !node.skin && !t.affine &&
                        t.rotation.x == 0 && t.rotation.y == 0 && t.rotation.z == 0 &&
                        t.rotation.w == 1 && t.position.x == 0 && t.position.y == 0 && t.position.z == 0 && t.scale.x == 1 && t.scale.y == 1 && t.scale.z == 1;
                }
                state_.studioMoveAllowed = !appearanceWorkspace && !stale && compatible && instances == 1;
                if (!compatible || instances != 1)
                    ImGui::TextWrapped("Gizmo unavailable: mesh has a transformed, skinned or shared node. Numeric edits remain available.");

                ImGui::Spacing();
                ImGui::Separator();
                using C=ui::InspectorCategory;
                if (!modelView_.sections) modelView_.sections=(1u<<static_cast<unsigned>(C::Identity)) |
                    (1u<<static_cast<unsigned>(C::Geometry)) | (1u<<static_cast<unsigned>(C::Appearance));
                auto& sections = *modelView_.sections;
                ui::InspectorCategories categories({
                    {C::Identity,Icon::Identity,"Identity"},
                    {C::Transform,Icon::Move,"Transform"},
                    {C::Geometry,Icon::Geometry,"Geometry"},
                    {C::Appearance,Icon::Appearance,"Appearance"}
                },false,&sections);
                if (categories.section(C::Identity,"Identity")) {
                    ui::PropertyTable table("MeshIdentity");
                    table.row("Name",selected->name);
                    table.row("Vertices",selected->vertices.size());
                    table.row("Edges",selected->edges.size());
                    table.row("Faces",selected->faces.size());
                }

                const auto currentRevision =
                    workspace.modelRevision(sharedModelName_);

                ImGui::BeginDisabled(
                    !currentRevision ||
                    currentRevision->revision != revision->revision ||
                    stale);

                std::optional<GeometryTransform> transform;

                // Explicit element IDs are authoritative, not triangle indices.
                auto& elementKind = state_.studioElementKind;
                auto& elements = state_.studioElements;
                auto& extrusion = tools.extrusion;
                auto& inset = tools.inset;
                auto& split = tools.split;
                auto& color = tools.color;
                std::optional<ModelCommand> operation;
                const std::string elementSelection = "studio-elements-"+std::to_string(meshId);
                if (modelView_.mesh != meshId) {
                    // A viewport click can select both a mesh and a face in
                    // one frame. IDs are checked against this mesh below.
                    modelView_.uvZoom = 1.f;
                    modelView_.uvPan = {};
                    modelView_.mesh = meshId;
                }
                if (tools.textureMesh != meshId) {
                    tools.textureMesh=meshId;
                    uvTextureId=-1;
                    for (const auto& face:selected->faces) {
                        if (!face.material) continue;
                        const auto material=std::find_if(currentDocument.materials.begin(),currentDocument.materials.end(),
                            [&](const auto& m){return m.id==*face.material;});
                        if (material==currentDocument.materials.end() || !material->baseColorTexture) continue;
                        const auto texture=std::find_if(currentDocument.textures.begin(),currentDocument.textures.end(),
                            [&](const auto& t){return t.id==*material->baseColorTexture;});
                        if (texture!=currentDocument.textures.end())
                            if (const auto* id=std::get_if<assets::image::TextureId>(&texture->source)) {
                                uvTextureId=*id; break;
                            }
                    }
                }
                if (state_.studioElementRevision != revision->revision) {
                    elements.clear();
                    state_.studioElementRevision = revision->revision;
                }
                const int action = stale ? 0 : state_.studioGeometryAction;
                state_.studioGeometryAction = 0;
                if (appearanceWorkspace) {
                    state_.studioElementMode = true;
                    state_.studioBoxSelect=false;
                    if (elementKind != 2) { elementKind = 2; elements.clear(); }
                    ImGui::TextWrapped("Select faces in the model or UV view.");
                } else {
                    int mode = state_.studioElementMode ? elementKind + 1 : 0;
                    if (ImGui::Combo("##PickMode",&mode,"Whole mesh\0Vertices\0Edges\0Faces\0")) {
                        state_.studioElementMode = mode != 0;
                        if (mode) elementKind = mode - 1;
                        state_.studioBoxSelect = false;
                        elements.clear();
                    }
                    tools.meshTools(currentDocument,*selected,operation);
                    if (categories.section(C::Transform,"Transform")) {
                        ImGui::BeginDisabled(state_.studioElementMode && elements.empty());
                        tools.transformTools(currentDocument,*selected,transform,operation,elementSelection);
                        ImGui::EndDisabled();
                        if (state_.studioElementMode && elements.empty())
                            ImGui::TextWrapped("Select elements or switch to Whole mesh.");
                    }
                }
                // Texture assignment belongs to the current mesh, even when
                // no faces are selected or the geometry drawer is collapsed.
                ImGui::SeparatorText("Texture");
                auto chosen=uvTextureId>=0 && uvTextureId<=65535?
                    std::optional<std::uint16_t>{static_cast<std::uint16_t>(uvTextureId)}:std::nullopt;
                const auto textureCaption=[&](std::uint16_t id) {
                    const auto number="Texture #"+std::to_string(id);
                    if (const auto* node=assetnav::find(state_.rootNode,{asset::AssetKind::Texture,id})) {
                        const auto alias=assetBrowser_.alias(node->key);
                        if (!alias.empty()) return alias+" · #"+std::to_string(id);
                    }
                    for (const auto& published:workspace.publishedAssets())
                        if (const auto* texture=std::get_if<TextureTarget>(&published.identity); texture && texture->id==id)
                            return published.name+" · #"+std::to_string(id);
                    return number;
                };
                const auto caption=chosen?textureCaption(*chosen):std::string("Choose texture…");
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::BeginCombo("##faceTexture",caption.c_str())) {
                    ImGui::SetNextItemWidth(-1.f);
                    ImGui::InputTextWithHint("##textureSearch","Search name or ID",tools.textureSearch,sizeof(tools.textureSearch));
                    const auto query=AssetCatalog::normalize(tools.textureSearch);
                    std::vector<std::pair<std::uint16_t,std::string>> matches;
                    for (const auto id:projectAssets().textures.listIds()) {
                        auto label=textureCaption(id);
                        if (AssetCatalog::normalize(label).find(query)!=std::string::npos)
                            matches.emplace_back(id,std::move(label));
                    }
                    ImGui::BeginChild("##TextureChoices",ImVec2(0,240),true);
                    ImGuiListClipper clipper;
                    clipper.Begin(static_cast<int>(matches.size()),48.f+ImGui::GetStyle().ItemSpacing.y);
                    while (clipper.Step()) for (int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
                        const auto& [id,label]=matches[i];
                        ImGui::PushID(int(id));
                        const auto pos=ImGui::GetCursorScreenPos();
                        if (ImGui::Selectable("##textureChoice",chosen==id,0,ImVec2(0,48))) {
                            chosen=id; uvTextureId=id;
                            ImGui::CloseCurrentPopup();
                        }
                        auto* draw=ImGui::GetWindowDrawList();
                        draw->AddRectFilled(pos,ImVec2(pos.x+48,pos.y+48),IM_COL32(45,52,61,255),3.f);
                        if (auto* image=projectTexture(id))
                            draw->AddImage((ImTextureID)(std::intptr_t)image,pos,ImVec2(pos.x+48,pos.y+48));
                        draw->AddText(ImVec2(pos.x+56,pos.y+15),ImGui::GetColorU32(ImGuiCol_Text),label.c_str());
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",label.c_str());
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                    ImGui::EndCombo();
                }
                if (chosen) {
                    if (auto* image=projectTexture(*chosen))
                        ImGui::Image((ImTextureID)(std::intptr_t)image,ImVec2(96,96));
                    else ImGui::TextWrapped("Texture preview unavailable for #%u",unsigned(*chosen));
                } else ImGui::TextDisabled("Choose a texture above");
                std::size_t texturedFaces=0, matchingFaces=0;
                for (const auto& face:selected->faces) {
                    if (!face.material) continue;
                    const auto material=std::ranges::find(currentDocument.materials,*face.material,&graphics::model::Material::id);
                    if (material==currentDocument.materials.end() || !material->baseColorTexture) continue;
                    ++texturedFaces;
                    const auto texture=std::ranges::find(currentDocument.textures,*material->baseColorTexture,&graphics::model::Texture::id);
                    if (texture!=currentDocument.textures.end())
                        if (const auto* id=std::get_if<assets::image::TextureId>(&texture->source); id && chosen==*id)
                            ++matchingFaces;
                }
                ImGui::Text("%zu / %zu faces textured",texturedFaces,selected->faces.size());
                if (chosen) ImGui::TextDisabled("Texture #%u on %zu faces",unsigned(*chosen),matchingFaces);
                if (ImGui::TreeNode("Texture options")) {
                    ImGui::Checkbox("Keep existing tint and UVs",&tools.keepTextureAttributes);
                    ImGui::TextWrapped("By default, apply clears tint and fits missing UVs to the mesh. Existing UVs are kept.");
                    ImGui::TreePop();
                }
                const bool selectedFaces=state_.studioElementMode && elementKind==2 && !elements.empty();
                ImGui::BeginDisabled(!chosen || selected->faces.empty());
                if (ImGui::Button(selectedFaces?"Apply texture to selected faces":"Apply texture to mesh",ImVec2(-1,0))) {
                    if (!selectedFaces) {
                        elements.clear();
                        for (const auto& face:selected->faces) elements.push_back(face.id);
                    }
                    state_.studioElementMode=true;
                    elementKind=2;
                    operation=RetextureFaces{elementSelection,*chosen,!tools.keepTextureAttributes,!tools.keepTextureAttributes};
                }
                ImGui::EndDisabled();
                if (selectedFaces) {
                    ImGui::BeginDisabled(!chosen);
                    if (ImGui::Button("Apply texture to whole mesh",ImVec2(-1,0))) {
                        elements.clear();
                        for (const auto& face:selected->faces) elements.push_back(face.id);
                        operation=RetextureFaces{elementSelection,*chosen,!tools.keepTextureAttributes,!tools.keepTextureAttributes};
                    }
                    ImGui::EndDisabled();
                }
                ImGui::BeginDisabled(!texturedFaces);
                if (ImGui::Button(selectedFaces?"Remove texture from selection…":"Remove texture from mesh…",ImVec2(-1,0)))
                    ImGui::OpenPopup("ClearTexture");
                if (ImGui::BeginPopup("ClearTexture")) {
                    ImGui::TextWrapped("Remove texture and UVs from the %s?",selectedFaces?"selected faces":"whole mesh");
                    if (ImGui::Button("Remove texture and UVs")) {
                        if (!selectedFaces) {
                            elements.clear();
                            for (const auto& face:selected->faces) elements.push_back(face.id);
                        }
                        state_.studioElementMode=true;
                        elementKind=2;
                        operation=RetextureFaces{elementSelection,std::nullopt};
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
                ImGui::EndDisabled();
                const auto toolCategory=appearanceWorkspace?C::Appearance:C::Geometry;
                if (action) sections|=1u<<static_cast<unsigned>(toolCategory);
                const bool geometryOpen = categories.section(toolCategory,appearanceWorkspace?"Face appearance":"Geometry");
                if (geometryOpen && !state_.studioElementMode && ImGui::Button("Edit faces and UVs",ImVec2(-1,0))) {
                    state_.studioElementMode=true;
                    elementKind=2;
                    elements.clear();
                }
                if (geometryOpen && state_.studioElementMode) {
                    std::vector<GeometryId> ids;
                    if (elementKind == 0) for (const auto& e : selected->vertices) ids.push_back(e.id);
                    if (elementKind == 1) for (const auto& e : selected->edges) ids.push_back(e.id);
                    if (elementKind == 2) for (const auto& e : selected->faces) ids.push_back(e.id);
                    if (!elements.empty()) {
                        const std::unordered_set<GeometryId> available(ids.begin(),ids.end());
                        std::erase_if(elements,[&](auto id){return !available.contains(id);});
                    }
                    ImGui::Text("Selected: %zu / %zu",elements.size(),ids.size());
                    if (ImGui::Button(appearanceWorkspace?"All faces":"All")) elements=ids;
                    ImGui::SameLine();
                    if (ImGui::Button("Clear")) elements.clear();
                    tools.select(currentDocument,*selected,static_cast<ElementKind>(elementKind),elements);
                    if (ImGui::TreeNode("Element IDs")) {
                    if (ImGui::BeginChild("ElementSelection",ImVec2(0,100),true)) {
                        ImGuiListClipper clipper;
                        clipper.Begin(static_cast<int>(ids.size()));
                        while (clipper.Step()) for (int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
                            const auto id=ids[i];
                            const auto found=std::find(elements.begin(),elements.end(),id);
                            if (ImGui::Selectable(std::to_string(id).c_str(),found!=elements.end())) {
                                if (ImGui::GetIO().KeyShift || ImGui::GetIO().KeyCtrl) {
                                    if (found==elements.end()) elements.push_back(id);
                                    else elements.erase(found);
                                } else elements={id};
                            }
                        }
                    }
                    ImGui::EndChild();
                    ImGui::TreePop();
                    }
                    ImGui::BeginDisabled(elements.empty());
                    if (elementKind == 2) {
                        if (!appearanceWorkspace) {
                        ImGui::TextUnformatted("Extrude offset");
                        ImGui::DragFloat3("##Extrude offset",extrusion,.5f);
                        if (ImGui::Button("Extrude") || (action==1 && state_.studioElementMode && !elements.empty())) operation=ExtrudeFaces{elementSelection,{extrusion[0],extrusion[1],extrusion[2]}};
                        ImGui::TextUnformatted("Inset fraction");
                        ImGui::SliderFloat("##Inset fraction",&inset,.01f,.9f);
                        if (ImGui::Button("Inset") || (action==2 && state_.studioElementMode && !elements.empty())) operation=InsetFaces{elementSelection,inset};
                        if (ImGui::Button("Subdivide") || (action==4 && state_.studioElementMode && !elements.empty())) operation=SubdivideFaces{elementSelection};
                        if (ImGui::Button("Triangulate")) operation=TriangulateFaces{elementSelection};
                        if (ImGui::Button("Flip normals")) operation=FlipFaceNormals{elementSelection};
                        }
                        ImGui::TextUnformatted("Face color");
                        ImGui::ColorEdit3("##Face color",color);
                        const auto swatch = nativeColorSwatch(color);
                        const bool textured = [&] {
                            if (elements.empty() || currentDocument.textures.empty()) return false;
                            std::unordered_set<GeometryId> textures;
                            for (const auto& material : currentDocument.materials)
                                if (material.baseColorTexture) textures.insert(material.id);
                            const std::unordered_set<GeometryId> selectedFaces(elements.begin(),elements.end());
                            return std::ranges::any_of(selected->faces,[&](const auto& face) {
                                return face.material && textures.contains(*face.material) && selectedFaces.contains(face.id);
                            });
                        }();
                        ImGui::BeginDisabled(textured);
                        if (ImGui::Button("Recolor")) operation=RecolorFaces{elementSelection,swatch};
                        ImGui::EndDisabled();
                        if (textured) ImGui::TextWrapped("Remove the texture before applying a face color.");
                        if (!appearanceWorkspace) {
                        if (ImGui::Button("Recalculate normals")) operation=RecalculateFaceNormals{elementSelection};
                        auto& bevelDepth=tools.bevelDepth;
                        ImGui::TextUnformatted("Bevel depth");
                        ImGui::DragFloat("##Bevel depth",&bevelDepth,.1f);
                        if (ImGui::Button("Bevel") || (action==3 && state_.studioElementMode && !elements.empty())) operation=BevelFaces{elementSelection,inset,bevelDepth};
                        if (ImGui::Button("Separate faces")) operation=SeparateModelFaces{elementSelection,selected->name+" part "+std::to_string(revision->revision)};
                        if (ImGui::Button("Delete faces") || (action==5 && state_.studioElementMode && !elements.empty())) operation=DeleteFaces{elementSelection};
                        }

                        // UV inspection / selection must work with zero
                        // selected faces. Only mutation buttons are disabled.
                        ImGui::EndDisabled();
                        auto& uvAxis=tools.uvAxis;
                        auto& uvUnits=tools.uvUnits;
                        auto& uvAngle=tools.uvAngle;
                        auto& uvOffset=tools.uvOffset;
                        auto& uvScale=tools.uvScale;
                        if (appearanceWorkspace) ImGui::SetNextItemOpen(true,ImGuiCond_Once);
                        if (ImGui::CollapsingHeader("UV mapping")) {
                            {
                                auto& zoom = modelView_.uvZoom;
                                auto& pan = modelView_.uvPan;
                                static ImVec2 delta(0,0);
                                static int uvTool=3;
                                static std::string dragDocument;
                                static std::uint64_t dragRevision=0;
                                static std::vector<GeometryId> dragFaces;
                                static float amount=0.f;
                                static bool dragging=false;
                                // One inspector child owns every control and canvas.
                                // Do not end and reopen it inside an active table row.
                                static std::string uvDocument;
                                static GeometryId uvMesh{};
                                if (uvDocument!=sharedModelName_ || uvMesh!=meshId) {
                                    uvDocument=sharedModelName_; uvMesh=meshId;
                                    dragging=false; uvTool=3;
                                }
                                ImGui::Combo("##UVTool",&uvTool,"Move\0Rotate\0Scale\0Select\0");
                                if (ImGui::SmallButton("Reset UV view")) { zoom=1.f; pan=ImVec2(0,0); }
                                const float width=std::max(32.f,ImGui::GetContentRegionAvail().x);
                                const float height=std::clamp(width,180.f,420.f);
                                const auto origin=ImGui::GetCursorScreenPos();
                                ImGui::InvisibleButton("UVCanvas",ImVec2(width,height));
                                ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
                                const bool hovered=ImGui::IsItemHovered();
                                const bool active=ImGui::IsItemActive();
                                if (ImGui::BeginDragDropTarget()) {
                                    if (const auto* payload=ImGui::AcceptDragDropPayload("ELD_NATIVE_TEXTURE")) {
                                        if (payload->DataSize==sizeof(std::uint16_t)) {
                                            const auto id=*static_cast<const std::uint16_t*>(payload->Data);
                                            uvTextureId=id;
                                            modelForgeStatus_="Texture preview selected. Choose Apply to assign it.";
                                        }
                                    }
                                    ImGui::EndDragDropTarget();
                                }
                                const auto& io=ImGui::GetIO();
                                const float base=std::min(width,height)*.8f;
                                if (hovered && !active && io.MouseWheel!=0.f) {
                                    const float next=std::clamp(zoom*(io.MouseWheel>0?1.2f:1.f/1.2f),.2f,12.f);
                                    const float ratio=next/zoom;
                                    pan.x=(pan.x+origin.x+width*.5f-io.MousePos.x)*ratio-origin.x-width*.5f+io.MousePos.x;
                                    pan.y=(pan.y+origin.y+height*.5f-io.MousePos.y)*ratio-origin.y-height*.5f+io.MousePos.y;
                                    zoom=next;
                                }
                                if (hovered && !active && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                                    pan.x+=io.MouseDelta.x; pan.y+=io.MouseDelta.y;
                                }
                                const float side=base*zoom;
                                const ImVec2 zero(origin.x+width*.5f+pan.x-side*.5f,origin.y+height*.5f+pan.y-side*.5f);
                                const ImVec2 end(origin.x+width,origin.y+height);
                                std::optional<GeometryId> hoveredFace;
                                if (uvTool==3 && hovered) {
                                    const float u=(io.MousePos.x-zero.x)/side;
                                    const float v=(io.MousePos.y-zero.y)/side;
                                    for (const auto& face:selected->faces) {
                                        if (face.corners.size()<3) continue;
                                        bool inside=false, valid=true;
                                        for (std::size_t i=0,j=face.corners.size()-1;i<face.corners.size();j=i++) {
                                            const auto& a=face.corners[i].uv;
                                            const auto& b=face.corners[j].uv;
                                            if (!a || !b) { valid=false; break; }
                                            if ((a->y>v)!=(b->y>v) && u<(b->x-a->x)*(v-a->y)/(b->y-a->y)+a->x) inside=!inside;
                                        }
                                        if (valid && inside) hoveredFace=face.id;
                                    }
                                }
                                const bool activated=ImGui::IsItemActivated();
                                if (activated && uvTool==3) {
                                    if (!io.KeyShift && !io.KeyCtrl) elements.clear();
                                    if (hoveredFace) {
                                        const auto found=std::find(elements.begin(),elements.end(),*hoveredFace);
                                        if (found==elements.end()) elements.push_back(*hoveredFace);
                                        else if (io.KeyCtrl) elements.erase(found);
                                    }
                                }
                                const std::unordered_set<GeometryId> selectedIds(elements.begin(),elements.end());
                                if (activated) {
                                    delta=ImVec2(0,0); amount=0.f;
                                    dragDocument=sharedModelName_; dragRevision=revision->revision; dragFaces=elements;
                                    const bool mapped=std::all_of(selected->faces.begin(),selected->faces.end(),[&](const auto& face){
                                        if (!selectedIds.contains(face.id)) return true;
                                        return std::all_of(face.corners.begin(),face.corners.end(),[](const auto& corner){return corner.uv.has_value();});
                                    });
                                    dragging=uvTool!=3 && !elements.empty() && mapped;
                                    if (uvTool!=3 && !elements.empty() && !mapped)
                                        modelForgeStatus_="Selected faces need a texture or UV projection before transforming UVs";
                                }
                                if (dragDocument!=sharedModelName_ || dragRevision!=revision->revision || dragFaces!=elements || ImGui::IsKeyPressed(ImGuiKey_Escape)) dragging=false;
                                if (active && dragging && !activated) {
                                    delta.x+=io.MouseDelta.x/side; delta.y+=io.MouseDelta.y/side;
                                    amount+=io.MouseDelta.x;
                                }
                                auto* draw=ImGui::GetWindowDrawList();
                                draw->PushClipRect(origin,end,true);
                                draw->AddRectFilled(origin,end,IM_COL32(28,32,38,255));
                                if (uvTextureId>=0 && uvTextureId<=65535)
                                    if (auto* image=projectTexture(static_cast<std::uint16_t>(uvTextureId))) {
                                        const int x0=static_cast<int>(std::floor((origin.x-zero.x)/side));
                                        const int y0=static_cast<int>(std::floor((origin.y-zero.y)/side));
                                        for (int y=y0;y<y0+std::min(32,2+static_cast<int>(height/side));++y)
                                            for (int x=x0;x<x0+std::min(32,2+static_cast<int>(width/side));++x) {
                                                const ImVec2 a(zero.x+x*side,zero.y+y*side);
                                                draw->AddImage((ImTextureID)(std::intptr_t)image,a,ImVec2(a.x+side,a.y+side));
                                            }
                                    }
                                draw->AddRect(zero,ImVec2(zero.x+side,zero.y+side),IM_COL32(255,255,255,180),0.f,1.f,ImDrawFlags_None);
                                for (const auto& face:selected->faces) {
                                    const bool marked=selectedIds.contains(face.id);
                                    const bool highlight=face.id==hoveredFace && state_.viewerHighlightEnabled;
                                    for (std::size_t i=0;i<face.corners.size();++i) {
                                        const auto& a=face.corners[i].uv;
                                        const auto& b=face.corners[(i+1)%face.corners.size()].uv;
                                        if (!a || !b) continue;
                                        const auto project=[&](const auto& uv) {
                                            float x=uv.x,y=uv.y;
                                            if (marked && active && dragging) {
                                                if (uvTool==0) { x+=delta.x; y+=delta.y; }
                                                if (uvTool==1) {
                                                    const float angle=amount*0.017453292519943295f;
                                                    const float nx=x*std::cos(angle)-y*std::sin(angle);
                                                    y=x*std::sin(angle)+y*std::cos(angle); x=nx;
                                                }
                                                if (uvTool==2) {
                                                    const float factor=std::exp(std::clamp(amount*.01f,-4.f,4.f));
                                                    x*=factor; y*=factor;
                                                }
                                            }
                                            return ImVec2(zero.x+x*side,zero.y+y*side);
                                        };
                                        const auto from=project(*a),to=project(*b);
                                        const auto color=highlight ? IM_COL32(255,200,90,255) :
                                            marked ? IM_COL32(80,240,200,255) : IM_COL32(210,210,210,150);
                                        draw->AddLine(from,to,color,highlight?3.f:marked?2.f:1.f);
                                        if (marked) draw->AddCircleFilled(from,2.5f,IM_COL32(80,240,200,255));
                                    }
                                }
                                draw->PopClipRect();
                                if (ImGui::IsItemDeactivated()) {
                                    if (dragging && (uvTool==0 ? delta.x!=0 || delta.y!=0 : amount!=0)) {
                                        const float factor=std::exp(std::clamp(amount*.01f,-4.f,4.f));
                                        if (uvTool==0) operation=TransformFaceUvs{elementSelection,{delta.x,delta.y},{1,1},0};
                                        if (uvTool==1) operation=TransformFaceUvs{elementSelection,{0,0},{1,1},amount};
                                        if (uvTool==2) operation=TransformFaceUvs{elementSelection,{0,0},{factor,factor},0};
                                    }
                                    dragging=false;
                                }
                                if (hoveredFace && state_.viewerHighlightEnabled)
                                    ImGui::SetTooltip("Face #%u",unsigned(*hoveredFace));
                                ImGui::TextWrapped("Wheel zoom · Middle drag to pan");
                                ImGui::TextWrapped("Shift adds faces · Ctrl toggles · Esc cancels a drag");
                            }
                            ImGui::BeginDisabled(elements.empty());
                            ImGui::TextWrapped("Project and Unwrap replace the selected UVs. Native 317 encodes textured UVs through a projection.");
                            ImGui::TextUnformatted("Island padding");
                            ImGui::SliderFloat("##Padding",&tools.uvPadding,0.f,.49f);
                            if (ImGui::Button("Unwrap UVs")) operation=UnwrapFaceUvs{elementSelection,tools.uvPadding};
                            ImGui::TextUnformatted("Projection axis");
                            ImGui::Combo("##Projection axis",&uvAxis,"X\0Y\0Z\0");
                            ImGui::TextUnformatted("Units per tile");
                            ImGui::DragFloat("##Units per tile",&uvUnits,.5f,.01f,10000.f);
                            ImGui::Checkbox("Fit U to selection",&tools.fitU);
                            if (tools.fitU) ImGui::TextDisabled("V repeats at the chosen scale.");
                            if (ImGui::Button("Project UVs")) operation=ProjectFaceUvs{elementSelection,static_cast<std::uint8_t>(uvAxis),uvUnits,tools.fitU};
                            ImGui::TextUnformatted("UV offset");
                            ImGui::DragFloat2("##UV offset",uvOffset,.01f);
                            ImGui::TextUnformatted("UV scale");
                            ImGui::DragFloat2("##UV scale",uvScale,.01f);
                            ImGui::TextUnformatted("UV rotation");
                            ImGui::DragFloat("##UV rotation",&uvAngle,1.f);
                            if (ImGui::Button("Transform UVs")) operation=TransformFaceUvs{elementSelection,{uvOffset[0],uvOffset[1]},{uvScale[0],uvScale[1]},uvAngle};
                            ImGui::EndDisabled();
                        }
                        if (ImGui::CollapsingHeader("Color materials")) {
                            ImGui::BeginDisabled(elements.empty());
                            if (textured) ImGui::TextWrapped("Assigning a plain material removes the texture and its native projection. Editable UVs stay in the draft.");
                            for (const auto& material : currentDocument.materials) {
                                ImGui::PushID(static_cast<int>(material.id));
                                const auto& c=material.color;
                                ImGui::ColorButton("##MaterialSwatch",ImVec4(c.x,c.y,c.z,static_cast<float>(material.opacity)),ImGuiColorEditFlags_NoTooltip,ImVec2(22,22));
                                ImGui::SameLine();
                                if (ImGui::Button(material.name.c_str())) operation=AssignModelMaterial{elementSelection,NamedGeometry{material.id}};
                                ImGui::PopID();
                            }
                            ImGui::EndDisabled();
                            if (ImGui::TreeNode("New material")) {
                                auto& materialName=tools.materialName;
                                auto& materialColor=tools.materialColor;
                                auto& opacity=tools.opacity;
                                ImGui::InputTextWithHint("##MaterialName","Name",materialName,sizeof(materialName));
                                ImGui::ColorEdit3("##MaterialColor",materialColor);
                                const auto nativeMaterial = nativeColorSwatch(materialColor);
                                ImGui::TextUnformatted("Opacity");
                                ImGui::SliderFloat("##Opacity",&opacity,0.f,1.f);
                                if (ImGui::Button("Create material") && materialName[0])
                                    operation=CreateModelMaterial{materialName,nativeMaterial,std::round(opacity*255.f)/255.f};
                                ImGui::TreePop();
                            }
                        }
                    } else if (elementKind == 1) {
                        ImGui::TextUnformatted("Split fraction");
                        ImGui::SliderFloat("##Split fraction",&split,.01f,.99f);
                        if (ImGui::Button("Split edges") || (action==6 && state_.studioElementMode && !elements.empty())) operation=SplitEdges{elementSelection,split};
                        ImGui::BeginDisabled(elements.size()!=1);
                        if (ImGui::Button("Dissolve edge") || (action==7 && elements.size()==1)) operation=DissolveEdge{elementSelection};
                        if (ImGui::Button("Loop cut")) operation=LoopCut{elementSelection};
                        tools.edgeTools(*selected,elements,operation,elementSelection);
                        ImGui::EndDisabled();
                        if (elements.size()!=1) ImGui::TextWrapped("Select one edge to dissolve, cut or collapse.");
                        ImGui::EndDisabled();
                    } else {
                        tools.vertexTools(*selected,elements,operation,elementSelection);
                        ImGui::EndDisabled();
                    }
                }
                ImGui::EndDisabled();
                if (stale) { operation.reset(); transform.reset(); }
                if (operation && !transform) {
                    if (const auto* texture=std::get_if<RetextureFaces>(&*operation);
                        texture && texture->texture &&
                        !eld::assets::image::TextureStore(workspace.projectCache()).contains(*texture->texture)) {
                        throw std::runtime_error("Selected texture does not exist in the project cache");
                    }
                    CommandSequence sequence{ModelTarget{NewModel{}},{}};
                    const bool usesSelection = std::visit([](const auto& command) {
                        return requires { command.selection; };
                    },*operation);
                    if (usesSelection) {
                        const bool whole = !state_.studioElementMode && std::holds_alternative<DeformGeometry>(*operation);
                        if (!whole && elements.empty()) {
                            modelForgeStatus_="Choose elements before applying this tool.";
                            return;
                        }
                        const auto kind = whole ? ElementKind::Vertex : static_cast<ElementKind>(elementKind);
                        const GeometryQuery query = whole ? GeometryQuery{AllGeometry{}} : GeometryQuery{GeometryIds{elements}};
                        sequence.commands.emplace_back(ModelCommand{SelectGeometry{elementSelection,meshId,kind,query}});
                    }
                    sequence.commands.emplace_back(*operation);
                    const auto encoded = Json::parse(CommandWriter{}.write(sequence));
                    send("apply",{{"commands",encoded.at("commands")}});
                    // Surviving geometry IDs stay selected. If a topology command
                    // removed a selected element the next frame filters it out.
                    if (const auto updated=workspace.modelRevision(sharedModelName_))
                        state_.studioElementRevision=updated->revision;
                }

                if (transform && (!state_.studioElementMode || !state_.studioElements.empty())) {
                    GeometryQuery transformQuery=AllGeometry{};
                    auto transformKind=ElementKind::Vertex;
                    if (state_.studioElementMode) {
                        transformQuery=GeometryIds{state_.studioElements};
                        transformKind=state_.studioElementKind==0 ? ElementKind::Vertex : state_.studioElementKind==1 ? ElementKind::Edge : ElementKind::Face;
                    }
                    const std::string selection =
                        "studio-transform-"+std::to_string(meshId);

                    const auto sequence = CommandSequence{
                        ModelTarget{NewModel{}},
                        {
                            ModelCommand{SelectGeometry{
                                selection,
                                NamedGeometry{meshId},
                                transformKind,
                                transformQuery}},
                            ModelCommand{TransformGeometry{
                                selection,*transform}}
                        }
                    };

                    const auto encoded = Json::parse(
                        CommandWriter{}.write(sequence));

                    send("apply",{
                        {"commands",encoded.at("commands")}
                    });

                    if (const auto updated=workspace.modelRevision(sharedModelName_))
                        state_.studioElementRevision=updated->revision;
                    tools.clearTransform();
                }
            } else {
                selectedMesh.reset();
                ImGui::TextDisabled("Select a mesh to edit.");
            }

            }
            const auto latest = workspace.modelRevision(sharedModelName_);
            if (latest && (!state_.activeRenderModel ||
                    state_.selection.key != "forge/shared-model/"+sharedModelName_ ||
                    sharedModelPreviewRevision_ != latest->previewRevision)) {
                frame = sharedModelPreviewRevision_ == UINT64_MAX &&
                    (!state_.activeRenderModel || state_.selection.key != "forge/shared-model/"+sharedModelName_);
                preview = workspace.modelPreview(sharedModelName_);
                sharedModelPreviewRevision_ = latest->previewRevision;
            }
        });
        // A missed nonblocking read is transient, not a failed transaction.
        // Preserve the last meaningful status rather than overwriting it every frame.
        (void)accessed;
        if (preview) {
            modelAnimationPreview_.reset();
            const auto key="forge/shared-model/"+sharedModelName_;
            if (state_.selection.key!=key) {
                state_.selection = {.type=CacheTreeNodeType::Model,.label=sharedModelName_,.key=key};
                lastSelectedKey_ = key;
                handleSelectionChanged();
            }
            state_.activeModel.reset();
            state_.activePose.reset();
            state_.activeRenderModel = std::move(preview);
            state_.modelTransform = {};
            if (frame && state_.activeRenderModel->bounds && !explorerDocumentViews_.contains(key)) {
                viewer::focusAsset(state_);
            }
        }
        if (nextAnimation) {
            auto object=nextAnimation->object();
            state_.activeRenderModel=std::move(object.model);
            state_.activePose=std::move(object.pose);
            modelAnimationPreview_=std::move(nextAnimation);
        }
    } catch (const std::exception& error) {
        modelForgeStatus_ = error.what();
    }
    if (!docked && !modelForgeStatus_.empty()) ImGui::TextWrapped("%s",modelForgeStatus_.c_str());
    if (docked) {
        ImGui::PopItemWidth();
        ImGui::EndChild();
        if (!inspectorPanel) {
            ImGui::TableSetColumnIndex(inspectorColumn);
            ImGui::TextDisabled("Select a document.");
        }
        ImGui::TableSetColumnIndex(1);
        if (sharedModelName_.empty() || !state_.activeRenderModel ||
            state_.selection.key != "forge/shared-model/"+sharedModelName_) {
            ImGui::Spacing();
            state_.viewportWidth=state_.viewportHeight=0;
            ImGui::SeparatorText("Model document");
            ImGui::TextWrapped("Create a model or open a draft.");
            ImGui::TextDisabled("Opening a draft preserves its current owner.");
        } else {
            const bool animationTools=studio_.workspace==eld::studio::Workspace::Animation;
            state_.studioGeometryTools=!animationTools && !appearanceWorkspace && !modelBinary && modelEditable;
            if (animationTools) {
                state_.studioElementMode=false;
                state_.studioBoxSelect=false;
                state_.studioMoveAllowed=false;
            }
            const auto size=ImGui::GetContentRegionAvail();
            // Until authoritative gizmos exist, do not expose local transforms.
            const bool gizmo = state_.showViewportGizmo;
            state_.showViewportGizmo = false;
            viewportPanel_.render(state_, size.x, std::max(1.f,panelHeight),
                                  midiPlayer_, []() {});
            state_.showViewportGizmo = gizmo;
            if (modelEditable && !appearanceWorkspace && !animationTools && state_.studioElementMode && !state_.studioElements.empty()) {
                if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
                    ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).x==0.f && ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).y==0.f) ImGui::OpenPopup("ViewportGeometryContext");
                if (ImGui::BeginPopup("ViewportGeometryContext")) {
                    const auto item=[&](const char* label,int id){if(ImGui::MenuItem(label)) state_.studioGeometryAction=id;};
                    if (state_.studioElementKind==2) { item("Extrude",1); item("Inset",2); item("Bevel",3); item("Subdivide",4); item("Delete faces",5); }
                    else if (state_.studioElementKind==1) { item("Split edges",6); item("Dissolve edges",7); }
                    else ImGui::TextDisabled("W / E / R: transform vertices");
                    ImGui::EndPopup();
                }
            }
        }
        ImGui::EndTable();
        ImGui::InvisibleButton("##DockResize",ImVec2(-1,6));
        if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        if (libraryOpen && ImGui::IsItemActive()) libraryHeight=std::clamp(libraryHeight-ImGui::GetIO().MouseDelta.y,65.f,350.f);
        ImGui::Separator();
        if (iconButton("ToggleBottomDock",Icon::Dock,animationWorkspace?"Toggle timeline":"Toggle asset library",ImVec2(30,24),libraryOpen)) libraryOpen=!libraryOpen;
        ImGui::SameLine(); ImGui::TextUnformatted(animationWorkspace?"Timeline":"Asset library");
        if (libraryOpen && animationWorkspace) {

            ImGui::BeginChild("##TimelineDock",ImVec2(0,std::max(45.f,std::min(libraryHeight,ImGui::GetContentRegionAvail().y-ImGui::GetFrameHeightWithSpacing()*2))),true);
            if (timelineRows.empty()) ImGui::TextDisabled("Select a clip with animation tracks.");
            for (const auto& row:timelineRows) {
                ImGui::TextUnformatted(row.label.c_str());
                ImGui::SameLine(220.f);
                const auto pos=ImGui::GetCursorScreenPos();
                const float width=std::max(1.f,ImGui::GetContentRegionAvail().x);
                ImGui::Dummy(ImVec2(width,22));
                auto* draw=ImGui::GetWindowDrawList();
                draw->AddRectFilled(pos,ImVec2(pos.x+width,pos.y+22),IM_COL32(40,45,52,255));
                if (timelineDuration>0) {
                    for (double key:row.keys) draw->AddCircleFilled(ImVec2(pos.x+width*static_cast<float>(std::clamp(key/timelineDuration,0.,1.)),pos.y+11),3.f,IM_COL32(80,220,190,255));
                    if (modelAnimationPreview_) {
                        const float x=pos.x+width*static_cast<float>(std::clamp(modelAnimationPreview_->player.sampleMilliseconds()/1000./timelineDuration,0.,1.));
                        draw->AddLine(ImVec2(x,pos.y),ImVec2(x,pos.y+22),IM_COL32(240,190,90,255));
                    }
                }
            }
            ImGui::EndChild();
        } else if (libraryOpen) {

            static char search[64]="";
            ImGui::SameLine(); ImGui::SetNextItemWidth(120.f);
            if (ImGui::Combo("##LibraryFamily",&family,"Models\0Textures\0")) page=0;
            ImGui::SameLine(); ImGui::SetNextItemWidth(150.f);
            if (ImGui::InputTextWithHint("##LibrarySearch","Filter native ID",search,sizeof(search))) page=0;
            std::vector<std::uint16_t> ids;
            const auto collect=[&](const auto& source) {
                for (const auto id:source) if (std::to_string(id).find(search)!=std::string::npos) ids.push_back(id);
            };
            if (family==0) collect(projectAssets().models.listIds()); else collect(projectAssets().textures.listIds());
            constexpr int perPage=24;
            const int pages=std::max(1,static_cast<int>((ids.size()+perPage-1)/perPage));
            page=std::clamp(page,0,pages-1);
            ImGui::SameLine(); if (ImGui::SmallButton("<") && page>0) --page;
            ImGui::SameLine(); ImGui::Text("%d/%d",page+1,pages);
            ImGui::SameLine(); if (ImGui::SmallButton(">") && page+1<pages) ++page;
            const float h=std::max(45.f,std::min(libraryHeight,ImGui::GetContentRegionAvail().y-ImGui::GetFrameHeightWithSpacing()*2));
            ImGui::BeginChild("##StudioAssetLibrary",ImVec2(0,h),true);
            const int columns=std::max(1,static_cast<int>(ImGui::GetContentRegionAvail().x/72.f));
            for (int i=page*perPage;i<std::min(static_cast<int>(ids.size()),(page+1)*perPage);++i) {
                const auto id=ids[i]; ImGui::PushID(i);
                if ((i-page*perPage)%columns) ImGui::SameLine();
                ImGui::BeginGroup();
                const auto pos=ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##Asset",ImVec2(60,48));
                const bool hovered=ImGui::IsItemHovered();
                if (family==1 && ImGui::BeginDragDropSource()) {
                    ImGui::SetDragDropPayload("ELD_NATIVE_TEXTURE",&id,sizeof(id));
                    ImGui::Text("Texture #%u",unsigned(id));
                    ImGui::EndDragDropSource();
                }
                auto* draw=ImGui::GetWindowDrawList();
                draw->AddRectFilled(pos,ImVec2(pos.x+60,pos.y+48),IM_COL32(45,52,61,255),3.f);
                using K=eld::asset::AssetKind;
                if (auto* image=assetThumbnail({family==0?K::Model:K::Texture,id}))
                    draw->AddImage((ImTextureID)(std::intptr_t)image,pos,ImVec2(pos.x+60,pos.y+48));
                if (family==1 && uvTextureId==id) draw->AddRect(pos,ImVec2(pos.x+60,pos.y+48),IM_COL32(80,220,190,255),0.f,2.f,ImDrawFlags_None);
                if (hovered) {
                    ImGui::SetTooltip(family==0?"Double-click to open editable model #%u":"Native texture #%u",unsigned(id));
                    if (family==0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) requestedModel=id;
                    if (family==1 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) uvTextureId=id;
                }
                ImGui::Text("#%u",unsigned(id)); ImGui::EndGroup(); ImGui::PopID();
            }
            ImGui::EndChild();
        }
        ImGui::Separator();
        ImGui::TextWrapped("%s",modelForgeStatus_.empty() ? "Ready" : modelForgeStatus_.c_str());
        if (ImGui::IsItemHovered() && !modelForgeStatus_.empty())
            ImGui::SetTooltip("%s",modelForgeStatus_.c_str());
    }
}

void CacheExplorer::renderModelForge() {
    using namespace eld::forge;
    if (!modelForgeOpen_) {
        return;
    }
    if (!ImGui::Begin("Model Forge", &modelForgeOpen_)) {
        ImGui::End();
        return;
    }

    if (authoringHost_) {
        renderSharedModelForge();
        ImGui::End();
        return;
    }

    const auto perform = [&](auto&& action) {
        try {
            action();
        } catch (const std::exception& error) {
            modelForgeStatus_ = error.what();
        }
    };
    if (ImGui::Button("New model")) perform([&] {
        modelSession_ = std::make_unique<ModelSession>(assets_.cache(), NewModel{});
        modelForgeStatus_ = "Empty draft opened";
    });
    ImGui::SameLine();
    if (ImGui::Button("Open selected model")) perform([&] {
        const auto& selected = state_.selection;
        if (selected.type != CacheTreeNodeType::Model || selected.fileId < 0 ||
            selected.fileId > std::numeric_limits<assets::model::ModelId>::max()) {
            throw ForgeError(ErrorKind::Target, "Select a native model in the cache explorer");
        }
        modelSession_ = std::make_unique<ModelSession>(assets_.cache(), StoredModel{static_cast<assets::model::ModelId>(selected.fileId)});
        modelForgeStatus_ = "Model draft opened";
    });
    ImGui::InputText("Recipe file", modelRecipePath_.data(), modelRecipePath_.size());
    if (ImGui::Button("Open and apply recipe")) perform([&] {
        const auto recipe = CommandReader{}.load(modelRecipePath_.data());
        const auto* target = std::get_if<ModelTarget>(&recipe.target);
        if (!target) {
            throw ForgeError(ErrorKind::Target, "Open this recipe in Image Forge");
        }
        auto session = std::make_unique<ModelSession>(assets_.cache(), *target);
        CommandExecutor{}.execute(*session, recipe);
        modelSession_ = std::move(session);
        modelForgeStatus_ = "Recipe applied to draft";
    });

    if (modelSession_) {
        auto& session = *modelSession_;
        const auto& document = session.draft().document;
        ImGui::Text("%zu meshes, %zu materials", document.meshes.size(), document.materials.size());
        if (ImGui::Button("Add cube")) perform([&] {
            session.execute(AddPrimitive{PrimitiveKind::Cube, "Cube " + std::to_string(document.meshes.size() + 1)});
            modelForgeStatus_ = "Cube added";
        });
        ImGui::SameLine();
        if (ImGui::Button("Undo")) session.undo();
        ImGui::SameLine();
        if (ImGui::Button("Redo")) session.redo();
        ImGui::SameLine();
        if (ImGui::Button("Rollback draft")) session.rollback();

        ImGui::Checkbox("Quantize native colours and opacity", &modelQuantize_);
        const graphics::ModelCompileOptions options{
            .quantizeColor = modelQuantize_, .quantizeAlpha = modelQuantize_, .textures = {}
        };
        const auto show = [&](ModelPreviewKind kind) {
            auto preview = session.preview(kind, options);
            state_.selection = {.type = CacheTreeNodeType::Model, .label = "Model draft", .key = "forge/model-draft"};
            lastSelectedKey_ = state_.selection.key;
            handleSelectionChanged();
            state_.activeRenderModel = std::move(preview);
            state_.modelTransform = {};
            if (const auto& bounds = state_.activeRenderModel->bounds; bounds) {
                state_.viewportCameraPivot = (bounds->minimum + bounds->maximum) * 0.5f;
                state_.viewportCameraDistance = std::max(8.0f, (bounds->maximum - bounds->minimum).length() * 2);
            }
            modelForgeStatus_ = "Preview updated";
        };
        if (ImGui::Button("Show editable preview")) perform([&] { show(ModelPreviewKind::Editable); });
        ImGui::SameLine();
        if (ImGui::Button("Show compiled preview")) perform([&] { show(ModelPreviewKind::Compiled); });
        if (!document.animations.empty()) {
            modelAnimationClip_ = std::min(modelAnimationClip_, document.animations.size() - 1);
            if (ImGui::BeginCombo("Animation clip", document.animations[modelAnimationClip_].name.c_str())) {
                for (std::size_t index = 0; index < document.animations.size(); ++index) {
                    ImGui::PushID(static_cast<int>(index));
                    const auto& clip = document.animations[index];
                    const auto label = clip.name.empty() ? std::to_string(clip.id) : clip.name;
                    if (ImGui::Selectable(label.c_str(), index == modelAnimationClip_)) {
                        modelAnimationClip_ = index;
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (ImGui::Button("Play animation preview")) perform([&] {
                auto preview = session.previewAnimation(document.animations[modelAnimationClip_].id);
                auto object = preview.object();
                state_.selection = {.type = CacheTreeNodeType::Model, .label = "Animation preview",
                                    .key = "forge/animation-preview"};
                lastSelectedKey_ = state_.selection.key;
                handleSelectionChanged();
                state_.activeRenderModel = std::move(object.model);
                state_.activePose = std::move(object.pose);
                state_.modelTransform = {};
                if (const auto& bounds = state_.activePose->bounds()) {
                    state_.viewportCameraPivot = (bounds->minimum + bounds->maximum) * 0.5f;
                    state_.viewportCameraDistance = std::max(8.0f, (bounds->maximum - bounds->minimum).length() * 2);
                }
                modelAnimationPreview_ = std::move(preview);
                modelForgeStatus_ = "Animation preview running";
            });
        }
        if (modelAnimationPreview_) {
            auto& preview = *modelAnimationPreview_;
            if (ImGui::Button(preview.player.isPlaying() ? "Pause clip" : "Resume clip")) {
                preview.player.setPlaying(!preview.player.isPlaying());
            }
            double time = preview.player.sampleMilliseconds();
            const double first = 0;
            const double last = preview.player.animation()->durationMilliseconds();
            if (last > first && ImGui::SliderScalar("Time (ms)", ImGuiDataType_Double, &time, &first, &last, "%.1f")) {
                perform([&] {
                    preview.player.pause();
                    preview.player.seekMilliseconds(time);
                    state_.activePose = preview.object().pose;
                });
            }
        }
        if (ImGui::Button("Validate")) perform([&] {
            const auto validation = session.validate(options);
            modelForgeStatus_ = validation.valid() ? "Draft is representable" : validation.errors.front().message;
        });
    }
    if (!modelForgeStatus_.empty()) {
        ImGui::TextWrapped("%s", modelForgeStatus_.c_str());
    }
    ImGui::End();
}

}
