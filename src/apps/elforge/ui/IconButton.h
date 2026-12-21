#pragma once

#include <imgui.h>

namespace eld::elforge::ui {

enum class Icon {
    Play,
    Pause,
    StepBackward,
    StepForward,
    ChevronLeft,
    ChevronRight,

    Move,
    Rotate,
    Scale,
    Grid,
    Focus,

    Info,
    Download,
    Restart,
    Geometry,
    Materials,
    Storage,
    Diagnostics,
    Identity,
    Interaction,
    Surface,
    Edges,
    Vertices,
    Normals,
    Bounds,
    Image,
    Copy,
    SelectAll,
    Animation,
    Collision,
    Gameplay,
    Appearance,
    ByteRange,
    Structure,
    AssetGrid,
    AssetComposition,
    Undo, Redo, Erase, Plus, Dock, Axes, Orbit, Home
};

bool iconButton(
    const char* id,
    Icon icon,
    const char* tooltip,
    ImVec2 size = ImVec2(30.0f, 28.0f),
    bool selected = false
);

}
