#pragma once

namespace eld::asset { class Assets; }
namespace eld::render { class Renderer; }

namespace eld::app::editor
{
    int run(render::Renderer& renderer, asset::Assets& assets);
}
