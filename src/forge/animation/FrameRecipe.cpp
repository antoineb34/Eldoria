#include "animation/FrameRecipe.h"

#include "command/CommandCatalogue.h"
#include "command/RecipeJson.h"

namespace eld::forge::frame_recipe {
namespace {

using recipe::array;
using recipe::bad;
using recipe::Json;
using recipe::keys;
using recipe::number;

assets::animation::TransformType frameTransformType(const Json& value) {
    const auto type = number<std::uint8_t>(value);
    if (type > static_cast<std::uint8_t>(assets::animation::TransformType::Alpha)) {
        bad("Frame transform type must be between 0 and 5");
    }
    return static_cast<assets::animation::TransformType>(type);
}

std::vector<std::uint8_t> frameGroups(const Json& value) {
    if (!value.is_array() || value.size() > 255) {
        bad("A native animation slot may target at most 255 groups");
    }
    std::vector<std::uint8_t> groups;
    for (const auto& group : value) {
        groups.push_back(number<std::uint8_t>(group));
    }
    return groups;
}

}

animation::FrameTarget readTarget(const Json& value) {
    keys(value, {"type", "id"});
    animation::FrameTarget target;
    if (value.contains("id")) {
        target.fileId = number<std::uint16_t>(value.at("id"));
    }
    return target;
}

animation::FrameCommand readCommand(const Json& value, const std::string& type) {
    using namespace animation;
    CommandCatalogue::validateProperties("frame_set", type, value);
    const auto slot = [&] { return number<std::uint16_t>(value.at("slot")); };
    const auto id = [&] { return number<std::uint16_t>(value.at("id")); };
    const auto source = [&] { return number<std::uint16_t>(value.at("source")); };
    const auto delay = [&] { return number<std::uint8_t>(value.at("delay")); };
    if (type == "insert_slot") {
        return InsertSlot{slot(), {frameTransformType(value.at("transform_type")), frameGroups(value.at("groups"))}};
    }
    if (type == "remove_slot") {
        return RemoveSlot{slot()};
    }
    if (type == "set_transform_type") {
        return SetTransformType{slot(), frameTransformType(value.at("transform_type"))};
    }
    if (type == "assign_groups") {
        return AssignGroups{slot(), frameGroups(value.at("groups"))};
    }
    if (type == "create_frame") {
        return CreateFrame{id(), delay()};
    }
    if (type == "duplicate_frame") {
        return animation::DuplicateFrame{source(), id()};
    }
    if (type == "delete_frame") {
        return DeleteFrame{id()};
    }
    if (type == "set_delay") {
        return SetDelay{id(), delay()};
    }
    if (type == "copy_transforms") {
        return CopyTransforms{source(), number<std::uint16_t>(value.at("target"))};
    }
    if (type == "set_transform") {
        const auto& components = value.at("components");
        array(components, 3);
        return SetTransform{id(), {slot(), number<int>(components[0]), number<int>(components[1]), number<int>(components[2])}};
    }
    if (type == "remove_transform") {
        return RemoveTransform{id(), slot()};
    }
    bad("Unknown native animation command: " + type);
}
Json writeTarget(const animation::FrameTarget& target) {
    Json result{{"type", "frame_set"}};
    if (target.fileId) {
        result["id"] = *target.fileId;
    }
    return result;
}

Json writeCommand(const animation::FrameCommand& command) {
    using namespace animation;
    return std::visit([](const auto& value) -> Json {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, InsertSlot>) {
            return {{"type", "insert_slot"}, {"slot", value.slot}, {"groups", value.value.groups},
                    {"transform_type", static_cast<std::uint8_t>(value.value.type)}};
        } else if constexpr (std::is_same_v<T, RemoveSlot>) {
            return {{"type", "remove_slot"}, {"slot", value.slot}};
        } else if constexpr (std::is_same_v<T, SetTransformType>) {
            return {{"type", "set_transform_type"}, {"slot", value.slot}, {"transform_type", static_cast<std::uint8_t>(value.type)}};
        } else if constexpr (std::is_same_v<T, AssignGroups>) {
            return {{"type", "assign_groups"}, {"slot", value.slot}, {"groups", value.groups}};
        } else if constexpr (std::is_same_v<T, CreateFrame>) {
            return {{"type", "create_frame"}, {"id", value.id}, {"delay", value.delay}};
        } else if constexpr (std::is_same_v<T, animation::DuplicateFrame>) {
            return {{"type", "duplicate_frame"}, {"source", value.source}, {"id", value.id}};
        } else if constexpr (std::is_same_v<T, DeleteFrame>) {
            return {{"type", "delete_frame"}, {"id", value.id}};
        } else if constexpr (std::is_same_v<T, SetDelay>) {
            return {{"type", "set_delay"}, {"id", value.id}, {"delay", value.delay}};
        } else if constexpr (std::is_same_v<T, CopyTransforms>) {
            return {{"type", "copy_transforms"}, {"source", value.source}, {"target", value.target}};
        } else if constexpr (std::is_same_v<T, SetTransform>) {
            const auto& transform = value.transform;
            return {{"type", "set_transform"}, {"id", value.id}, {"slot", transform.slot},
                    {"components", {transform.x, transform.y, transform.z}}};
        } else {
            return {{"type", "remove_transform"}, {"id", value.id}, {"slot", value.slot}};
        }
    }, command);
}

}
