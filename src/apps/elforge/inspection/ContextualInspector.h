#pragma once

#include "graphics/model/ModelAttributes.h"

#include <array>
#include <string>

#include "explorer/CacheExplorerState.h"
#include "ui/PropertyTable.h"
#include "ui/InspectorCategories.h"

namespace eld::elforge {

namespace contextual {

using C = ui::InspectorCategory;
using I = ui::Icon;
using ui::PropertyTable;

template<class T>
std::string optionalId(const T& value) {
    return value ? std::to_string(*value) : "None";
}

template<class T>
std::string actions(const T& values) {
    std::string result;

    for (const auto& value : values) {
        if (value.empty())
            continue;

        if (!result.empty())
            result += ", ";

        result += value;
    }

    return result.empty() ? "None" : result;
}

template<class T>
void referenceList(
    PropertyTable& table,
    const char* name,
    const T& values
) {
    table.row(name,values.size());

    for (std::size_t i=0;i<values.size();++i) {
        const auto label =
            std::string(name)+" ["+std::to_string(i)+"]";

        if constexpr (requires { values[i].has_value(); })
            table.row(label.c_str(),optionalId(values[i]));
        else
            table.row(label.c_str(),values[i]);
    }
}

template<class T>
void recolorList(PropertyTable& table,const T& values) {
    table.row("Recolors",values.size());

    for (std::size_t i=0;i<values.size();++i) {
        const auto label =
            "Recolor ["+std::to_string(i)+"]";

        const auto source =
            eld::graphics::expandNativeColor(
                values[i].source,0);

        const auto destination =
            eld::graphics::expandNativeColor(
                values[i].destination,0);

        table.colorPair(
            label.c_str(),
            ImVec4(source.x,source.y,source.z,1.f),
            ImVec4(destination.x,destination.y,
                   destination.z,1.f),
            std::to_string(values[i].source),
            std::to_string(values[i].destination));
    }
}

template<class T>
void actionSlots(
    PropertyTable& table,
    const char* name,
    const T& values
) {
    for (std::size_t i=0;i<values.size();++i) {
        const auto label =
            std::string(name)+" ["+std::to_string(i)+"]";

        table.row(
            label.c_str(),
            values[i].empty() ? "None" : values[i]);
    }
}

inline void storage(const CacheExplorerState& state) {
    PropertyTable table("Storage");

    if (state.selection.indexId >= 0)
        table.row("Index",state.selection.indexId);

    if (state.selection.archiveId >= 0)
        table.row("Archive",state.selection.archiveId);

    if (state.selection.fileId >= 0)
        table.row("File",state.selection.fileId);

    if (state.selection.definitionId >= 0)
        table.row("Definition",state.selection.definitionId);

    table.row("Cache key",state.selection.key);
}

inline void geometry(const CacheExplorerState& state) {
    if (!state.activeModel) {
        ImGui::TextDisabled("No preview geometry");
        return;
    }

    const auto& model = *state.activeModel;

    PropertyTable table("Geometry");

    table.row("Vertices",model.vertices.size());
    table.row("Faces",model.faces.size());
    table.row("Topology","Triangles");
    table.row("Texture mappings",model.textureMappings.size());
}

inline void materials(const CacheExplorerState& state) {
    if (!state.activeModel)
        return;

    const auto& model = *state.activeModel;

    std::size_t textured = 0;
    std::size_t alpha = 0;
    std::size_t flat = 0;

    for (const auto& face : model.faces) {
        textured += face.textureId.has_value();
        alpha += face.alpha != 0;
        flat += (face.renderType & 1) != 0;
    }

    PropertyTable table("Materials");

    table.row("Textured faces",textured);
    table.row("Untextured faces",model.faces.size()-textured);
    table.row("Alpha faces",alpha);
    table.row("Flat shaded",flat);
    table.row("Smooth shaded",model.faces.size()-flat);
}

inline void diagnostics(const CacheExplorerState& state) {
    if (!state.activeModel)
        return;

    const auto& model = *state.activeModel;

    std::array<std::size_t,12> priorities{};
    std::size_t invalid = 0;
    std::size_t other = 0;

    for (const auto& face : model.faces) {
        if (face.a >= model.vertices.size() ||
            face.b >= model.vertices.size() ||
            face.c >= model.vertices.size())
            ++invalid;

        if (face.priority < priorities.size())
            ++priorities[face.priority];
        else
            ++other;
    }

    {
        PropertyTable table("Validation");
        table.row("Invalid indices",invalid);
        table.row("Other priorities",other);
    }

    ImGui::Spacing();
    ImGui::TextDisabled("RENDER PRIORITIES");

    PropertyTable table("Priorities");

    for (std::size_t i = 0; i < priorities.size(); ++i) {
        const auto label = "Priority "+std::to_string(i);
        table.row(label.c_str(),priorities[i]);
    }
}

inline bool render(const CacheExplorerState& state) {
    switch (state.selection.type) {

    case CacheTreeNodeType::Model: {
        if (!state.activeModel)
            return false;

        ui::InspectorCategories categories({
            {C::Identity,I::Identity,"Identity"},
            {C::Geometry,I::Geometry,"Geometry"},
            {C::Materials,I::Materials,"Materials"},
            {C::Storage,I::Storage,"Native storage"},
            {C::Diagnostics,I::Diagnostics,"Diagnostics"}
        });

        if (categories.section(C::Identity,"Identity")) {
            PropertyTable table("ModelIdentity");
            table.row("ID",state.selection.fileId);
            table.row("Type","Model");
            table.row("Name",state.selection.label);
        }

        if (categories.section(C::Geometry,"Geometry")) {
            geometry(state);
        }

        if (categories.section(C::Materials,"Materials")) {
            materials(state);
        }

        if (categories.section(C::Storage,"Native storage")) {
            storage(state);
        }

        if (categories.section(C::Diagnostics,"Diagnostics")) {
            diagnostics(state);
        }

        return true;
    }

    case CacheTreeNodeType::Npc: {
        if (!state.activeNpc)
            return false;

        const auto& npc = *state.activeNpc;

        ui::InspectorCategories categories({
            {C::Identity,I::Identity,"Identity"},
            {C::Appearance,I::Appearance,"Appearance"},
            {C::Animation,I::Animation,"Animation"},
            {C::Gameplay,I::Gameplay,"Gameplay"},
            {C::Storage,I::Storage,"Native storage"},
            {C::Diagnostics,I::Diagnostics,"Preview diagnostics"}
        });

        if (categories.section(C::Identity,"Identity")) {
            PropertyTable table("NpcIdentity");
            table.row("ID",state.selection.definitionId);
            table.nativeRow("Name",npc.name,2);
            table.nativeRow("Combat level",optionalId(npc.combatLevel),95);
            table.nativeRow("Description",npc.description,3);
            table.nativeRow("Rotation speed",npc.rotationSpeed,103);
            table.nativeRow("Render priority",npc.renderPriority,99);
            table.nativeRow("Head icon",optionalId(npc.headIconId),102);
            table.nativeRow("Size",npc.size,12);
        }

        if (categories.section(C::Appearance,"Appearance")) {
            {
                PropertyTable table("NpcAppearance");
                referenceList(table,"Head models",npc.headModelIds);
                referenceList(table,"Additional models",npc.additionalModelIds);
                recolorList(table,npc.recolors);
                table.nativeRow("Ambient",npc.ambient,100);
                table.nativeRow("Contrast",npc.contrast,101);
                table.nativeRow("Scale X",npc.scaleX,97);
                table.nativeRow("Scale Y",npc.scaleY,98);

                for (std::size_t i=0;i<npc.modelIds.size();++i) {
                    const auto label="Model "+std::to_string(i+1);
                    table.nativeRow(label.c_str(),npc.modelIds[i],1);
                }
            }

            geometry(state);
        }

        if (categories.section(C::Animation,"Animation references")) {
            PropertyTable table("NpcAnimation");
            table.nativeRow("Idle sequence",optionalId(npc.idleAnimationId),13);
            table.nativeRow("Turn around",optionalId(npc.turnAroundAnimationId),17);
            table.nativeRow("Turn right",optionalId(npc.turnRightAnimationId),17);
            table.nativeRow("Turn left",optionalId(npc.turnLeftAnimationId),17);
            table.row("Walk sequence",optionalId(npc.walkAnimationId));
        }

        if (categories.section(C::Gameplay,"Gameplay")) {
            PropertyTable table("NpcGameplay");
            table.nativeRow("Minimap",npc.visibleOnMinimap,93);
            table.nativeRow("Clickable",npc.clickable,107);
            actionSlots(table,"Action",npc.actions);
            table.row("Morph varbit",optionalId(npc.morphVarbitId));
            table.row("Morph varp",optionalId(npc.morphVarpId));
            table.row("Has morph fallback",npc.hasMorphFallback);
            referenceList(table,"Morph targets",npc.morphIds);

        }

        if (categories.section(C::Storage,"Native storage")) {
            storage(state);
        }

        if (categories.section(C::Diagnostics,"Diagnostics")) {
            diagnostics(state);
        }

        return true;
    }

    case CacheTreeNodeType::Location: {
        if (!state.activeLocation)
            return false;

        const auto& loc = *state.activeLocation;

        ui::InspectorCategories categories({
            {C::Identity,I::Identity,"Identity"},
            {C::Appearance,I::Appearance,"Appearance"},
            {C::Animation,I::Animation,"Animation"},
            {C::Collision,I::Collision,"Collision"},
            {C::Interaction,I::Interaction,"Interaction"},
            {C::Storage,I::Storage,"Native storage"}
        });

        if (categories.section(C::Identity,"Identity")) {
            PropertyTable table("LocIdentity");
            table.row("ID",state.selection.definitionId);
            table.nativeRow("Description",loc.description,3);
            table.nativeRow("Name",loc.name,2);
            table.nativeRow("Width",loc.width,14);
            table.nativeRow("Length",loc.length,15);
        }

        if (categories.section(C::Appearance,"Appearance")) {
            {
                PropertyTable table("LocAppearance");
                recolorList(table,loc.recolors);
                table.nativeRow("Ambient",loc.ambient,29);
                table.nativeRow("Contrast",loc.contrast,39);
                table.nativeRow("Rotated",loc.rotated,62);
                table.nativeRow("Non-flat shading",loc.nonFlatShading,22);
                table.nativeRow("Casts shadow",loc.castsShadow,64);
                table.nativeRow("Map scene",optionalId(loc.mapSceneId),68);
                table.nativeRow("Map function",optionalId(loc.mapFunctionId),60);
                table.nativeRow("Scale X",loc.scaleX,65);
                table.nativeRow("Scale Y",loc.scaleY,66);
                table.nativeRow("Scale Z",loc.scaleZ,67);
                table.nativeRow("Offset X",loc.offsetX,70);
                table.nativeRow("Offset Y",loc.offsetY,71);
                table.nativeRow("Offset Z",loc.offsetZ,72);

                for (std::size_t i=0;i<loc.models.size();++i) {
                    const auto label="Model "+std::to_string(i+1);
                    const auto& model=loc.models[i];

                    table.row(label.c_str(),model.id);

                    if (model.type)
                        table.row("Shape",*model.type);
                }
            }

            geometry(state);
        }

        if (categories.section(C::Animation,"Animation references")) {
            PropertyTable table("LocAnimation");
            table.nativeRow("Sequence",optionalId(loc.animationId),24);
        }

        if (categories.section(C::Collision,"Collision")) {
            PropertyTable table("LocCollision");
            table.nativeRow("Contoured ground",loc.contouredGround,21);
            table.nativeRow("Model clipped",loc.modelClipped,23);
            table.nativeRow("Obstructs ground",loc.obstructsGround,73);
            table.nativeRow("Hollow",loc.hollow,74);
            table.nativeRow("Surroundings",loc.surroundings,69);
            table.nativeRow("Decoration displacement",loc.decorDisplacement,28);
            table.row("Support items",optionalId(loc.supportItems));
            table.row("Solid",loc.solid);
            table.row("Impenetrable",loc.impenetrable);
            table.nativeRow("Width",loc.width,14);
            table.nativeRow("Length",loc.length,15);
        }

        if (categories.section(C::Interaction,"Interaction")) {
            PropertyTable table("LocInteraction");
            actionSlots(table,"Action",loc.actions);
            table.row("Interaction type",optionalId(loc.interactionType));
            table.row("Morph varbit",optionalId(loc.morphVarbitId));
            table.row("Morph varp",optionalId(loc.morphVarpId));
            referenceList(table,"Morph targets",loc.morphIds);
            table.row("Morph fallback",optionalId(loc.morphFallbackId));

        }

        if (categories.section(C::Storage,"Native storage")) {
            storage(state);
        }

        return true;
    }

    case CacheTreeNodeType::Item: {
        if (!state.activeItem)
            return false;

        const auto& item = *state.activeItem;

        ui::InspectorCategories categories({
            {C::Identity,I::Identity,"Identity"},
            {C::Appearance,I::Appearance,"Appearance"},
            {C::Gameplay,I::Gameplay,"Gameplay"},
            {C::Storage,I::Storage,"Native storage"}
        });

        if (categories.section(C::Identity,"Identity")) {
            PropertyTable table("ItemIdentity");
            table.row("ID",state.selection.definitionId);
            table.nativeRow("Description",item.description,3);
            table.nativeRow("Name",item.name,2);
        }

        if (categories.section(C::Appearance,"Appearance")) {
            {
                PropertyTable table("ItemAppearance");
                table.nativeRow("Inventory model",optionalId(item.inventoryModelId),1);
                referenceList(table,"Male models",item.maleModelIds);
                referenceList(table,"Female models",item.femaleModelIds);
                referenceList(table,"Male head models",item.maleHeadModelIds);
                referenceList(table,"Female head models",item.femaleHeadModelIds);
                recolorList(table,item.recolors);

                table.nativeRow("Male model offset",item.maleModelOffset,23);
                table.nativeRow("Female model offset",item.femaleModelOffset,25);

                table.nativeRow("Scale X",item.scaleX,110);
                table.nativeRow("Scale Y",item.scaleY,111);
                table.nativeRow("Scale Z",item.scaleZ,112);
                table.nativeRow("Ambient",item.ambient,113);
                table.nativeRow("Contrast",item.contrast,114);
                table.nativeRow("Zoom",item.zoom,4);
                table.nativeRow("Rotation X",item.rotationX,5);
                table.nativeRow("Rotation Y",item.rotationY,6);
                table.nativeRow("Rotation Z",item.rotationZ,95);
                table.nativeRow("Offset X",item.offsetX,7);
                table.nativeRow("Offset Y",item.offsetY,8);
            }

            geometry(state);
        }

        if (categories.section(C::Gameplay,"Gameplay")) {
            PropertyTable table("ItemGameplay");
            table.nativeRow("Team",item.team,115);
            table.nativeRow("Opcode 10",optionalId(item.opcode10Value),10);
            table.nativeRow("Note item",optionalId(item.noteItemId),97);
            table.nativeRow("Note template",optionalId(item.noteTemplateId),98);

            const auto wear = [](const auto& slot) {
                return slot
                    ? std::to_string(static_cast<int>(*slot))
                    : std::string("None");
            };

            table.nativeRow("Wear position",wear(item.wearPosition),13);
            table.nativeRow("Wear position 2",wear(item.wearPosition2),14);
            table.nativeRow("Wear position 3",wear(item.wearPosition3),27);

            for (std::size_t i=0;i<item.stackVariants.size();++i) {
                const auto& variant = item.stackVariants[i];
                const auto label =
                    "Stack variant ["+std::to_string(i)+"]";

                table.row(
                    label.c_str(),
                    optionalId(variant.itemId)+" / amount "+
                    std::to_string(variant.amount));
            }

            actionSlots(table,"Inventory action",item.inventoryActions);
            actionSlots(table,"Ground action",item.groundActions);
            table.nativeRow("Value",item.value,12);
            table.nativeRow("Stackable",item.stackable,11);
            table.nativeRow("Members only",item.membersOnly,16);


        }

        if (categories.section(C::Storage,"Native storage")) {
            storage(state);
        }

        return true;
    }

    default:
        return false;
    }
}

} // namespace contextual
} // namespace eld::elforge
