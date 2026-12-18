#pragma once

#include <cstdint>
#include <optional>
#include <vector>
#include <algorithm>

namespace eld::studio {

enum class Workspace {
    Modeling,
    Materials,
    Animation,
    World,
    Assets,
    Gameplay,
    Agents
};

enum class Tool {
    Select,
    Move,
    Rotate,
    Place,
    Sculpt,
    Paint,
    Erase
};

struct ObjectSelection {
    std::uint16_t region;
    std::uint64_t placement;

    bool operator==(const ObjectSelection&) const = default;
};

struct EditorSession {
    Workspace workspace = Workspace::Modeling;
    Tool tool = Tool::Select;

    std::vector<ObjectSelection> selection;
    std::optional<std::uint16_t> activeRegion;
    std::optional<std::uint16_t> placementAsset;

    int plane = 0;
    int rotation = 0;

    bool diagnostics = false;
    bool assetLibrary = true;
    bool inspector = true;

    void activate(Workspace next) {
        if (workspace == next)
            return;

        workspace = next;
        tool = Tool::Select;
        selection.clear();
    }

    void activate(Tool next) {
        tool = next;
    }

    void select(ObjectSelection object, bool additive = false) {
        if (!additive) {
            selection.assign(1, object);
            return;
        }

        const auto found = std::find(
            selection.begin(), selection.end(), object);

        if (found == selection.end())
            selection.push_back(object);
        else
            selection.erase(found);
    }

    void cancel() {
        tool = Tool::Select;
        selection.clear();
    }
};

}
