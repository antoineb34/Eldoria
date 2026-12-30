#pragma once

#include <cstdint>
#include <string>
#include <utility>

namespace eld::platform { struct Input; }
namespace eld::render { class Renderer; }

namespace eld::app::editor
{
    class Workspace
    {
    public:
        using Id = std::uint64_t;

        virtual ~Workspace() = default;

        Workspace(const Workspace&) = delete;
        Workspace& operator=(const Workspace&) = delete;

        Id id() const { return id_; }
        const std::string& title() const { return title_; }

        bool closed() const { return closed_; }
        void close() { closed_ = true; }

        virtual void handleInput(const platform::Input& input) = 0;
        virtual void releaseInput() = 0;
        virtual void update(float deltaTime) = 0;
        virtual void render(render::Renderer& renderer) = 0;

    protected:
        Workspace(Id id, std::string title)
            : id_(id), title_(std::move(title))
        {
        }

    private:
        Id id_;
        std::string title_;
        bool closed_ = false;
    };
}
