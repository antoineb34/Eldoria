add_library(eldoria_assets STATIC
    Assets.cpp
    animation/AnimationDecoder.cpp
    animation/AnimationStore.cpp
    animation/AnimationFrameTable.cpp
    content/animation/AnimationPresentationCatalog.cpp
    definition/widget/WidgetDecoder.cpp
    definition/widget/WidgetEncoder.cpp
    definition/widget/WidgetStore.cpp
    map/MapIndexDecoder.cpp
    map/MapIndexEncoder.cpp
    map/TerrainDecoder.cpp
    map/TerrainEncoder.cpp
    map/TerrainHeight.cpp
    map/LocationSpawnDecoder.cpp
    map/LocationSpawnEncoder.cpp
    region/RegionDecoder.cpp
    region/RegionEncoder.cpp
    region/RegionStore.cpp
    midi/MidiDecoder.cpp
    midi/MidiStore.cpp
    model/ModelDecoder.cpp
    model/ModelEncoder.cpp
    model/ModelStore.cpp
    font/FontDecoder.cpp
    font/FontStore.cpp
    definition/floor/FloorDecoder.cpp
    definition/floor/FloorEncoder.cpp
    definition/identity_kit/IdentityKitDecoder.cpp
    definition/identity_kit/IdentityKitEncoder.cpp
    definition/DefinitionArchive.cpp
    definition/DefinitionIndex.cpp
    definition/DefinitionWriter.cpp
    definition/location/LocationDecoder.cpp
    definition/location/LocationEncoder.cpp
    definition/npc/NpcDecoder.cpp
    definition/npc/NpcEncoder.cpp
    definition/item/ItemDecoder.cpp
    definition/item/ItemEncoder.cpp
    definition/sequence/SequenceDecoder.cpp
    definition/sequence/SequenceEncoder.cpp
    definition/spot_animation/SpotAnimationDecoder.cpp
    definition/spot_animation/SpotAnimationEncoder.cpp
    definition/varp/VarpDecoder.cpp
    definition/varp/VarpEncoder.cpp
    definition/varbit/VarbitDecoder.cpp
    definition/varbit/VarbitEncoder.cpp
    definition/parameter/ParameterDecoder.cpp
    definition/parameter/ParameterEncoder.cpp
    definition/message/MessageDecoder.cpp
    definition/message/MessageEncoder.cpp
    definition/message_animation/MessageAnimationDecoder.cpp
    definition/message_animation/MessageAnimationEncoder.cpp
    image/IndexedImageDecoder.cpp
    image/IndexedImageEncoder.cpp
    image/texture/TextureStore.cpp
    image/sprite/SpriteStore.cpp
    image/title/TitleStore.cpp
)

add_library(Eldoria::Assets ALIAS eldoria_assets)

target_include_directories(eldoria_assets PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/resources
    ${CMAKE_CURRENT_SOURCE_DIR}/content
)

target_link_libraries(eldoria_assets PUBLIC
    Eldoria::Storage
)

# Eldoria MIDI dependency

target_include_directories(
    eldoria_assets
    PRIVATE
        ${midifile_SOURCE_DIR}/include
)

target_link_libraries(
    eldoria_assets
    PRIVATE
        midifile
)
