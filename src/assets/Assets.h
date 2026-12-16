#pragma once

#include <filesystem>
#include <memory>

#include "animation/AnimationFrameTable.h"
#include "animation/AnimationStore.h"
#include "archive/Archive.h"
#include "cache/Cache.h"
#include "floor/FloorStore.h"
#include "font/FontStore.h"
#include "identity_kit/IdentityKitStore.h"
#include "interface/WidgetStore.h"
#include "item/ItemStore.h"
#include "location/LocationStore.h"
#include "message/MessageStore.h"
#include "message_animation/MessageAnimationStore.h"
#include "midi/MidiStore.h"
#include "model/ModelStore.h"
#include "npc/NpcStore.h"
#include "parameter/ParameterStore.h"
#include "region/RegionStore.h"
#include "sequence/SequenceStore.h"
#include "spot_animation/SpotAnimationStore.h"
#include "image/sprite/SpriteStore.h"
#include "image/texture/TextureStore.h"
#include "varbit/VarbitStore.h"
#include "varp/VarpStore.h"

namespace eld::asset {

class Assets {

private:
    friend struct AssetsTestAccess;

    eld::cache::Cache cache_;
    std::shared_ptr<const eld::archive::Archive> definitionArchive_;

public:
    explicit Assets(const std::filesystem::path& cachePath = "cache");

    // Stores and lookup tables retain references to other members.
    Assets(const Assets&) = delete;
    Assets& operator=(const Assets&) = delete;
    Assets(Assets&&) = delete;
    Assets& operator=(Assets&&) = delete;

    eld::animation::AnimationStore animations;
    eld::animation::AnimationFrameTable animationFrames;
    eld::floor::FloorStore floors;
    eld::font::FontStore fonts;
    eld::identity_kit::IdentityKitStore identityKits;
    eld::item::ItemStore items;
    eld::location::LocationStore locations;
    eld::assets::region::RegionStore regions;
    eld::message_animation::MessageAnimationStore messageAnimations;
    eld::message::MessageStore messages;
    eld::midi::MidiStore midi;
    eld::assets::image::TextureStore textures;
    eld::assets::model::ModelStore models;
    eld::npc::NpcStore npcs;
    eld::parameter::ParameterStore parameters;
    eld::sequence::SequenceStore sequences;
    eld::spot_animation::SpotAnimationStore spotAnimations;
    eld::assets::image::SpriteStore sprites;
    eld::varbit::VarbitStore varbits;
    eld::varp::VarpStore varps;
    eld::interface::WidgetStore widgets;
};

}
