#include "explorer/CacheExplorer.h"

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

void CacheExplorer::renderSharedModelForge(bool docked) {
    using namespace eld::forge;
    using Json = nlohmann::json;
    static std::string selectedDocument;
    auto& selectedMesh = state_.studioSelectedMesh;
    state_.studioMoveAllowed = false;
    state_.studioDragPreview.reset();

    static float translation[3] = {0,0,0};
    static float rotation[3] = {0,0,0};
    static float scale[3] = {1,1,1};

    const float height = ImGui::GetContentRegionAvail().y;
    if (docked) {
        if (!ImGui::BeginTable("ModelingLayout", 3,
                ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV |
                ImGuiTableFlags_SizingStretchProp)) return;
        ImGui::TableSetupColumn("Documents", ImGuiTableColumnFlags_WidthStretch, .22f);
        ImGui::TableSetupColumn("Viewport", ImGuiTableColumnFlags_WidthStretch, .54f);
        ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthStretch, .24f);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted("Documents");
        ImGui::Separator();
    }
    std::shared_ptr<const render::RenderModel> preview;
    bool frame = false;
    try {
        const bool accessed = authoringHost_->tryAccess([&](auto& workspace) {
            const auto status = workspace.status();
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
                state_.studioSelectedMesh.reset();
                sharedModelName_ = name;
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
                    name = "studio-model-" + std::to_string(i);
                    if (!drafts.contains(name)) break;
                }
                request({{"op","open"},{"draft",name},{"id","open-"+name},
                         {"target",encoded.at("target")},{"shared",true}});
                attach(name);
            };
            ImGui::TextDisabled("Shared Forge documents");
            if (ImGui::Button("New model")) open(NewModel{});
            ImGui::SameLine();
            if (ImGui::Button("Open selected model")) {
                const auto& selected = state_.selection;
                if (selected.type != CacheTreeNodeType::Model || selected.fileId < 0 ||
                    selected.fileId > std::numeric_limits<assets::model::ModelId>::max())
                    throw std::runtime_error("Select a native model first");
                open(StoredModel{static_cast<assets::model::ModelId>(selected.fileId)});
            }
            if (ImGui::BeginCombo("Document", sharedModelName_.empty() ? "Select draft" : sharedModelName_.c_str())) {
                for (const auto& [name, summary] : drafts.items()) {
                    const auto revision = workspace.modelRevision(name);
                    if (!revision || !revision->shared || summary.value("delivered",false)) continue;
                    if (ImGui::Selectable(name.c_str(), name == sharedModelName_)) attach(name);
                }
                ImGui::EndCombo();
            }
            if (sharedModelName_.empty()) return;
            const auto revision = workspace.modelRevision(sharedModelName_);
            if (!revision) throw std::runtime_error("Shared model no longer exists");
            const auto& document = workspace.modelInspection(sharedModelName_).draft().document;
            ImGui::Text("Revision %llu | %zu meshes, %zu materials",
                static_cast<unsigned long long>(revision->revision),document.meshes.size(),document.materials.size());
            // Use the revision actually displayed, not a silently refreshed revision.
            const bool stale = sharedModelPreviewRevision_ != revision->previewRevision;
            const auto send = [&](const char* op, Json extra = Json::object()) {
                extra["op"] = op;
                extra["draft"] = sharedModelName_;
                extra["revision"] = revision->revision;
                extra["id"] = std::string(op)+"-"+sharedModelName_+"-"+std::to_string(revision->revision);
                request(std::move(extra));
                modelForgeStatus_ = "Shared transaction saved";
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
                    const auto sequence = CommandSequence{ModelTarget{NewModel{}}, {
                        ModelCommand{SelectGeometry{selection,NamedGeometry{move->mesh},ElementKind::Vertex,AllGeometry{}}},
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
            bool undo = ImGui::Button("Undo");
            ImGui::SameLine();
            bool redo = ImGui::Button("Redo");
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
            ImGui::TextUnformatted("Hierarchy");

            const auto& currentDocument =
                workspace.modelInspection(
                    sharedModelName_).draft().document;

            if (selectedDocument != sharedModelName_) {
                selectedDocument = sharedModelName_;
                selectedMesh.reset();
            }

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
                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted("Inspector");
                ImGui::Separator();
            }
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
                state_.studioMoveAllowed = !stale && compatible && instances == 1;
                if (!compatible || instances != 1)
                    ImGui::TextWrapped("Gizmo unavailable: mesh has a transformed, skinned or shared node. Numeric edits remain available.");

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::TextUnformatted("Mesh inspector");
                ImGui::TextUnformatted(selected->name.c_str());

                ImGui::TextDisabled(
                    "%zu vertices | %zu edges | %zu faces",
                    selected->vertices.size(),
                    selected->edges.size(),
                    selected->faces.size());

                const auto currentRevision =
                    workspace.modelRevision(sharedModelName_);

                ImGui::BeginDisabled(
                    !currentRevision ||
                    currentRevision->revision != revision->revision ||
                    stale);

                std::optional<GeometryTransform> transform;

                if (ImGui::CollapsingHeader(
                        "Transform",
                        ImGuiTreeNodeFlags_DefaultOpen)) {

                    ImGui::TextUnformatted("Move");
                    ImGui::SetNextItemWidth(-1);
                    ImGui::DragFloat3(
                        "##Translation",translation,.5f);

                    if (ImGui::Button("Apply move",ImVec2(-1,0)))
                        transform = TranslateGeometry{{
                            translation[0],
                            translation[1],
                            translation[2]}};

                    ImGui::TextUnformatted("Rotate");
                    ImGui::SetNextItemWidth(-1);
                    ImGui::DragFloat3(
                        "##Rotation",rotation,1.f);

                    if (ImGui::Button("Apply rotation",ImVec2(-1,0)))
                        transform = RotateGeometry{{
                            rotation[0],
                            rotation[1],
                            rotation[2]}};

                    ImGui::TextUnformatted("Scale");
                    ImGui::SetNextItemWidth(-1);
                    ImGui::DragFloat3(
                        "##Scale",scale,.05f,.01f,100.f);

                    if (ImGui::Button("Apply scale",ImVec2(-1,0)))
                        transform = ScaleGeometry{{
                            scale[0],scale[1],scale[2]}};

                    if (ImGui::Button("Reset inputs")) {
                        for (int axis=0;axis<3;++axis) {
                            translation[axis] = 0;
                            rotation[axis] = 0;
                            scale[axis] = 1;
                        }
                    }
                }

                // Explicit element IDs are authoritative, not triangle indices.
                static int elementKind = 2;
                static std::optional<GeometryId> element;
                static std::string elementDocument;
                static GeometryId elementMesh{};
                static float extrusion[3] = {0,8,0};
                static float inset = .2f;
                static float split = .5f;
                static float color[3] = {.7f,.7f,.7f};
                std::optional<ModelCommand> operation;
                const std::string elementSelection = "studio-elements-"+std::to_string(meshId);
                if (elementDocument != sharedModelName_ || elementMesh != meshId) {
                    element.reset(); elementDocument = sharedModelName_; elementMesh = meshId;
                }
                if (ImGui::CollapsingHeader("Geometry tools")) {
                    const char* kinds[] = {"Vertex", "Edge", "Face"};
                    if (ImGui::Combo("Element", &elementKind, kinds, 3)) element.reset();
                    std::vector<GeometryId> ids;
                    if (elementKind == 0) for (const auto& e : selected->vertices) ids.push_back(e.id);
                    if (elementKind == 1) for (const auto& e : selected->edges) ids.push_back(e.id);
                    if (elementKind == 2) for (const auto& e : selected->faces) ids.push_back(e.id);
                    if (element && std::find(ids.begin(),ids.end(),*element)==ids.end()) element.reset();
                    const auto label = element ? std::to_string(*element) : std::string("All elements");
                    if (ImGui::BeginCombo("Selection",label.c_str())) {
                        if (ImGui::Selectable("All elements",!element)) element.reset();
                        ImGuiListClipper clipper;
                        clipper.Begin(static_cast<int>(ids.size()));
                        while (clipper.Step()) for (int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
                            const auto id=ids[i];
                            if (ImGui::Selectable(std::to_string(id).c_str(),element==id)) element=id;
                        }
                        ImGui::EndCombo();
                    }
                    if (elementKind == 2) {
                        ImGui::DragFloat3("Extrude offset",extrusion,.5f);
                        if (ImGui::Button("Extrude")) operation=ExtrudeFaces{elementSelection,{extrusion[0],extrusion[1],extrusion[2]}};
                        ImGui::SliderFloat("Inset fraction",&inset,.01f,.9f);
                        if (ImGui::Button("Inset")) operation=InsetFaces{elementSelection,inset};
                        if (ImGui::Button("Subdivide")) operation=SubdivideFaces{elementSelection};
                        if (ImGui::Button("Triangulate")) operation=TriangulateFaces{elementSelection};
                        if (ImGui::Button("Flip normals")) operation=FlipFaceNormals{elementSelection};
                        ImGui::ColorEdit3("Face color",color);
                        if (ImGui::Button("Recolor")) operation=RecolorFaces{elementSelection,{color[0],color[1],color[2]}};
                        if (ImGui::Button("Unwrap UVs")) operation=UnwrapFaceUvs{elementSelection};
                    } else if (elementKind == 1) {
                        ImGui::SliderFloat("Split fraction",&split,.01f,.99f);
                        if (ImGui::Button("Split edges")) operation=SplitEdges{elementSelection,split};
                    }
                    if (ImGui::Button("Duplicate mesh")) operation=DuplicateModelMesh{NamedGeometry{meshId},selected->name+" copy "+std::to_string(revision->revision)};
                }
                ImGui::EndDisabled();
                if (operation && !transform) {
                    const auto kind = elementKind==0 ? ElementKind::Vertex : elementKind==1 ? ElementKind::Edge : ElementKind::Face;
                    GeometryQuery query = AllGeometry{};
                    if (element) query=GeometryIds{{*element}};
                    const auto sequence = CommandSequence{ModelTarget{NewModel{}}, {
                        ModelCommand{SelectGeometry{elementSelection,NamedGeometry{meshId},kind,query}}, *operation}};
                    const auto encoded = Json::parse(CommandWriter{}.write(sequence));
                    send("apply",{{"commands",encoded.at("commands")}});
                    element.reset();
                }

                if (transform) {
                    const std::string selection =
                        "studio-transform-"+std::to_string(meshId);

                    const auto sequence = CommandSequence{
                        ModelTarget{NewModel{}},
                        {
                            ModelCommand{SelectGeometry{
                                selection,
                                NamedGeometry{meshId},
                                ElementKind::Vertex,
                                AllGeometry{}}},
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

            const auto latest = workspace.modelRevision(sharedModelName_);
            const bool show = ImGui::Button("Show editable preview");
            if (latest && (show || !state_.activeRenderModel ||
                    state_.selection.key != "forge/shared-model/"+sharedModelName_ ||
                    sharedModelPreviewRevision_ != latest->previewRevision)) {
                frame = show || sharedModelPreviewRevision_ == UINT64_MAX;
                preview = workspace.modelPreview(sharedModelName_);
                sharedModelPreviewRevision_ = latest->previewRevision;
            }
        });
        if (!accessed) modelForgeStatus_ = "Forge busy; retry next frame";
        if (preview) {
            modelAnimationPreview_.reset();
            state_.selection = {.type=CacheTreeNodeType::Model,.label=sharedModelName_,.key="forge/shared-model/"+sharedModelName_};
            lastSelectedKey_ = state_.selection.key;
            handleSelectionChanged();
            state_.activeModel.reset();
            state_.activePose.reset();
            state_.activeRenderModel = std::move(preview);
            state_.modelTransform = {};
            if (frame && state_.activeRenderModel->bounds) {
                const auto& bounds = *state_.activeRenderModel->bounds;
                state_.viewportCameraPivot = (bounds.minimum+bounds.maximum)*0.5f;
                state_.viewportCameraDistance = std::max(8.f,(bounds.maximum-bounds.minimum).length()*2);
            }
        }
    } catch (const std::exception& error) {
        modelForgeStatus_ = error.what();
    }
    if (!modelForgeStatus_.empty()) ImGui::TextWrapped("%s",modelForgeStatus_.c_str());
    if (docked) {
        ImGui::TableSetColumnIndex(1);
        if (sharedModelName_.empty() || !state_.activeRenderModel ||
            state_.selection.key != "forge/shared-model/"+sharedModelName_) {
            ImGui::TextDisabled("Create or select a model to begin.");
        } else {
            const auto size = ImGui::GetContentRegionAvail();
            // Until authoritative gizmos exist, do not expose local transforms.
            const bool gizmo = state_.showViewportGizmo;
            state_.showViewportGizmo = false;
            viewportPanel_.render(state_, size.x, std::max(100.f,height-12.f),
                                  midiPlayer_, []() {});
            state_.showViewportGizmo = gizmo;
        }
        ImGui::EndTable();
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
