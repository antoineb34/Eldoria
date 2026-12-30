#pragma once

#include <string>
#include <utility>

namespace eld::platform { struct Input; }

namespace eld::app::editor
{
    // One independent editing or playtest session. Each type owns its own views.
    class Workspace
    {
    public:
        virtual ~Workspace() = default;

        const std::string& title() const { return title_; }
        bool closed() const { return closed_; }
        void close() { closed_ = true; }

        virtual void draw(float deltaTime, const platform::Input& input) = 0;
        virtual void releaseInput() = 0;

    protected:
        explicit Workspace(std::string title) : title_(std::move(title)) {}

    private:
        std::string title_;
        bool closed_ = false;
    };
}
