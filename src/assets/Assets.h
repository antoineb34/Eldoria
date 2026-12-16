#pragma once

#include <filesystem>
#include <memory>
#include <mutex>

#include "animation/AnimationFrameTable.h"
#include "animation/AnimationStore.h"
#include "archive/Archive.h"
#include "cache/Cache.h"
#include "definition/floor/FloorStore.h"
#include "font/FontStore.h"
#include "definition/identity_kit/IdentityKitStore.h"
#include "widget/WidgetStore.h"
#include "definition/item/ItemStore.h"
#include "definition/location/LocationStore.h"
#include "definition/message/MessageStore.h"
#include "definition/message_animation/MessageAnimationStore.h"
#include "midi/MidiStore.h"
#include "model/ModelStore.h"
#include "definition/npc/NpcStore.h"
#include "definition/parameter/ParameterStore.h"
#include "region/RegionStore.h"
#include "definition/sequence/SequenceStore.h"
#include "definition/spot_animation/SpotAnimationStore.h"
#include "image/sprite/SpriteStore.h"
#include "image/texture/TextureStore.h"
#include "definition/varbit/VarbitStore.h"
#include "definition/varp/VarpStore.h"

namespace eld::asset {

class Assets {

private:
    friend struct AssetsTestAccess;

    eld::cache::Cache cache_;
    std::shared_ptr<const eld::archive::Archive> definitionSnapshot_;
    std::mutex definitionRefreshMutex_;

public:
    explicit Assets(const std::filesystem::path& cachePath = "cache");

    // Share a fresh configuration snapshot across the twelve indexed Stores.
    void refreshDefinitions();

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
    eld::region::RegionStore regions;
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
