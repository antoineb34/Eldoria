#include <cmath>
#include "explorer/CacheExplorer.h"
#include "viewport/ViewerCamera.h"
#include "ui/IconButton.h"
#include "ui/PropertyTable.h"
#include "ui/NativeIdPicker.h"
#include "assets/model/ModelEncoder.h"
#include "ui/InspectorCategories.h"

#include <algorithm>
#include <limits>

#include <imgui.h>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "live/LiveWorkspace.h"
#include <nlohmann/json.hpp>
#include "render/scene/Pose.h"

namespace eld::elforge {

void CacheExplorer::renderSharedDraftMenu() {
    if (!authoringHost_) return;
    try {
        discoverSharedStudioAssets();
        if (!authoringHost_->tryAccess([&](auto& workspace) {
            const auto status=workspace.status();
            if (ImGui::BeginMenu("Models")) {
                for (const auto& [name,summary]:status.at("drafts").items()) {
                    const auto revision=workspace.modelRevision(name);
                    if (!revision || !revision->shared) continue;
                    if (ImGui::MenuItem((name+(summary.value("delivered",false)?" (committed)":"")).c_str())) {
                        studioNewModelRequested_=false;
                        studioRequestedPrimitive_.reset();
                        studioRequestedNativeModel_.reset();
                        studioRequestedModelDraft_=name;
                        studio_.activate(eld::studio::Workspace::Modeling);
                    }
                }
                ImGui::EndMenu();
            }
        })) ImGui::TextDisabled("Forge busy");
        if (ImGui::BeginMenu("Asset definitions")) {
            for (const auto& selection:studioCreatedAssets_) {
                if (ImGui::MenuItem((selection.label+"###"+selection.key).c_str()))
                    state_.selection=selection;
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
    static std::string animationDocument;
    static std::optional<GeometryId> clipId;
    static std::uint64_t animationRevision = UINT64_MAX;
    std::optional<ModelAnimationPreview> nextAnimation;
    if (!animationWorkspace && modelAnimationPreview_) {
        modelAnimationPreview_.reset();
        state_.activePose.reset();
        sharedModelPreviewRevision_ = UINT64_MAX;
    }
    const bool appearanceWorkspace = studio_.workspace == eld::studio::Workspace::Materials;
    static std::string selectedDocument;
    auto& selectedMesh = state_.studioSelectedMesh;
    state_.studioMoveAllowed = false;
    state_.studioDragPreview.reset();

    static float translation[3] = {0,0,0};
    static float rotation[3] = {0,0,0};
    static float scale[3] = {1,1,1};

    static std::optional<assets::model::ModelId> requestedModel;
    static bool dockOpen[3]={false,false,true};
    static float dockHeight[3]={110.f,110.f,150.f};
    static int uvTextureId=-1;
    static int family=0;
    static int page=0;
    static int previousLibraryWorkspace=-1;
    const int libraryWorkspace=appearanceWorkspace?1:animationWorkspace?2:0;
    if (previousLibraryWorkspace!=libraryWorkspace) { family=appearanceWorkspace?1:0; page=0; previousLibraryWorkspace=libraryWorkspace; }
    static bool modelBinaryRequested=false;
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
                    const auto cache=workspace.projectCache();
                    const eld::assets::image::TextureStore store(cache);
                    eld::graphics::TextureLibrary library(store);
                    pixels=library.find(id);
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
                // Existing drafts created before explicit Save are retained as
                // their initial checkpoint, not silently removed on Close.
                if (drafts.contains(name)) {
                    const auto& summary=drafts.at(name);
                    if (!summary.value("document_managed",false) && !summary.value("delivered",false) &&
                        summary.at("owner")==status.at("world_builder")) {
                        const auto revision=workspace.modelRevision(name);
                        if (revision) {
                            request({{"op","save_document"},{"draft",name},{"revision",revision->revision},
                                {"id","save-document-"+std::to_string(change)}});
                            documentSaveStates_[name]={true,false,false,true};
                        }
                    }
                }
                state_.studioSelectedMesh.reset();
                state_.studioGeometryAction=0;
                state_.studioPendingMove.reset();
                state_.sharedTransformDrag.reset();
                sharedModelName_ = name;
                state_.studioElements.clear();
                sharedModelPreviewRevision_ = UINT64_MAX;
            };
            const auto open = [&](ModelTarget target) {
                const auto encoded = Json::parse(CommandWriter{}.write(CommandSequence{target,{}}));
                std::string name;
                if (std::holds_alternative<StoredModel>(target)) {
                    for (const auto& [candidate, summary] : drafts.items()) {
                        if (summary.at("target") == encoded.at("target") &&
                            summary.value("shared",false) && !summary.value("delivered",false)) {
                            attach(candidate);
                            return;
                        }
                    }
                }
                for (unsigned i=1;;++i) {
                    name = "studio-model-" + std::to_string(change)+"-"+std::to_string(i);
                    if (!drafts.contains(name)) break;
                }
                request({{"op","open"},{"draft",name},{"id","open-"+name},
                         {"target",encoded.at("target")},{"shared",true},{"document",true}});
                attach(name);
            };
            if (studioNewModelRequested_) {
                studioNewModelRequested_ = false;
                auto primitive=std::exchange(studioRequestedPrimitive_,std::nullopt);
                open(NewModel{});
                if (primitive) {
                    const auto revision=workspace.modelRevision(sharedModelName_);
                    if (!revision) throw std::runtime_error("New model draft unavailable");
                    const auto encoded=Json::parse(CommandWriter{}.write(CommandSequence{
                        ModelTarget{NewModel{}},{ModelCommand{AddPrimitive{*primitive,"Mesh 1"}}}}));
                    request({{"op","apply"},{"draft",sharedModelName_},{"revision",revision->revision},
                        {"id","create-primitive-"+sharedModelName_},{"commands",encoded.at("commands")}});
                }
            }
            if (studioRequestedNativeModel_) {
                const auto native=std::exchange(studioRequestedNativeModel_,std::nullopt);
                open(StoredModel{*native});
            }
            if (studioRequestedModelDraft_) {
                const auto name = *studioRequestedModelDraft_;
                studioRequestedModelDraft_.reset();
                const auto revision=workspace.modelRevision(name);
                if (!revision || !revision->shared || !drafts.contains(name))
                    throw std::runtime_error("Shared editable model draft is unavailable");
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
            const auto revision = workspace.modelRevision(sharedModelName_);
            if (!revision) throw std::runtime_error("Shared model no longer exists");
            const auto& document = workspace.modelInspection(sharedModelName_).draft().document;
            const bool frozen=drafts.contains(sharedModelName_) && drafts.at(sharedModelName_).value("delivered",false);
            if (frozen) {
                for (const auto& asset:workspace.publishedAssets()) if (asset.name==sharedModelName_)
                    if (const auto* model=std::get_if<StoredModel>(&asset.identity))
                        ImGui::Text("Committed model #%u",unsigned(model->id));
            } else ImGui::TextDisabled("%s · r%llu",documentDraftStatus(sharedModelName_),static_cast<unsigned long long>(revision->revision));
            // Use the revision actually displayed, not a silently refreshed revision.
            bool stale = frozen || sharedModelPreviewRevision_ != revision->previewRevision;
            modelEditable=!frozen;
            const auto send = [&](const char* op, Json extra = Json::object()) {
                extra["op"] = op;
                extra["draft"] = sharedModelName_;
                extra["revision"] = revision->revision;
                extra["id"] = std::string(op)+"-"+sharedModelName_+"-"+std::to_string(revision->revision);
                request(std::move(extra));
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
            std::optional<PrimitiveKind> primitive;
            std::string primitiveName;

            if (ImGui::Button("+ Add primitive", ImVec2(-1,0)))
                ImGui::OpenPopup("ModelPrimitives");

            if (ImGui::BeginPopup("ModelPrimitives")) {
                const auto item = [&](const char* label,
                                      PrimitiveKind kind) {
                    if (ImGui::MenuItem(label)) {
                        primitive = kind;
                        primitiveName = label;
                    }
                };

                item("Cube", PrimitiveKind::Cube);
                item("Plane", PrimitiveKind::Plane);
                item("Sphere", PrimitiveKind::Sphere);
                item("Cylinder", PrimitiveKind::Cylinder);
                item("Cone", PrimitiveKind::Cone);
                item("Torus", PrimitiveKind::Torus);

                ImGui::EndPopup();
            }
            bool undo = iconButton("ModelUndo",Icon::Undo,"Undo model edit");
            ImGui::SameLine();
            bool redo = iconButton("ModelRedo",Icon::Redo,"Redo model edit");
            bool policy = false;

            if (ImGui::CollapsingHeader("Session settings")) {
                policy = ImGui::Button(
                    "Enable collaborative history");
            }
            ImGui::EndDisabled();
            if (primitive) {
                const auto sequence = CommandSequence{ModelTarget{NewModel{}},
                    {ModelCommand{AddPrimitive{*primitive,primitiveName+" "+std::to_string(document.meshes.size()+1)}}}};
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

            if (selectedDocument != sharedModelName_) {
                selectedDocument = sharedModelName_;
                selectedMesh.reset();
            }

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
            if (!frozen) {
                const auto current=workspace.modelRevision(sharedModelName_);
                if (renderAssetCommit(workspace,sharedModelName_,revision->revision,
                        !stale && current && current->revision==revision->revision &&
                        !state_.sharedTransformDrag && !state_.studioPendingMove,modelForgeStatus_)) {
                    stale=true;
                    modelEditable=false;
                }
            } else ImGui::TextDisabled("Committed to project · read-only");
            if (modelBinary) {
                // Exactly the payload generated by the native compiler. Never
                // fabricate byte offsets for an editable-only model document.
                state_.studioElementMode=false;
                const auto current=workspace.modelRevision(sharedModelName_);
                if (current) {
                    const CacheSelection binarySelection{.type=CacheTreeNodeType::Model,
                        .label=sharedModelName_,.key="forge/shared-model/"+sharedModelName_};
                    ImGui::TextDisabled("Compiled native model");
                    static std::string failureKey, failureMessage;
                    static std::uint64_t failureRevision=UINT64_MAX, failureChange=UINT64_MAX;
                    try {
                        if (failureKey==project+"/"+binarySelection.key && failureRevision==current->revision && failureChange==change && !failureMessage.empty())
                            throw std::runtime_error(failureMessage);
                        if (hexInspector_.needsDefinitionDraft(assets_.cache(),binarySelection,current->revision)) {
                            const auto compiled=workspace.modelInspection(sharedModelName_).compileWithReport();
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
                if (animationDocument != sharedModelName_ || !animRevision || animationRevision != animRevision->revision) {
                    if (animationDocument != sharedModelName_) clipId.reset();
                    animationDocument = sharedModelName_;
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
                    if (ImGui::Button("Preview clip",ImVec2(-1,0))) {
                        nextAnimation.emplace(workspace.modelAnimationPreview(sharedModelName_,NamedGeometry{clip->id}));
                        nextAnimation->player.pause();
                    }
                    ImGui::EndDisabled();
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
                static std::uint32_t sections=(1u<<static_cast<unsigned>(C::Identity)) |
                    (1u<<static_cast<unsigned>(C::Geometry)) | (1u<<static_cast<unsigned>(C::Appearance));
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

                if (!appearanceWorkspace && categories.section(C::Transform,"Transform")) {

                    {
                        ui::PropertyTable table("MeshTransform");
                        table.controlRow("Move",[&] {
                            ImGui::SetNextItemWidth(-1);
                            ImGui::DragFloat3("##Translation",translation,.5f);
                        },[&] {
                            if (ImGui::SmallButton("OK")) transform=TranslateGeometry{{translation[0],translation[1],translation[2]}};
                            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Apply move");
                        });
                        table.controlRow("Rotate",[&] {
                            ImGui::SetNextItemWidth(-1);
                            ImGui::DragFloat3("##Rotation",rotation,1.f);
                        },[&] {
                            if (ImGui::SmallButton("OK")) transform=RotateGeometry{{rotation[0],rotation[1],rotation[2]}};
                            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Apply rotation");
                        });
                        table.controlRow("Scale",[&] {
                            ImGui::SetNextItemWidth(-1);
                            ImGui::DragFloat3("##Scale",scale,.05f,.01f,100.f);
                        },[&] {
                            if (ImGui::SmallButton("OK")) transform=ScaleGeometry{{scale[0],scale[1],scale[2]}};
                            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Apply scale");
                        });
                    }
                    if (ImGui::Button("Reset inputs")) {
                        for (int axis=0;axis<3;++axis) {
                            translation[axis] = 0;
                            rotation[axis] = 0;
                            scale[axis] = 1;
                        }
                    }
                }

                // Explicit element IDs are authoritative, not triangle indices.
                auto& elementKind = state_.studioElementKind;
                auto& elements = state_.studioElements;
                static std::string elementDocument;
                static GeometryId elementMesh{};
                static float extrusion[3] = {0,8,0};
                static float inset = .2f;
                static float split = .5f;
                static float color[3] = {.7f,.7f,.7f};
                std::optional<ModelCommand> operation;
                const std::string elementSelection = "studio-elements-"+std::to_string(meshId);
                if (elementDocument != sharedModelName_ || elementMesh != meshId) {
                    elementDocument = sharedModelName_; elementMesh = meshId;
                    elements.clear();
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
                    ImGui::TextDisabled("Select faces in the model or UV view.");
                }
                const auto toolCategory=appearanceWorkspace?C::Appearance:C::Geometry;
                if (action || appearanceWorkspace) sections|=1u<<static_cast<unsigned>(toolCategory);
                if (categories.section(toolCategory,appearanceWorkspace?"Face appearance":"Geometry")) {
                    if (!state_.studioElementMode)
                        ImGui::TextDisabled("Choose Vertex, Edge or Face to pick elements.");
                    std::vector<GeometryId> ids;
                    if (elementKind == 0) for (const auto& e : selected->vertices) ids.push_back(e.id);
                    if (elementKind == 1) for (const auto& e : selected->edges) ids.push_back(e.id);
                    if (elementKind == 2) for (const auto& e : selected->faces) ids.push_back(e.id);
                    std::erase_if(elements,[&](auto id){return std::find(ids.begin(),ids.end(),id)==ids.end();});
                    ImGui::Text("Selected: %zu / %zu",elements.size(),ids.size());
                    if (ImGui::Button(appearanceWorkspace?"All faces":"All")) elements=ids;
                    ImGui::SameLine();
                    if (ImGui::Button("Clear")) elements.clear();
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
                    if (appearanceWorkspace) {
                        // Read candidates from the project overlay, including
                        // textures published by other collaborators.
                        auto chosen=uvTextureId>=0 && uvTextureId<=65535?
                            std::optional<std::uint16_t>{static_cast<std::uint16_t>(uvTextureId)}:std::nullopt;
                        const auto candidates=[&] {
                            return eld::assets::image::TextureStore(workspace.projectCache()).listIds();
                        };
                        ImGui::SeparatorText("Texture");
                        if (ui::nativeIdPicker("##faceTexture","Texture",candidates,chosen,true,[&](auto id) {
                            if (auto* image=projectTexture(id)) {
                                ImGui::BeginTooltip();
                                ImGui::Image((ImTextureID)(std::intptr_t)image,ImVec2(96,96));
                                ImGui::EndTooltip();
                            }
                        })) uvTextureId=chosen?int(*chosen):-1;
                        ImGui::BeginDisabled(!chosen || ids.empty());
                        ImGui::BeginDisabled(elements.empty());
                        if (ImGui::Button("Apply to selected",ImVec2(-1,0)))
                            operation=RetextureFaces{elementSelection,*chosen,true};
                        ImGui::EndDisabled();
                        if (ImGui::Button("Apply to whole mesh",ImVec2(-1,0))) {
                            elements=ids;
                            operation=RetextureFaces{elementSelection,*chosen,true};
                        }
                        ImGui::EndDisabled();
                        ImGui::BeginDisabled(elements.empty());
                        if (ImGui::Button("Remove texture",ImVec2(-1,0)))
                            operation=RetextureFaces{elementSelection,std::nullopt};
                        ImGui::EndDisabled();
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
                        if (ImGui::Button("Recolor")) operation=RecolorFaces{elementSelection,{color[0],color[1],color[2]}};
                        if (ImGui::Button("Unwrap UVs")) operation=UnwrapFaceUvs{elementSelection};
                        if (!appearanceWorkspace) {
                        if (ImGui::Button("Recalculate normals")) operation=RecalculateFaceNormals{elementSelection};
                        static float bevelDepth=1.f;
                        ImGui::TextUnformatted("Bevel depth");
                        ImGui::DragFloat("##Bevel depth",&bevelDepth,.1f);
                        if (ImGui::Button("Bevel") || (action==3 && state_.studioElementMode && !elements.empty())) operation=BevelFaces{elementSelection,inset,bevelDepth};
                        if (ImGui::Button("Separate faces")) operation=SeparateModelFaces{elementSelection,selected->name+" part "+std::to_string(revision->revision)};
                        if (ImGui::Button("Delete faces") || (action==5 && state_.studioElementMode && !elements.empty())) operation=DeleteFaces{elementSelection};
                        }

                        // UV inspection / selection must work with zero
                        // selected faces. Only mutation buttons are disabled.
                        ImGui::EndDisabled();
                        static int uvAxis=1;
                        static float uvUnits=16.f, uvAngle=0.f;
                        static float uvOffset[2]={0,0}, uvScale[2]={1,1};
                        if (appearanceWorkspace) ImGui::SetNextItemOpen(true,ImGuiCond_Once);
                        if (ImGui::CollapsingHeader("UV mapping")) {
                            if (appearanceWorkspace) {
                                static float zoom=1.f;
                                static ImVec2 pan(0,0), delta(0,0);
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
                                    zoom=1.f; pan=ImVec2(0,0); dragging=false; uvTool=3;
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
                                            if (!elements.empty()) operation=RetextureFaces{elementSelection,id,true};
                                            else modelForgeStatus_="Texture selected; select faces to apply it";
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
                                if (ImGui::IsItemActivated()) {
                                    delta=ImVec2(0,0); amount=0.f;
                                    dragDocument=sharedModelName_; dragRevision=revision->revision; dragFaces=elements;
                                    const bool mapped=std::all_of(selected->faces.begin(),selected->faces.end(),[&](const auto& face){
                                        if (std::find(elements.begin(),elements.end(),face.id)==elements.end()) return true;
                                        return std::all_of(face.corners.begin(),face.corners.end(),[](const auto& corner){return corner.uv.has_value();});
                                    });
                                    dragging=uvTool!=3 && !elements.empty() && mapped;
                                    if (uvTool!=3 && !elements.empty() && !mapped)
                                        modelForgeStatus_="Selected faces need a texture or UV projection before transforming UVs";
                                    if (uvTool==3) {
                                        const float u=(io.MousePos.x-zero.x)/side;
                                        const float v=(io.MousePos.y-zero.y)/side;
                                        std::optional<GeometryId> hit;
                                        for (const auto& face:selected->faces) {
                                            if (face.corners.size()<3) continue;
                                            bool inside=false, valid=true;
                                            for (std::size_t i=0,j=face.corners.size()-1;i<face.corners.size();j=i++) {
                                                const auto& a=face.corners[i].uv;
                                                const auto& b=face.corners[j].uv;
                                                if (!a || !b) { valid=false; break; }
                                                if ((a->y>v)!=(b->y>v) && u<(b->x-a->x)*(v-a->y)/(b->y-a->y)+a->x) inside=!inside;
                                            }
                                            if (valid && inside) hit=face.id;
                                        }
                                        if (!io.KeyShift && !io.KeyCtrl) elements.clear();
                                        if (hit) {
                                            const auto found=std::find(elements.begin(),elements.end(),*hit);
                                            if (found==elements.end()) elements.push_back(*hit);
                                            else if (io.KeyCtrl) elements.erase(found);
                                        }
                                    }
                                }
                                if (dragDocument!=sharedModelName_ || dragRevision!=revision->revision || dragFaces!=elements || ImGui::IsKeyPressed(ImGuiKey_Escape)) dragging=false;
                                if (active && dragging) {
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
                                    const bool marked=std::find(elements.begin(),elements.end(),face.id)!=elements.end();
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
                                        draw->AddLine(from,to,marked?IM_COL32(80,240,200,255):IM_COL32(210,210,210,150),marked?2.f:1.f);
                                        if (marked) draw->AddCircleFilled(from,2.5f,IM_COL32(80,240,200,255));
                                    }
                                }
                                draw->PopClipRect();
                                if (ImGui::IsItemDeactivated()) {
                                    if (dragging && (delta.x!=0 || delta.y!=0)) {
                                        const float factor=std::exp(std::clamp(amount*.01f,-4.f,4.f));
                                        if (uvTool==0) operation=TransformFaceUvs{elementSelection,{delta.x,delta.y},{1,1},0};
                                        if (uvTool==1) operation=TransformFaceUvs{elementSelection,{0,0},{1,1},amount};
                                        if (uvTool==2) operation=TransformFaceUvs{elementSelection,{0,0},{factor,factor},0};
                                    }
                                    dragging=false;
                                }
                                ImGui::TextDisabled("Wheel: zoom | Middle drag: pan");
                                ImGui::TextDisabled("Select tool: click polygon | Shift: add | Ctrl: toggle");
                                ImGui::TextDisabled("Transform tools: drag | Esc: cancel");
                            }
                            ImGui::BeginDisabled(elements.empty());
                            ImGui::TextUnformatted("Projection axis");
                            ImGui::Combo("##Projection axis",&uvAxis,"X\0Y\0Z\0");
                            ImGui::TextUnformatted("Units per tile");
                            ImGui::DragFloat("##Units per tile",&uvUnits,.5f,.01f,10000.f);
                            if (ImGui::Button("Project UVs")) operation=ProjectFaceUvs{elementSelection,static_cast<std::uint8_t>(uvAxis),uvUnits};
                            ImGui::TextUnformatted("UV offset");
                            ImGui::DragFloat2("##UV offset",uvOffset,.01f);
                            ImGui::TextUnformatted("UV scale");
                            ImGui::DragFloat2("##UV scale",uvScale,.01f);
                            ImGui::TextUnformatted("UV rotation");
                            ImGui::DragFloat("##UV rotation",&uvAngle,1.f);
                            if (ImGui::Button("Transform UVs")) operation=TransformFaceUvs{elementSelection,{uvOffset[0],uvOffset[1]},{uvScale[0],uvScale[1]},uvAngle};
                            ImGui::EndDisabled();
                        }
                        ImGui::BeginDisabled(elements.empty());
                        if (ImGui::CollapsingHeader("Materials")) {
                            for (const auto& material : currentDocument.materials) {
                                ImGui::PushID(static_cast<int>(material.id));
                                const auto& c=material.color;
                                ImGui::ColorButton("##MaterialSwatch",ImVec4(c.x,c.y,c.z,static_cast<float>(material.opacity)),ImGuiColorEditFlags_NoTooltip,ImVec2(22,22));
                                ImGui::SameLine();
                                if (ImGui::Button(material.name.c_str())) operation=AssignModelMaterial{elementSelection,NamedGeometry{material.id}};
                                ImGui::PopID();
                            }
                            ImGui::EndDisabled();
                            if (appearanceWorkspace && ImGui::TreeNode("New material")) {
                                static char materialName[96]="New material";
                                static float materialColor[3]={.7f,.7f,.7f};
                                static float opacity=1.f;
                                ImGui::InputText("Name",materialName,sizeof(materialName));
                                ImGui::ColorEdit3("Color",materialColor);
                                ImGui::SliderFloat("Opacity",&opacity,0.f,1.f);
                                if (ImGui::Button("Create material") && materialName[0])
                                    operation=CreateModelMaterial{materialName,{materialColor[0],materialColor[1],materialColor[2]},opacity};
                                ImGui::TreePop();
                            }
                            ImGui::BeginDisabled(elements.empty());
                            if (!appearanceWorkspace)
                                ImGui::TextDisabled("Switch to Materials to edit textures and UVs.");
                        }
                    } else if (elementKind == 1) {
                        ImGui::TextUnformatted("Split fraction");
                        ImGui::SliderFloat("##Split fraction",&split,.01f,.99f);
                        if (ImGui::Button("Split edges") || (action==6 && state_.studioElementMode && !elements.empty())) operation=SplitEdges{elementSelection,split};
                        if (ImGui::Button("Dissolve edges") || (action==7 && state_.studioElementMode && !elements.empty())) operation=DissolveEdge{elementSelection};
                        if (ImGui::Button("Loop cut")) operation=LoopCut{elementSelection};
                    }
                    ImGui::EndDisabled();
                    if (!appearanceWorkspace && ImGui::Button("Duplicate mesh")) operation=DuplicateModelMesh{NamedGeometry{meshId},selected->name+" copy "+std::to_string(revision->revision)};
                }
                ImGui::EndDisabled();
                if (stale) { operation.reset(); transform.reset(); }
                if (operation && !transform && appearanceWorkspace && elements.empty() &&
                    !std::holds_alternative<CreateModelMaterial>(*operation)) {
                    modelForgeStatus_ = "Select faces before applying an appearance operation";
                    operation.reset();
                }
                if (operation && !transform) {
                    if (const auto* texture=std::get_if<RetextureFaces>(&*operation);
                        texture && texture->texture &&
                        !eld::assets::image::TextureStore(workspace.projectCache()).contains(*texture->texture)) {
                        throw std::runtime_error("Selected texture does not exist in the project cache");
                    }
                    const auto kind = elementKind==0 ? ElementKind::Vertex : elementKind==1 ? ElementKind::Edge : ElementKind::Face;
                    GeometryQuery query = AllGeometry{};
                    if (!elements.empty()) query=GeometryIds{elements};
                    const auto sequence = std::holds_alternative<CreateModelMaterial>(*operation)
                        ? CommandSequence{ModelTarget{NewModel{}},{*operation}}
                        : CommandSequence{ModelTarget{NewModel{}}, {
                            ModelCommand{SelectGeometry{elementSelection,NamedGeometry{meshId},kind,query}}, *operation}};
                    const auto encoded = Json::parse(CommandWriter{}.write(sequence));
                    send("apply",{{"commands",encoded.at("commands")}});
                    if (!appearanceWorkspace) elements.clear();
                    else if (const auto updated=workspace.modelRevision(sharedModelName_))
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

                    for (int axis=0;axis<3;++axis) {
                        translation[axis] = 0;
                        rotation[axis] = 0;
                        scale[axis] = 1;
                    }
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
                frame = sharedModelPreviewRevision_ == UINT64_MAX;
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
            if (frame && state_.activeRenderModel->bounds) {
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
            ImGui::TextWrapped("Create a model or open a shared draft.");
            ImGui::TextDisabled("Drafts are shared with Forge collaborators.");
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
            if (family==0) collect(assets_.models.listIds()); else collect(assets_.textures.listIds());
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
        ImGui::SameLine();
        if (false /* Direct publication disabled during migration */) perform([&] {
            const auto result = session.commit(options);
            modelLibrary_.reload(result.id);
            state_.rootNode = treeBuilder_.build(assets_);
            const auto id = std::to_string(result.id);
            state_.selection = {.type = CacheTreeNodeType::Model, .label = "Model " + id,
                                .key = "index/1/file/" + id, .indexId = 1, .fileId = result.id};
            lastSelectedKey_ = state_.selection.key;
            handleSelectionChanged();
            modelForgeStatus_ = "Model " + id + " published and reloaded";
        });
    }
    if (!modelForgeStatus_.empty()) {
        ImGui::TextWrapped("%s", modelForgeStatus_.c_str());
    }
    ImGui::End();
}

}
