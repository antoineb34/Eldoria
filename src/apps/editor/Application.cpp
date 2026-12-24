#include "Application.h"
#include "EditorGui.h"
#include "Workspace.h"

namespace eld::app::editor
{
    int run(host::SdlOpenGLContext& host, asset::Assets& assets)
    {
        EditorGui gui(host);
        Workspace workspace(assets);

        while (gui.processEvents())
        {
            if (!gui.beginFrame())
                continue;

            workspace.draw(gui.deltaTime());
            gui.present();
        }
        return 0;
    }
}
