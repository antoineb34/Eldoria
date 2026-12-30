#include "OpenGL.h"

#include <imgui_impl_opengl3.h>
#include <stdexcept>

namespace eld::ui::backend
{
    OpenGL::OpenGL()
    {
        if (!ImGui_ImplOpenGL3_Init("#version 330 core"))
            throw std::runtime_error("Could not initialize the ImGui OpenGL backend");
    }

    OpenGL::~OpenGL()
    {
        ImGui_ImplOpenGL3_Shutdown();
    }

    void OpenGL::beginFrame()
    {
        ImGui_ImplOpenGL3_NewFrame();
    }

    void OpenGL::draw(ImDrawData* data)
    {
        ImGui_ImplOpenGL3_RenderDrawData(data);
    }
}
