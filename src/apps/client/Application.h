#pragma once

namespace eld { class Host; }
namespace eld::runtime { class Runtime; }

namespace eld::app::client
{
    int run(Host& host, runtime::Runtime& runtime);
}
