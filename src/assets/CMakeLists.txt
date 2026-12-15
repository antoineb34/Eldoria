add_library(eldoria_assets STATIC
    Assets.cpp
    animation/AnimationDecoder.cpp
    animation/AnimationEncoder.cpp
    animation/AnimationStore.cpp
    animation/AnimationFrameTable.cpp
    content/animation/AnimationPresentationCatalog.cpp
    interface/WidgetDecoder.cpp
    interface/WidgetAssembler.cpp
    interface/WidgetStore.cpp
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
    image/ImageDecoder.cpp
    title/TitleStore.cpp
    font/FontDecoder.cpp
    font/FontStore.cpp
    floor/FloorDecoder.cpp
    floor/FloorStore.cpp
    identity_kit/IdentityKitDecoder.cpp
    identity_kit/IdentityKitStore.cpp
    content/definition/DefinitionIndex.cpp
    content/definition/DefinitionWriter.cpp
    location/LocationDecoder.cpp
    location/LocationEncoder.cpp
    location/LocationStore.cpp
    npc/NpcDecoder.cpp
    npc/NpcStore.cpp
    item/ItemDecoder.cpp
    item/ItemStore.cpp
    sequence/SequenceDecoder.cpp
    sequence/SequenceEncoder.cpp
    sequence/SequenceAssembler.cpp
    sequence/SequenceStore.cpp
    spot_animation/SpotAnimationDecoder.cpp
    spot_animation/SpotAnimationEncoder.cpp
    spot_animation/SpotAnimationAssembler.cpp
    spot_animation/SpotAnimationStore.cpp
    varp/VarpDecoder.cpp
    varp/VarpStore.cpp
    varbit/VarbitDecoder.cpp
    varbit/VarbitStore.cpp
    parameter/ParameterDecoder.cpp
    parameter/ParameterStore.cpp
    message/MessageDecoder.cpp
    message/MessageStore.cpp
    message_animation/MessageAnimationDecoder.cpp
    message_animation/MessageAnimationEncoder.cpp
    message_animation/MessageAnimationStore.cpp
    texture/TextureStore.cpp
    sprite/SpriteAssembler.cpp
    sprite/SpriteStore.cpp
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
