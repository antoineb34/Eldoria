#pragma once

namespace eld::asset { class Assets; }
namespace eld::platform { class Window; }

namespace eld::app::editor
{
    int run(platform::Window& window, asset::Assets& assets);
}
