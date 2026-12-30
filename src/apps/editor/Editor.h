#pragma once

#include "automation/Automation.h"
#include "project/Project.h"
#include "ui/EditorLayout.h"
#include "workspace/Workspace.h"

#include <memory>
#include <vector>

namespace eld::app::editor
{
    class Editor
    {
    public:
        Editor();

        void openWorkspace(std::unique_ptr<Workspace> workspace);
        void closeWorkspace(Workspace& workspace);
        void focusWorkspace(Workspace& workspace);

    private:
        std::unique_ptr<Project> project_;

        std::vector<std::unique_ptr<Workspace>> workspaces_;

        EditorLayout layout_;
        Automation automation_;
    };
}
