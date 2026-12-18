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
            table.row("Name",npc.name);
            table.row("Combat level",optionalId(npc.combatLevel));
            table.row("Description",npc.description);
            table.row("Rotation speed",npc.rotationSpeed);
            table.row("Render priority",npc.renderPriority);
            table.row("Head icon",optionalId(npc.headIconId));
            table.row("Size",npc.size);
        }

        if (categories.section(C::Appearance,"Appearance")) {
            {
                PropertyTable table("NpcAppearance");
                referenceList(table,"Head models",npc.headModelIds);
                referenceList(table,"Additional models",npc.additionalModelIds);
                recolorList(table,npc.recolors);
                table.row("Ambient",npc.ambient);
                table.row("Contrast",npc.contrast);
                table.row("Scale X",npc.scaleX);
                table.row("Scale Y",npc.scaleY);

                for (std::size_t i=0;i<npc.modelIds.size();++i) {
                    const auto label="Model "+std::to_string(i+1);
                    table.row(label.c_str(),npc.modelIds[i]);
                }
            }

            geometry(state);
        }

        if (categories.section(C::Animation,"Animation references")) {
            PropertyTable table("NpcAnimation");
            table.row("Idle sequence",optionalId(npc.idleAnimationId));
            table.row("Turn around",optionalId(npc.turnAroundAnimationId));
            table.row("Turn right",optionalId(npc.turnRightAnimationId));
            table.row("Turn left",optionalId(npc.turnLeftAnimationId));
            table.row("Walk sequence",optionalId(npc.walkAnimationId));
        }

        if (categories.section(C::Gameplay,"Gameplay")) {
            PropertyTable table("NpcGameplay");
            table.row("Minimap",npc.visibleOnMinimap);
            table.row("Clickable",npc.clickable);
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
            table.row("Description",loc.description);
            table.row("Name",loc.name);
            table.row("Width",loc.width);
            table.row("Length",loc.length);
        }

        if (categories.section(C::Appearance,"Appearance")) {
            {
                PropertyTable table("LocAppearance");
                recolorList(table,loc.recolors);
                table.row("Ambient",loc.ambient);
                table.row("Contrast",loc.contrast);
                table.row("Rotated",loc.rotated);
                table.row("Non-flat shading",loc.nonFlatShading);
                table.row("Casts shadow",loc.castsShadow);
                table.row("Map scene",optionalId(loc.mapSceneId));
                table.row("Map function",optionalId(loc.mapFunctionId));
                table.row("Scale X",loc.scaleX);
                table.row("Scale Y",loc.scaleY);
                table.row("Scale Z",loc.scaleZ);
                table.row("Offset X",loc.offsetX);
                table.row("Offset Y",loc.offsetY);
                table.row("Offset Z",loc.offsetZ);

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
            table.row("Sequence",optionalId(loc.animationId));
        }

        if (categories.section(C::Collision,"Collision")) {
            PropertyTable table("LocCollision");
            table.row("Contoured ground",loc.contouredGround);
            table.row("Model clipped",loc.modelClipped);
            table.row("Obstructs ground",loc.obstructsGround);
            table.row("Hollow",loc.hollow);
            table.row("Surroundings",loc.surroundings);
            table.row("Decoration displacement",loc.decorDisplacement);
            table.row("Support items",optionalId(loc.supportItems));
            table.row("Solid",loc.solid);
            table.row("Impenetrable",loc.impenetrable);
            table.row("Width",loc.width);
            table.row("Length",loc.length);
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
            table.row("Description",item.description);
            table.row("Name",item.name);
        }

        if (categories.section(C::Appearance,"Appearance")) {
            {
                PropertyTable table("ItemAppearance");
                table.row("Inventory model",optionalId(item.inventoryModelId));
                referenceList(table,"Male models",item.maleModelIds);
                referenceList(table,"Female models",item.femaleModelIds);
                referenceList(table,"Male head models",item.maleHeadModelIds);
                referenceList(table,"Female head models",item.femaleHeadModelIds);
                recolorList(table,item.recolors);

                table.row("Male model offset",item.maleModelOffset);
                table.row("Female model offset",item.femaleModelOffset);

                table.row("Scale X",item.scaleX);
                table.row("Scale Y",item.scaleY);
                table.row("Scale Z",item.scaleZ);
                table.row("Ambient",item.ambient);
                table.row("Contrast",item.contrast);
                table.row("Zoom",item.zoom);
                table.row("Rotation X",item.rotationX);
                table.row("Rotation Y",item.rotationY);
                table.row("Rotation Z",item.rotationZ);
                table.row("Offset X",item.offsetX);
                table.row("Offset Y",item.offsetY);
            }

            geometry(state);
        }

        if (categories.section(C::Gameplay,"Gameplay")) {
            PropertyTable table("ItemGameplay");
            table.row("Team",item.team);
            table.row("Opcode 10",optionalId(item.opcode10Value));
            table.row("Note item",optionalId(item.noteItemId));
            table.row("Note template",optionalId(item.noteTemplateId));

            const auto wear = [](const auto& slot) {
                return slot
                    ? std::to_string(static_cast<int>(*slot))
                    : std::string("None");
            };

            table.row("Wear position",wear(item.wearPosition));
            table.row("Wear position 2",wear(item.wearPosition2));
            table.row("Wear position 3",wear(item.wearPosition3));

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
            table.row("Value",item.value);
            table.row("Stackable",item.stackable);
            table.row("Members only",item.membersOnly);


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
