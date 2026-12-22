#include "explorer/WorldProceduralTools.h"

#include <imgui.h>
#include <cmath>
#include "graphics/region/terrain/TerrainShape.h"

#include "editor/EditorSession.h"
#include "graphics/image/PngReader.h"

namespace eld::elforge {
namespace {

constexpr auto Clamp = ImGuiSliderFlags_AlwaysClamp;

// Edit narrow native values as ints so typed input is clamped before narrowing.
template<class T>
void integerField(const char* label, T& value, int low, int high) {
    int input = static_cast<int>(value);
    if (ImGui::DragInt(label, &input, 1, low, high, "%d", Clamp))
        value = static_cast<T>(input);
}

void distanceField(const char* label, double& value, double low, double high) {
    ImGui::DragScalar(label, ImGuiDataType_Double, &value, .1f, &low, &high, "%.1f", Clamp);
}

template<class T>
void optionalField(const char* label, std::optional<T>& value, int low, int high) {
    ImGui::PushID(label);
    bool active = value.has_value();
    if (ImGui::Checkbox(label, &active)) {
        if (active) value = static_cast<T>(low);
        else value.reset();
    }
    if (active) integerField("##value", *value, low, high);
    ImGui::PopID();
}

void profileFields(WorldProceduralForm& form) {
    ImGui::Checkbox("Set base", &form.setBase);
    if (form.setBase) integerField("Base ticks", form.baseTicks, 0, 1020);
    integerField("Center ticks", form.deltaTicks, -255, 255);
    if (form.deltaTicks)
        ImGui::DragInt2("Radii E/N", form.radii, 1, 1, 256, "%d", Clamp);
    integerField("Blend tiles", form.blend, 0, 64);
    ImGui::Checkbox("Noise", &form.noise);
    if (form.noise) {
        ImGui::InputScalar("Seed", ImGuiDataType_U32, &form.variation.seed);
        integerField("Wavelength", form.variation.wavelength, 2, 256);
        integerField("Amplitude", form.variation.amplitudeTicks, 1, 255);
        integerField("Octaves", form.variation.octaves, 1, 4);
    }
}

void pathFields(WorldProceduralForm& form, const forge::WorldArea& area, bool grade) {
    auto& path = form.path;
    const int east = area.width - 1;
    const int north = area.height - 1;
    if (ImGui::SmallButton("Reset path") || path.empty()) {
        path = {{0, 0, 30}};
        if (east || north) path.push_back({east, north, 30});
    }
    ImGui::TextWrapped(grade ? "Offsets east, north and height in ticks"
                             : "Offsets east and north from the southwest tile");
    for (int i = 0; i < int(path.size()); ++i) {
        ImGui::PushID(i);
        if (grade) ImGui::InputInt3("##point", path[i].data());
        else ImGui::InputInt2("##point", path[i].data());
        ImGui::SameLine();
        ImGui::BeginDisabled(path.size() == 1);
        const bool remove = ImGui::SmallButton("Remove");
        ImGui::EndDisabled();
        ImGui::PopID();
        if (remove) {
            path.erase(path.begin() + i);
            break;
        }
    }
    ImGui::BeginDisabled(path.size() >= 64);
    if (ImGui::SmallButton("Add point")) {
        const auto last = path.back();
        const bool atEnd = last[0] == east && last[1] == north;
        path.push_back({atEnd ? 0 : east, atEnd ? 0 : north, last[2]});
    }
    ImGui::EndDisabled();
}

void gradeFields(WorldProceduralForm& form, const forge::WorldArea& area) {
    pathFields(form, area, true);
    auto& grade = form.grade;
    distanceField("Half width", grade.halfWidth, .5, 32);
    distanceField("Shoulder", grade.shoulder, 0, 32);
    optionalField("Underlay", grade.underlay, 0, 173);
    optionalField("Overlay", grade.overlay, 0, 254);
    int collision = grade.solid ? (*grade.solid ? 2 : 1) : 0;
    if (ImGui::Combo("Solid flag", &collision, "Keep\0Clear\0Set\0")) {
        if (!collision) grade.solid.reset();
        else grade.solid = collision == 2;
    }
}

void contourFields(WorldContourForm& form, const forge::WorldArea& area) {
    if (ImGui::Combo("Feature", &form.kind, "Path\0River\0")) {
        form.collision = form.kind ? 1 : 0;
        form.grade = form.kind != 0;
    }
    integerField("Overlay floor", form.overlay, 0, 254);
    optionalField("Base floor", form.underlay, 0, 173);
    ImGui::Checkbox("Keep existing overlays", &form.preserve);
    ImGui::Checkbox("Round bends", &form.smooth);
    ImGui::Checkbox("Grade terrain", &form.grade);
    if (form.grade) {
        distanceField("Shoulder", form.shoulder, 0, 32);
        if (form.kind) integerField("Depth in ticks", form.depthTicks, 0, 255);
    }
    ImGui::Combo("Collision", &form.collision, "Keep\0Block centers\0Block all\0Clear painted\0");
    ImGui::TextWrapped("East and north offsets from the southwest corner. Widths are in tiles. One height tick is 1/16 tile.");
    auto& points = form.points;
    if (ImGui::SmallButton("Reset contour") || points.empty()) {
        points = {{{.5f,.5f}}};
        if (area.width>1 || area.height>1) points.push_back({{area.width-.5f,area.height-.5f}});
    }
    for (std::size_t i=0; i<points.size(); ++i) {
        auto& p=points[i];
        ImGui::PushID(int(i));
        ImGui::DragFloat2("East / north", p.offset, .125f, 0.f, 16384.f, "%.2f", Clamp);
        distanceField("Half width", p.halfWidth, .5, 32);
        if (form.grade) integerField("Height", p.ticks, 0, 1020);
        ImGui::BeginDisabled(points.size()==64 || i+1==points.size());
        const bool split=ImGui::SmallButton("Insert bend");
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(points.size()==1);
        const bool remove=ImGui::SmallButton("Remove point");
        ImGui::EndDisabled();
        ImGui::PopID();
        if (split) {
            const auto& next=points[i+1];
            WorldContourForm::Point added{{(p.offset[0]+next.offset[0])/2, (p.offset[1]+next.offset[1])/2},
                (p.ticks+next.ticks)/2,(p.halfWidth+next.halfWidth)/2};
            points.insert(points.begin()+i+1,added);
            break;
        }
        if (remove) {
            points.erase(points.begin()+i);
            break;
        }
        ImGui::Spacing();
    }
    ImGui::BeginDisabled(points.size()==64);
    if (ImGui::SmallButton("Extend contour")) {
        auto p=points.back();
        p.offset[0]=p.offset[0] < area.width/2.f ? area.width-.25f : .25f;
        points.push_back(p);
    }
    ImGui::EndDisabled();
}

// North-up canvas uses the same triangles as the preview and in-world render.
void contourCanvas(WorldContourForm& form, const forge::WorldArea& area,
                   const forge::ContourPlan* plan, int& dragging) {
    const float width=std::max(1.f,ImGui::GetContentRegionAvail().x);
    const float scale=std::min(width/area.width,220.f/area.height);
    const auto start=ImGui::GetCursorScreenPos();
    const auto point=[&](float x,float y) {return ImVec2(start.x+x*scale,start.y+(area.height-y)*scale);};
    ImGui::InvisibleButton("##ContourMap",{scale*area.width,scale*area.height});
    auto& draw=*ImGui::GetWindowDrawList();
    draw.AddRectFilled(start,point(float(area.width),0),IM_COL32(42,56,45,255));
    if (plan && plan->tiles.size()<=4096) {
        namespace terrain = graphics::terrain;
        for (const auto& t : plan->tiles) {
            const auto color=t.skipped ? IM_COL32(146,137,128,255) :
                t.previousOverlay ? IM_COL32(220,112,62,255) :
                form.kind ? IM_COL32(60,155,190,255) : IM_COL32(205,165,106,255);
            const auto& vertices=terrain::pointPattern(t.shape+1);
            const auto& triangles=terrain::elementPattern(t.shape+1);
            const int turn=world::quarterTurns(t.turn);
            const auto vertex=[&](int v) {
                const int type=vertices[terrain::rotateTriangleIndex(v,turn)];
                const auto q=terrain::point(terrain::rotatePointType(type,turn)).local;
                return point(t.position.x-area.x+q.x,t.position.y-area.y+q.y);
            };
            for (std::size_t i=0; i<triangles.size(); i+=4)
                if (triangles[i]) draw.AddTriangleFilled(vertex(triangles[i+1]),vertex(triangles[i+2]),
                                                       vertex(triangles[i+3]),color);
        }
    }
    const auto mouse=ImGui::GetMousePos();
    if (ImGui::IsItemClicked()) {
        float nearest=100;
        dragging=-1;
        for (int i=0; i<int(form.points.size()); ++i) {
            const auto& p=form.points[i];
            const auto v=point(p.offset[0],p.offset[1]);
            const float d=(v.x-mouse.x)*(v.x-mouse.x)+(v.y-mouse.y)*(v.y-mouse.y);
            if (d<nearest) {nearest=d; dragging=i;}
        }
    }
    if (!ImGui::IsItemActive()) dragging=-1;
    if (dragging>=0 && dragging<int(form.points.size()) && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        auto& p=form.points[dragging];
        p.offset[0]=std::clamp((mouse.x-start.x)/scale,0.f,area.width-.01f);
        p.offset[1]=std::clamp(area.height-(mouse.y-start.y)/scale,0.f,area.height-.01f);
    }
    ImVec2 last;
    bool first=true;
    for (const auto& p : form.points) {
        const auto v=point(std::clamp(p.offset[0],0.f,float(area.width)),
                           std::clamp(p.offset[1],0.f,float(area.height)));
        if (!first) draw.AddLine(last,v,IM_COL32(255,255,255,135));
        draw.AddCircleFilled(v,4.f,IM_COL32(255,235,178,255));
        last=v;
        first=false;
    }
    ImGui::TextWrapped("North up. Drag points, then preview. Gray tiles are protected. Orange tiles will be replaced.");
}

void definitionField(std::uint16_t& definition, const studio::EditorSession& studio) {
    ImGui::InputScalar("Location ID", ImGuiDataType_U16, &definition);
    if (studio.placementAsset && ImGui::SmallButton("Use palette"))
        definition = *studio.placementAsset;
}

void scatterFields(WorldProceduralForm& form, std::uint16_t& definition, const forge::WorldArea& area,
                   const studio::EditorSession& studio) {
    auto& scatter = form.scatterOptions;
    auto& ids = scatter.definitions;
    definitionField(definition, studio);
    ImGui::BeginDisabled(ids.size() >= 256);
    if (ImGui::SmallButton("Add variant")) ids.push_back(definition);
    ImGui::EndDisabled();
    for (int i = 0; i < int(ids.size()); ++i) {
        ImGui::PushID(i);
        ImGui::Text("Location %u", unsigned(ids[i]));
        ImGui::SameLine();
        const bool remove = ImGui::SmallButton("Remove variant");
        ImGui::PopID();
        if (remove) {
            ids.erase(ids.begin() + i);
            break;
        }
    }
    integerField("Shape", scatter.shape, 0, 63);
    ImGui::InputScalar("Seed", ImGuiDataType_U32, &scatter.seed);
    integerField("Count", scatter.count, 1, 4096);
    integerField("Spacing", scatter.spacing, 1, 64);
    auto& rules = *scatter.constraints;
    bool random = !rules.rotations.empty();
    if (ImGui::Checkbox("Random rotation", &random)) {
        if (random) rules.rotations = {0, 1, 2, 3};
        else rules.rotations.clear();
    }
    optionalField("Minimum count", rules.minimum, 0, int(scatter.count));
    optionalField("Min height ticks", rules.minHeightTicks, 0, 1020);
    optionalField("Max height ticks", rules.maxHeightTicks, rules.minHeightTicks.value_or(0), 1020);
    optionalField("Max slope ticks", rules.maxSlopeTicks, 0, 255);
    optionalField("Cluster tiles", rules.clusterTiles, 2, 256);
    optionalField("Underlay filter", rules.underlay, 0, 173);
    optionalField("Overlay filter", rules.overlay, 0, 254);
    if (ImGui::Checkbox("Near path", &form.nearPath) && form.nearPath && !rules.maxDistance)
        rules.maxDistance = 4;
    if (form.nearPath) {
        distanceField("Min distance", rules.minDistance, 0, rules.maxDistance);
        distanceField("Max distance", rules.maxDistance, rules.minDistance, 64);
        pathFields(form, area, false);
    }
}

void captureParts(WorldProceduralForm& form, const forge::WorldSession& session,
                  const studio::EditorSession& studio) {
    std::vector<forge::Placement> selected;
    const auto& regions = session.target().regions;
    for (const auto& pick : studio.selection) {
        if (std::ranges::find(regions, pick.region) == regions.end())
            throw std::invalid_argument("Selection includes a region outside this world draft.");
        const auto current = session.find(static_cast<forge::PlacementId>(pick.placement));
        if (!current || current->region != pick.region)
            throw std::invalid_argument("Selection changed. Pick the locations again.");
        selected.push_back(*current);
    }
    form.capture(selected);
}

void assemblyFields(WorldProceduralForm& form, forge::AssemblyPart& part, std::array<char, 101>& name,
                    const forge::WorldArea& area, const forge::WorldSession& session,
                    const studio::EditorSession& studio) {
    auto& assembly = form.assemblyOptions;
    auto& parts = assembly.parts;
    ImGui::BeginDisabled(studio.selection.empty() || studio.selection.size() > 64);
    const bool capture = ImGui::Button("Capture selection");
    ImGui::EndDisabled();
    if (capture) captureParts(form, session, studio);
    ImGui::TextWrapped("Capture replaces parts and uses the first pick as the pivot.");
    definitionField(part.definition, studio);
    integerField("Shape", part.shape, 0, 63);
    integerField("Rotation", part.rotation, 0, 3);
    ImGui::DragInt2("Offset E/N", part.offset.data(), 1, -256, 256, "%d", Clamp);
    integerField("Plane offset", part.offset[2], -3, 3);
    ImGui::BeginDisabled(parts.size() >= 64);
    if (ImGui::SmallButton("Add part")) parts.push_back(part);
    ImGui::EndDisabled();
    for (int i = 0; i < int(parts.size()); ++i) {
        ImGui::PushID(i);
        auto& item = parts[i];
        ImGui::Text("%u   (%d, %d, %d)   shape %u   turn %u", unsigned(item.definition),
                    item.offset[0], item.offset[1], item.offset[2], unsigned(item.shape), unsigned(item.rotation));
        if (ImGui::SmallButton("Load part")) part = item;
        ImGui::SameLine();
        if (ImGui::SmallButton("Update part")) item = part;
        ImGui::SameLine();
        const bool remove = ImGui::SmallButton("Remove part");
        ImGui::PopID();
        if (remove) {
            parts.erase(parts.begin() + i);
            break;
        }
    }
    if (parts.size() > 1 && ImGui::InputText("Group name", name.data(), name.size()))
        assembly.name = name.data();
    ImGui::Checkbox("Repeat along path", &form.alongPath);
    if (form.alongPath) {
        pathFields(form, area, false);
        distanceField("Spacing", assembly.spacing, 1, 256);
        ImGui::Checkbox("Follow path", &assembly.followPath);
    } else {
        ImGui::Text("Pivot (%d, %d) on plane %d", area.x, area.y, area.plane);
        integerField("Quarter turns", form.turns, 0, 3);
    }
}

void rasterFields(WorldProceduralForm& form, bool mask) {
    if (mask) {
        bool gray = form.channel == forge::LayoutMaskChannel::Grayscale;
        if (ImGui::Checkbox("Grayscale mask", &gray))
            form.channel = gray ? forge::LayoutMaskChannel::Grayscale : forge::LayoutMaskChannel::Alpha;
        integerField("Threshold", form.threshold, 1, 255);
        if (ImGui::Checkbox("Paint overlay", &form.overlay)) form.floor = 0;
        integerField(form.overlay ? "Overlay ID" : "Underlay ID", form.floor, 0, form.overlay ? 254 : 173);
    } else {
        ImGui::TextWrapped("Grayscale adds ticks. Transparent pixels keep the current height.");
        integerField("Zero ticks", form.zeroTicks, 0, 1020);
    }
}
}

std::vector<forge::Command> WorldProceduralTools::render(const forge::WorldArea& area,
    const forge::WorldSession& session, const studio::EditorSession& studio, bool enabled) {
    if (!ImGui::CollapsingHeader("Procedural tools")) return {};
    try {
        forge::layoutAreaSize(area);
    } catch (const std::exception& error) {
        ImGui::TextWrapped("%s", error.what());
        return {};
    }
    ImGui::PushID("WorldProceduralTools");
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * .54f);
    ImGui::BeginDisabled(!enabled);
    std::vector<forge::Command> commands;
    constexpr const char* operations[]{"Terrain profile", "Grade corridor", "Scatter", "Place assembly",
                                       "Heightmap PNG", "Paint mask PNG", "River / path"};
    if (ImGui::Combo("Operation", &operation_, operations, IM_ARRAYSIZE(operations))) error_.clear();
    ImGui::PushID(operation_);
    try {
        auto submit = [&](forge::WorldCommand command) {
            error_.clear();
            commands.emplace_back(std::move(command));
        };
        switch (operation_) {
        case 0: {
            profileFields(form_);
            ImGui::BeginDisabled(!form_.setBase && !form_.deltaTicks && !form_.noise);
            const bool apply = ImGui::Button("Apply profile");
            ImGui::EndDisabled();
            if (apply) submit(form_.profile(area));
            break;
        }
        case 1:
            gradeFields(form_, area);
            if (ImGui::Button("Grade corridor")) submit(form_.corridor(area));
            break;
        case 2: {
            scatterFields(form_, definition_, area, studio);
            ImGui::BeginDisabled(form_.scatterOptions.definitions.empty());
            const bool apply = ImGui::Button("Scatter locations");
            ImGui::EndDisabled();
            if (apply) submit(form_.scatter(area));
            break;
        }
        case 3: {
            assemblyFields(form_, part_, name_, area, session, studio);
            ImGui::BeginDisabled(form_.assemblyOptions.parts.empty());
            const bool apply = ImGui::Button("Place assembly");
            ImGui::EndDisabled();
            if (apply) submit(form_.assembly(area));
            break;
        }
        case 6: {
            contourFields(contour_,area);
            const std::array bounds{area.x,area.y,area.width,area.height,area.plane};
            if (preview_ && (preview_->bounds!=bounds || preview_->generation!=session.generation() ||
                            preview_->settings!=contour_)) preview_.reset();
            contourCanvas(contour_,area,preview_ ? &preview_->plan : nullptr,dragging_);
            if (preview_ && preview_->settings!=contour_) preview_.reset();
            if (ImGui::Button("Preview contour")) {
                preview_.reset();
                preview_.emplace(Preview{contour_,bounds,session.generation(),
                    forge::planContour(contour_.command(area),session)});
                error_.clear();
            }
            if (preview_) {
                const auto& plan=preview_->plan;
                ImGui::TextWrapped("%zu tiles, %zu partial, %zu corners graded",
                    plan.stroke.surfaces.size(),plan.partial,plan.stroke.heights.size());
                ImGui::TextWrapped("%zu preserved, %zu replaced, %zu blocked, %zu cleared",
                    plan.preserved,plan.overwritten,plan.setSolid,plan.clearSolid);
                if (plan.tiles.size()>4096) ImGui::TextWrapped("Reduce the area to preview more than 4096 tiles visually.");
                ImGui::BeginDisabled(plan.stroke.surfaces.empty());
                const bool apply=ImGui::Button("Apply contour");
                ImGui::EndDisabled();
                if (apply) {
                    submit(contour_.command(area));
                    preview_.reset();
                }
            }
            break;
        }
        case 4:
        case 5: {
            const bool mask = operation_ == 5;
            ImGui::Text("North-up PNG, %d x %d pixels", area.width, area.height);
            ImGui::InputText("PNG path", path_.data(), path_.size());
            rasterFields(form_, mask);
            ImGui::BeginDisabled(!path_.front());
            const bool load = ImGui::Button(mask ? "Paint mask" : "Stamp heightmap");
            ImGui::EndDisabled();
            if (load) {
                const auto image = graphics::PngReader{}.read(path_.data());
                if (!mask && std::ranges::none_of(image.pixels, &graphics::Rgba::alpha))
                    throw std::invalid_argument("The heightmap has no opaque samples.");
                commands = form_.raster(area, image, mask);
                error_.clear();
            }
            break;
        }
        }
    } catch (const std::exception& error) {
        error_ = error.what();
    }
    ImGui::PopID();
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
    ImGui::PopID();
    if (!error_.empty()) ImGui::TextWrapped("%s", error_.c_str());
    return commands;
}

}
