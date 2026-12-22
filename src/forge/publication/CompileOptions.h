#pragma once

#include <nlohmann/json_fwd.hpp>
#include "graphics/image/ImageCompiler.h"
#include "graphics/model/ModelCompiler.h"

namespace eld::forge {

// Inspection, editor preview and delivery must interpret conversion consent identically.
graphics::ImageCompileOptions readImageOptions(const nlohmann::json& options);
graphics::ModelCompileOptions readModelOptions(const nlohmann::json& options);

}
