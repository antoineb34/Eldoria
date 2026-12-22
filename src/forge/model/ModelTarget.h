#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "assets/model/Model.h"

namespace eld::forge {

struct StagedInput;

struct StoredModel {
    assets::model::ModelId id;
    bool operator==(const StoredModel&) const = default;
};

struct NewModel {
    // A copy keeps its own immutable starting payload, independent of the
    // source model ID and of later edits to that model.
    std::optional<std::vector<std::uint8_t>> sourceNative;

    static NewModel copyOf(const assets::model::Model& model);
    static NewModel fromNativeHex(std::string_view encoded);
    bool operator==(const NewModel&) const = default;
};

std::string nativeModelHex(const assets::model::Model& model);
std::string nativeModelHex(std::span<const std::uint8_t> payload);

struct ImportedModel {
    std::filesystem::path file;
    std::optional<assets::model::ModelId> replace;
    std::shared_ptr<const StagedInput> input{};
    bool operator==(const ImportedModel& other) const;
};

struct FittedModel {
    assets::model::ModelId source;
    assets::model::ModelId reference;
    bool operator==(const FittedModel&) const = default;
};

using ModelTarget = std::variant<StoredModel, NewModel, ImportedModel, FittedModel>;

}
