#pragma once

#include <filesystem>
#include <optional>
#include <variant>

#include "assets/model/Model.h"

namespace eld::forge {

struct StoredModel {
    assets::model::ModelId id;
    bool operator==(const StoredModel&) const = default;
};

struct NewModel {
    bool operator==(const NewModel&) const = default;
};

struct ImportedModel {
    std::filesystem::path file;
    std::optional<assets::model::ModelId> replace;
    bool operator==(const ImportedModel&) const = default;
};

struct FittedModel {
    assets::model::ModelId source;
    assets::model::ModelId reference;
    bool operator==(const FittedModel&) const = default;
};

using ModelTarget = std::variant<StoredModel, NewModel, ImportedModel, FittedModel>;

}
