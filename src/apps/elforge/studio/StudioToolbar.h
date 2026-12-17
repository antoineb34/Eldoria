#pragma once

#include "editor/EditorSession.h"

namespace eld::studio {

struct ToolbarActions {
    bool play = false;
    bool undo = false;
    bool redo = false;
};

ToolbarActions renderStudioToolbar(EditorSession& session, bool compact = false);

}
