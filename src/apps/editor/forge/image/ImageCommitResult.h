#pragma once

#include <optional>
#include <vector>
#include "image/ImageTarget.h"

namespace eld::forge {

struct ImageCommitResult {
    ImageTarget identity;
    bool storeRefreshed;
    std::optional<assets::image::TextureId> invalidateTexture;
    std::vector<std::string> rebuild;
};

}
