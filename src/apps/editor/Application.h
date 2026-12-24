#pragma once

namespace eld::asset { class Assets; }
namespace eld::host { class SdlOpenGLContext; }

namespace eld::app::editor
{
    int run(host::SdlOpenGLContext& host, asset::Assets& assets);
}
