#pragma once

#include <memory>
#include <nlohmann/json_fwd.hpp>

#include "definition/DefinitionCommand.h"
#include "graphics/appearance/NpcAppearanceBuilder.h"

namespace eld::render { struct RenderModel; }

namespace eld::cache { class Cache; }

namespace eld::forge::live {

std::shared_ptr<const render::RenderModel> projectAppearance(
    const cache::Cache& cache, const DefinitionDraft& definition,
    const graphics::NpcModelOverrides& overrides = {});

// The caller selects and retains the source, committed or working snapshot.
nlohmann::json inspectProjectAssets(const cache::Cache& cache, const nlohmann::json& request);

}
