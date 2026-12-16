#include "appearance/ItemAppearanceBuilder.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <string>

#include "appearance/ModelAssembly.h"

namespace eld::graphics {
namespace {

using assets::model::Model;

std::string lowerCopy(std::string value) {
  std::transform(
      value.begin(), value.end(), value.begin(),
      [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

  return value;
}

bool containsAny(const std::string &text,
                 std::initializer_list<const char *> needles) {
  return std::any_of(needles.begin(), needles.end(), [&](const char *needle) {
    return text.find(needle) != std::string::npos;
  });
}

// Identity-kit body part ids are the seven character-editor choices used by
// the classic client: head, jaw, torso, arms, hands, legs, feet. Male uses
// ids 0..6 and female uses 7..13.
enum class BodyPart : std::size_t {
  Head = 0,
  Jaw = 1,
  Torso = 2,
  Arms = 3,
  Hands = 4,
  Legs = 5,
  Feet = 6
};

using HiddenBodyParts = std::array<bool, 7>;

void hideWearPosition(HiddenBodyParts &hidden,
                      eld::item::ItemWearPosition position) {
  using eld::item::ItemWearPosition;

  switch (position) {
  case ItemWearPosition::Head:
    hidden[static_cast<std::size_t>(BodyPart::Head)] = true;
    break;
  case ItemWearPosition::Jaw:
    hidden[static_cast<std::size_t>(BodyPart::Jaw)] = true;
    break;
  case ItemWearPosition::Torso:
    hidden[static_cast<std::size_t>(BodyPart::Torso)] = true;
    break;
  case ItemWearPosition::Arms:
    hidden[static_cast<std::size_t>(BodyPart::Arms)] = true;
    break;
  case ItemWearPosition::Hands:
    hidden[static_cast<std::size_t>(BodyPart::Hands)] = true;
    break;
  case ItemWearPosition::Legs:
    hidden[static_cast<std::size_t>(BodyPart::Legs)] = true;
    break;
  case ItemWearPosition::Feet:
    hidden[static_cast<std::size_t>(BodyPart::Feet)] = true;
    break;
  default:
    break;
  }
}

HiddenBodyParts hiddenBodyParts(const eld::item::ItemDefinition &definition) {
  HiddenBodyParts hidden{};

  bool hasExactWearData = false;

  for (const std::optional<eld::item::ItemWearPosition> &position :
       {definition.wearPosition, definition.wearPosition2,
        definition.wearPosition3}) {
    if (!position.has_value()) {
      continue;
    }

    hasExactWearData = true;
    hideWearPosition(hidden, *position);
  }

  if (hasExactWearData) {
    return hidden;
  }

  // The stock 317 client cache does not carry the server's wearpos fields.
  // Fall back only for body-replacing garments; weapons, shields, capes and
  // ordinary hats are intentionally left as overlays. This keeps the
  // mannequin useful without pretending the missing server metadata exists.
  const std::string name = lowerCopy(definition.name);

  if (containsAny(name, {"platebody", "chainbody", "body", "robe top", "shirt",
                         "jacket"})) {
    hidden[static_cast<std::size_t>(BodyPart::Torso)] = true;
    hidden[static_cast<std::size_t>(BodyPart::Arms)] = true;
  }

  if (containsAny(name, {"platelegs", "legs", "trousers", "skirt", "chaps"})) {
    hidden[static_cast<std::size_t>(BodyPart::Legs)] = true;
  }

  if (containsAny(name, {"gloves", "gauntlets", "vambraces"})) {
    hidden[static_cast<std::size_t>(BodyPart::Hands)] = true;
  }

  if (containsAny(name, {"boots", "shoes"})) {
    hidden[static_cast<std::size_t>(BodyPart::Feet)] = true;
  }

  if (containsAny(name, {"full helm", "full helmet", "mask"})) {
    hidden[static_cast<std::size_t>(BodyPart::Head)] = true;
    hidden[static_cast<std::size_t>(BodyPart::Jaw)] = true;
  } else if (containsAny(name, {"hood"})) {
    hidden[static_cast<std::size_t>(BodyPart::Head)] = true;
  }

  return hidden;
}

void applyItemRecolors(eld::assets::model::Model& model, const eld::item::ItemDefinition& item) {
    for (auto& face : model.faces) {
        for (const auto& recolor : item.recolors) {
            if (face.color == recolor.source) {
                face.color = recolor.destination;
                break;
            }
        }
    }
}

void appendWornPart(Model& body, const Model& source, const item::ItemDefinition& item, std::int8_t offset) {
    auto part = source;
    if (offset != 0) {
        for (auto& vertex : part.vertices) vertex.y += offset;
    }
    applyItemRecolors(part, item);
    appendModelPart(body, part);
}

}

std::optional<eld::assets::model::Model> ItemAppearanceBuilder::buildInventory(
    const eld::item::ItemDefinition& item, const eld::assets::model::ModelStore& models) const {
    const auto source = item.inventoryModelId ? models.find(*item.inventoryModelId) : nullptr;
    if (!source) {
        return std::nullopt;
    }

    auto model = *source;
    for (auto& vertex : model.vertices) {
        vertex.x *= static_cast<float>(item.scaleX) / 128.0f;
        vertex.y *= static_cast<float>(item.scaleY) / 128.0f;
        vertex.z *= static_cast<float>(item.scaleZ) / 128.0f;
    }
    applyItemRecolors(model, item);
    return model;
}

bool ItemAppearanceBuilder::hasEquippedModel(const item::ItemDefinition& definition, AppearanceGender gender) const {
    const auto& ids = gender == AppearanceGender::Male ? definition.maleModelIds : definition.femaleModelIds;
    return std::ranges::any_of(ids, [](const auto& id) { return id.has_value(); });
}

std::optional<Model> ItemAppearanceBuilder::buildEquipped(
    const item::ItemDefinition& definition, AppearanceGender gender,
    const identity_kit::IdentityKitStore& kits, const assets::model::ModelStore& models) const {
    if (!hasEquippedModel(definition, gender)) return std::nullopt;
    auto body = PlayerAppearanceBuilder{}.buildDefault(kits, models, gender, hiddenBodyParts(definition));
    if (!body) return std::nullopt;

    const bool male = gender == AppearanceGender::Male;
    const auto& ids = male ? definition.maleModelIds : definition.femaleModelIds;
    const auto offset = male ? definition.maleModelOffset : definition.femaleModelOffset;
    bool attached = false;
    for (const auto id : ids) {
        if (!id) continue;
        if (const auto worn = models.find(*id)) {
            appendWornPart(*body, *worn, definition, offset);
            attached = true;
        }
    }
    return attached ? std::move(body) : std::nullopt;
}

std::optional<Model> ItemAppearanceBuilder::attachWornMale(
    const Model& body, const item::ItemDefinition& definition, const assets::model::ModelStore& models) const {
    auto appearance = body;
    bool attached = false;
    for (const auto id : definition.maleModelIds) {
        if (!id) continue;
        const auto worn = models.find(*id);
        if (!worn) return std::nullopt;
        appendWornPart(appearance, *worn, definition, definition.maleModelOffset);
        attached = true;
    }
    return attached ? std::optional{std::move(appearance)} : std::nullopt;
}

}
