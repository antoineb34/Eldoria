#pragma once

#include <memory>
#include <nlohmann/json_fwd.hpp>

#include "definition/DefinitionCommand.h"
#include "graphics/appearance/NpcAppearanceBuilder.h"

namespace eld::render { struct Model; }

namespace eld::cache { class Cache; }

namespace eld::forge::live {

std::shared_ptr<const render::Model> projectAppearance(
    const cache::Cache& cache, const DefinitionDraft& definition,
    const graphics::NpcModelOverrides& overrides = {});

// The caller selects and retains the source, committed or working snapshot.
nlohmann::json inspectProjectAssets(const cache::Cache& cache, const nlohmann::json& request);

}
