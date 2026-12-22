#include "views/model/ModelEditingTools.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include "model/ModelOperations.h"
#include "model/ModelSession.h"
#include "publication/CompileOptions.h"
#include "ui/PropertyTable.h"

namespace eld::elforge {
using namespace forge;
namespace {

using Mesh = graphics::model::Mesh;

math::Vec3 vector3(const float (&v)[3]) { return {v[0], v[1], v[2]}; }

std::string uniqueName(const graphics::ModelDocument& document, const std::string& base) {
    for (std::size_t i = document.meshes.size() + 1;; ++i) {
        auto name = base + " " + std::to_string(i);
        if (std::ranges::find(document.meshes, name, &Mesh::name) == document.meshes.end())
            return name;
    }
}

void axisSelector(int& axis) {
    ImGui::TextUnformatted("Axis");
    ImGui::Combo("##Axis", &axis, "X\0Y\0Z\0");
}

}

ModelEditingTools::Operation ModelEditingTools::organic(const graphics::ModelDocument& document) {
    Operation operation;
    if (ImGui::Button("+ Organic mesh", ImVec2(-1,0))) ImGui::OpenPopup("OrganicMesh");
    if (!ImGui::BeginPopup("OrganicMesh")) return operation;
    ImGui::PushItemWidth(214.f);
    constexpr const char* shapes[] = {"Tree","Rock cluster","Leaf crown","Sweep"};
    ImGui::Combo("Shape",&naturalShape_,shapes,4);
    const auto kind = static_cast<OrganicKind>(naturalShape_);
    const auto suggested = uniqueName(document,shapes[naturalShape_]);
    ImGui::InputTextWithHint("##OrganicName",suggested.c_str(),organicName_,sizeof(organicName_));
    ImGui::TextDisabled("XYZ in model units. 128 units per tile.");
    ImGui::DragFloat3("Base",base_,1.f,-4096.f,4096.f,"%.0f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderInt("Sink below base",&sink_,0,256,"%d",ImGuiSliderFlags_AlwaysClamp);
    if (kind == OrganicKind::Sweep) {
        ImGui::TextDisabled("Sections relative to the base. Y points up.");
        ImGui::BeginChild("SweepSections",{340,148},ImGuiChildFlags_Borders);
        for (std::size_t i=0; i<sections_.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            auto& section = sections_[i];
            float p[] = {section.center.x,section.center.y,section.center.z};
            float r[] = {section.radiusU,section.radiusV};
            ImGui::Text("Section %zu",i+1);
            if (ImGui::DragFloat3("Center",p,1.f,-4096,4096,"%.1f",ImGuiSliderFlags_AlwaysClamp))
                section.center = vector3(p);
            if (ImGui::DragFloat2("Radii",r,.25f,2,1024,"%.1f",ImGuiSliderFlags_AlwaysClamp)) {
                section.radiusU = r[0];
                section.radiusV = r[1];
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::BeginDisabled(sections_.size() >= 64);
        if (ImGui::SmallButton("Append section")) {
            auto end = sections_.back();
            end.center = end.center + (end.center - sections_[sections_.size()-2].center);
            sections_.push_back(end);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(sections_.size() <= 2);
        if (ImGui::SmallButton("Remove last")) sections_.pop_back();
        ImGui::EndDisabled();
    } else {
        ImGui::DragFloat3("Main size",sizes_[naturalShape_],1.f,32.f,2048.f,"%.0f",ImGuiSliderFlags_AlwaysClamp);
        if (kind == OrganicKind::Tree) {
            auto& size = sizes_[naturalShape_];
            size[0] = std::max(size[0],64.f);
            size[1] = std::max(size[1],96.f);
            size[2] = std::max(size[2],64.f);
            ImGui::SliderInt("Branches",&count_,1,9,"%d",ImGuiSliderFlags_AlwaysClamp);
        } else if (kind == OrganicKind::Rock) {
            ImGui::SliderInt("Stones",&count_,1,9,"%d",ImGuiSliderFlags_AlwaysClamp);
        }
    }
    ImGui::InputInt("Seed",&seed_,0,0);
    seed_ = std::max(seed_,0);
    ImGui::SliderFloat("Variation",&variation_,0,1,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderInt("Sides",&sides_,5,12,"%d",ImGuiSliderFlags_AlwaysClamp);
    ImGui::ColorEdit3("Base color",colors_[naturalShape_]);
    if (kind == OrganicKind::Tree) ImGui::ColorEdit3("Leaves",leaves_);
    ImGui::TextDisabled("Native encoding may need Quantize face colors.");
    if (ImGui::Button("Create mesh")) {
        AddOrganic cmd;
        cmd.kind = kind;
        cmd.name = organicName_[0] ? organicName_ : suggested;
        cmd.seed = seed_;
        cmd.sides = static_cast<std::uint16_t>(sides_);
        cmd.variation = variation_;
        cmd.base = vector3(base_);
        cmd.sink = static_cast<std::uint16_t>(sink_);
        cmd.count = static_cast<std::uint16_t>(count_);
        cmd.color = vector3(colors_[naturalShape_]);
        if (kind == OrganicKind::Tree) cmd.leaves = vector3(leaves_);
        if (kind == OrganicKind::Sweep) cmd.sections = sections_;
        else cmd.size = vector3(sizes_[naturalShape_]);
        operation = std::move(cmd);
        organicName_[0] = 0;
        ImGui::CloseCurrentPopup();
    }
    ImGui::PopItemWidth();
    ImGui::EndPopup();
    return operation;
}

ModelEditingTools::Operation ModelEditingTools::primitive(const graphics::ModelDocument& document) {
    auto result = organic(document);
    if (ImGui::Button("+ Add primitive", ImVec2(-1,0))) ImGui::OpenPopup("ModelPrimitives");
    if (ImGui::BeginPopup("ModelPrimitives")) {
        ImGui::PushItemWidth(240.f);
        constexpr const char* shapes[] = {"Cube","Plane","Sphere","Cylinder","Cone","Torus"};
        ImGui::Combo("##Shape",&shape_,shapes,6);
        const auto kind = static_cast<PrimitiveKind>(shape_);
        const auto suggested = uniqueName(document,shapes[shape_]);
        ImGui::InputTextWithHint("##Name",suggested.c_str(),name_,sizeof(name_));
        ImGui::TextUnformatted("Size (X, Y, Z)");
        ImGui::DragFloat3("##Dimensions",size_,.25f,.05f,65535.f);
        if (kind == PrimitiveKind::Plane) ImGui::TextDisabled("Planes use X and Z.");
        if (kind != PrimitiveKind::Cube && kind != PrimitiveKind::Plane) {
            ImGui::TextUnformatted("Segments");
            ImGui::SliderInt("##Segments",&segments_,3,128, "%d", ImGuiSliderFlags_AlwaysClamp);
            if (kind == PrimitiveKind::Sphere || kind == PrimitiveKind::Torus) {
                ImGui::TextUnformatted("Rings");
                ImGui::SliderInt("##Rings",&rings_,3,128, "%d", ImGuiSliderFlags_AlwaysClamp);
            }
        }
        if (ImGui::Button("Add mesh")) {
            result = AddPrimitive{kind, name_[0] ? name_ : suggested, vector3(size_),
                                  static_cast<std::uint16_t>(segments_), static_cast<std::uint16_t>(rings_), kind == PrimitiveKind::Plane};
            name_[0] = 0;
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopItemWidth();
        ImGui::EndPopup();
    }
    return result;
}

void ModelEditingTools::meshTools(const graphics::ModelDocument& document, const Mesh& mesh,
                                  Operation& operation) {
    if (!ImGui::CollapsingHeader("Mesh tools")) return;
    if (ImGui::Button("Duplicate mesh"))
        operation = DuplicateModelMesh{mesh.id, uniqueName(document,mesh.name + " copy")};
    if (document.meshes.size() > 1) {
        const auto source = std::ranges::find_if(document.meshes, [&](const Mesh& item) {
            return item.id == secondMesh_ && item.id != mesh.id;
        });
        ImGui::TextUnformatted("Second mesh");
        if (ImGui::BeginCombo("##OtherMesh",source == document.meshes.end() ? "Choose mesh" : source->name.c_str())) {
            for (const auto& item : document.meshes) {
                if (item.id == mesh.id) continue;
                ImGui::PushID(static_cast<int>(item.id));
                if (ImGui::Selectable(item.name.c_str(),item.id == secondMesh_)) secondMesh_ = item.id;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(source == document.meshes.end());
        ImGui::TextWrapped("Merge moves the second mesh into this one. Both nodes need equal transforms.");
        if (ImGui::Button("Merge into current mesh")) operation = MergeModelMeshes{mesh.id,source->id};
        ImGui::TextUnformatted("Boolean (convex meshes)");
        ImGui::Combo("##Boolean",&booleanKind_,"Union\0Subtract second\0Intersection\0");
        ImGui::Checkbox("Keep both inputs",&keepInputs_);
        if (!keepInputs_) ImGui::TextWrapped("The result will replace both meshes.");
        if (ImGui::Button("Apply Boolean"))
            operation = BooleanModel{static_cast<BooleanKind>(booleanKind_),mesh.id,source->id,
                                     uniqueName(document,"Boolean"),keepInputs_};
        ImGui::EndDisabled();
    }
    if (ImGui::TreeNode("Decimate")) {
        ImGui::TextWrapped("Reduce a closed triangle mesh to a face budget.");
        ImGui::InputInt("##MaximumFaces",&maxFaces_);
        ImGui::BeginDisabled(maxFaces_ < 4 || std::size_t(maxFaces_) >= mesh.faces.size());
        if (ImGui::Button("Reduce faces")) operation = DecimateMesh{mesh.id,static_cast<std::uint32_t>(maxFaces_)};
        ImGui::EndDisabled();
        ImGui::TreePop();
    }
}

void ModelEditingTools::select(const graphics::ModelDocument& document, const Mesh& mesh, ElementKind kind,
                               std::vector<Id>& elements) {
    const auto choose = [&](GeometryQuery query) {
        elements = queryGeometry(document, SelectGeometry{"preview",mesh.id,kind,std::move(query)}).ids;
    };
    ImGui::SameLine();
    ImGui::BeginDisabled(elements.empty());
    if (ImGui::Button("Connected")) choose(ConnectedGeometry{elements.front()});
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select everything connected to the first element.");
    if (kind == ElementKind::Face && !document.materials.empty() &&
        ImGui::BeginCombo("##ByMaterial","Select by material")) {
        for (const auto& material : document.materials) {
            ImGui::PushID(static_cast<int>(material.id));
            if (ImGui::Selectable(material.name.c_str())) choose(GeometryMaterial{material.id});
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::TreeNode("Select by bounds")) {
        ImGui::TextUnformatted("Minimum (X, Y, Z)");
        ImGui::DragFloat3("##Minimum",minimum_,.25f);
        ImGui::TextUnformatted("Maximum (X, Y, Z)");
        ImGui::DragFloat3("##Maximum",maximum_,.25f);
        bool valid = true;
        for (int i=0; i<3; ++i)
            valid &= std::isfinite(minimum_[i]) && std::isfinite(maximum_[i]) && minimum_[i] <= maximum_[i];
        ImGui::BeginDisabled(!valid);
        if (ImGui::Button("Select inside")) choose(GeometryBounds{vector3(minimum_),vector3(maximum_)});
        ImGui::EndDisabled();
        if (!valid) ImGui::TextWrapped("Use ordered, finite bounds on each axis.");
        ImGui::TreePop();
    }
}

void ModelEditingTools::clearTransform() {
    for (int i=0; i<3; ++i) {
        translation_[i] = rotation_[i] = pivot_[i] = 0;
        scale_[i] = 1;
    }
    plane_ = 0;
}

void ModelEditingTools::transformTools(const graphics::ModelDocument& document, const Mesh& mesh,
                                       Transform& transform, Operation& operation, const std::string& selection) {
    {
        ui::PropertyTable table("MeshTransform");
        table.controlRow("Move",[&] {
            ImGui::SetNextItemWidth(-1);
            ImGui::DragFloat3("##Translation",translation_,.5f);
        },[&] {
            if (ImGui::SmallButton("OK")) transform=TranslateGeometry{vector3(translation_)};
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Apply move");
        });
        table.controlRow("Rotate",[&] {
            ImGui::SetNextItemWidth(-1);
            ImGui::DragFloat3("##Rotation",rotation_,1.f);
        },[&] {
            if (ImGui::SmallButton("OK")) transform=RotateGeometry{vector3(rotation_),vector3(pivot_)};
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Rotate in degrees around pivot");
        });
        table.controlRow("Scale",[&] {
            ImGui::SetNextItemWidth(-1);
            ImGui::DragFloat3("##Scale",scale_,.05f,.01f,100.f);
        },[&] {
            if (ImGui::SmallButton("OK")) transform=ScaleGeometry{vector3(scale_),vector3(pivot_)};
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Scale around pivot");
        });
        table.controlRow("Pivot",[&] {
            ImGui::SetNextItemWidth(-1);
            ImGui::DragFloat3("##Pivot",pivot_,.25f);
        });
    }
    if (ImGui::Button("Reset inputs")) clearTransform();
    if (ImGui::TreeNode("Mirror or align")) {
        axisSelector(axis_);
        ImGui::TextUnformatted("Plane coordinate");
        ImGui::DragFloat("##Plane",&plane_,.25f);
        if (ImGui::Button("Mirror")) transform = MirrorGeometry{static_cast<std::uint8_t>(axis_),plane_};
        ImGui::SameLine();
        if (ImGui::Button("Align")) transform = AlignGeometry{static_cast<std::uint8_t>(axis_),plane_};
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("Deform")) {
        ImGui::Combo("##Deform",&deformation_,"Bend\0Twist\0Taper\0Inflate\0Smooth\0");
        const auto kind = static_cast<DeformKind>(deformation_);
        if (kind != DeformKind::Inflate && kind != DeformKind::Smooth) axisSelector(axis_);
        ImGui::TextUnformatted("Strength");
        if (kind == DeformKind::Smooth)
            ImGui::SliderFloat("##Blend",&amount_,0.f,1.f);
        else ImGui::DragFloat("##Amount",&amount_,.001f);
        if (ImGui::Button("Apply deformation"))
            operation = DeformGeometry{selection,kind,amount_,static_cast<std::uint8_t>(axis_)};
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("Replace node transform")) {
        ImGui::TextWrapped("Replace the entire node transform with the Move, Rotate and Scale inputs above. This affects every vertex and child. Pivot is ignored.");
        for (const auto& node : document.nodes) {
            if (node.mesh != mesh.id) continue;
            ImGui::PushID(static_cast<int>(node.id));
            if (node.transform.affine) ImGui::TextWrapped("This discards the imported affine basis.");
            if (ImGui::Button(("Replace on " + node.name).c_str()))
                operation = SetNodeTransform{node.id,vector3(translation_),vector3(rotation_),vector3(scale_)};
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
}

void ModelEditingTools::vertexTools(const Mesh& mesh, const std::vector<Id>& elements,
                                   Operation& operation, const std::string& selection) {
    ImGui::TextWrapped("Shift-click vertices in order. The first vertex survives a weld.");
    if (!elements.empty()) ImGui::TextDisabled("First vertex #%u", unsigned(elements.front()));
    ImGui::BeginDisabled(elements.size() < 2);
    ImGui::TextUnformatted("Maximum weld distance");
    ImGui::DragFloat("##WeldDistance",&weldDistance_,.1f,0.f,65535.f);
    if (ImGui::Button("Weld vertices"))
        operation = WeldVertices{selection,elements.front(),weldDistance_};
    ImGui::EndDisabled();
    ImGui::BeginDisabled(elements.size() < 3);
    if (ImGui::Button("Fill vertex loop")) operation = FillFace{mesh.id,elements};
    ImGui::EndDisabled();
    ImGui::TextWrapped("To bridge, select one loop followed by the same number of vertices on the opposite loop.");
    ImGui::BeginDisabled(elements.size() < 6 || elements.size() % 2 != 0);
    if (ImGui::Button("Bridge two loops")) {
        const auto middle = elements.begin() + elements.size()/2;
        operation = BridgeLoops{mesh.id,{elements.begin(),middle},{middle,elements.end()}};
    }
    ImGui::EndDisabled();
}

void ModelEditingTools::edgeTools(const Mesh& mesh, const std::vector<Id>& elements,
                                 Operation& operation, const std::string& selection) {
    if (elements.size() != 1) return;
    const auto found = std::ranges::find(mesh.edges,elements.front(),&graphics::model::Edge::id);
    if (found == mesh.edges.end()) return;
    ImGui::Text("Endpoints #%u and #%u",unsigned(found->a),unsigned(found->b));
    ImGui::Checkbox("Keep second endpoint",&keepSecond_);
    if (ImGui::Button("Collapse edge"))
        operation = CollapseEdge{selection,keepSecond_ ? found->b : found->a};
}

nlohmann::json ModelEditingTools::nativeOptions(const ModelSession& session, std::uint64_t previewRevision) {
    const bool open = ImGui::CollapsingHeader("Native conversion");
    if (open) {
        ImGui::TextWrapped("Choose which changes to allow when encoding the 317 model. The editable draft stays intact.");
        ImGui::Checkbox("Round positions",&quantizePositions_);
        ImGui::Checkbox("Quantize face colors",&quantizeColour_);
        ImGui::Checkbox("Quantize opacity",&quantizeAlpha_);
        ImGui::Checkbox("Normalize texture sampling",&normalizeSampler_);
        ImGui::Checkbox("Drop unsupported attributes",&dropAttributes_);
        if (dropAttributes_) ImGui::TextWrapped("Discards non-native normals, untextured UVs, mesh edge flags and surface properties.");
        ImGui::Checkbox("Allow UV approximation",&approximateUv_);
        if (approximateUv_) {
            ImGui::TextUnformatted("Maximum UV error (tiles)");
            ImGui::InputDouble("##UvTolerance",&uvTolerance_,0,0,"%.6f");
            uvTolerance_ = std::isfinite(uvTolerance_) ? std::clamp(uvTolerance_,.00001,1.) : .00001;
        }
        if (ImGui::Button("Restore strict encoding")) {
            quantizePositions_ = quantizeColour_ = quantizeAlpha_ = false;
            normalizeSampler_ = dropAttributes_ = approximateUv_ = false;
        }
    }
    const auto options = this->options();
    const auto key = options.dump();
    if (checkedRevision_ != previewRevision || checkedOptions_ != key) {
        checkedRevision_ = previewRevision;
        checkedOptions_ = key;
        nativeError_.clear();
        nativeWarning_.clear();
        try {
            const auto report = session.compileWithReport(readModelOptions(options)).report;
            char summary[240];
            std::snprintf(summary,sizeof(summary),"%zu vertices, %zu triangles, %zu mappings. Max error %.6g position, %.6g UV. %zu sampler changes.",
                          report.vertices,report.faces,report.textureMappings,report.maxPositionError,
                          report.maxUvError,report.normalizedSamplerFaces);
            nativeSummary_ = summary;
            if (report.maxColorErrorRgb8 > 0) {
                std::snprintf(summary,sizeof(summary)," Largest RGB channel shift %.2f/255 on face %u.",
                    report.maxColorErrorRgb8,report.worstColorFace);
                nativeSummary_ += summary;
            }
            if (report.textureMappings) {
                std::snprintf(summary,sizeof(summary)," UV drift %.3g texels at 64, %.3g at 128.",
                    report.maxUvError*64, report.maxUvError*128);
                nativeSummary_ += summary;
            }
            if (report.uClampedTriangles) {
                std::snprintf(summary,sizeof(summary),
                    "U clamps on %zu triangles, including face %u. Check for smearing or project with Fit U. V repeats.",
                    report.uClampedTriangles,report.firstUClampedFace);
                nativeWarning_ = summary;
            }
        } catch (const std::exception& error) {
            nativeError_ = error.what();
        }
    }
    if (!nativeError_.empty()) {
        ImGui::TextColored({1.f,.72f,.3f,1.f},"Native encoding blocked");
        ImGui::TextWrapped("%s",nativeError_.c_str());
    } else if (open) ImGui::TextWrapped("%s",nativeSummary_.c_str());
    else if (!options.empty()) ImGui::TextDisabled("Conversion enabled");
    if (!nativeWarning_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text,ImVec4{1.f,.76f,.39f,1.f});
        ImGui::TextWrapped("%s",nativeWarning_.c_str());
        ImGui::PopStyleColor();
    }
    return options;
}

nlohmann::json ModelEditingTools::options() const {
    auto options = nlohmann::json::object();
    if (quantizeColour_) options["quantize_colour"] = true;
    if (quantizeAlpha_) options["quantize_alpha"] = true;
    if (quantizePositions_) options["quantize_positions"] = true;
    if (dropAttributes_) options["drop_non_native_attributes"] = true;
    if (normalizeSampler_) options["normalize_texture_sampling"] = true;
    if (approximateUv_) options["max_uv_error"] = uvTolerance_;
    return options;
}

}
