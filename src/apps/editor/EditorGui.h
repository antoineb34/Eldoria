#pragma once

namespace eld::host { class SdlOpenGLContext; }

namespace eld::app::editor
{
    class EditorGui
    {
    public:
        explicit EditorGui(host::SdlOpenGLContext& host);
        ~EditorGui();

        EditorGui(const EditorGui&) = delete;
        EditorGui& operator=(const EditorGui&) = delete;

        bool processEvents();
        bool beginFrame();
        float deltaTime() const;
        void present();

    private:
        void shutdown() noexcept;

        host::SdlOpenGLContext& host_;
        bool platformReady_ = false;
        bool rendererReady_ = false;
    };
}
