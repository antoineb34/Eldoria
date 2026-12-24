# Test migration manifest

The approved foundation is `86b561fc5812b249300e2eba493f63786f77f8e2`. This table assigns all 75 tracked test files. It uses their original paths so the owning agents can reconcile pending renames. The paths describe the next migration after both production topics are integrated. The [inherited inventory](inherited-tests.json) lists every discovered case and the original tags.

| Existing file | Intended destination | Ownership and split |
| --- | --- | --- |
| `tests/CMakeLists.txt` | `tests/CMakeLists.txt` | Retain the test root and register the destination suites. |
| `tests/assets/AnimationDefinitionCodecTests.cpp` | `tests/assets/animation/AnimationDefinitionCodecTests.cpp` |  |
| `tests/assets/AssetsTests.cpp` | `tests/{assets/definition,integration}/` | Keep definition lookup, configuration edits, and widget publication in Assets. Move “Assets wires native Stores and shares one immutable definition archive” and “Assets refreshes all indexed Stores from one native configuration snapshot” to Integration. |
| `tests/assets/CMakeLists.txt` | `tests/assets/{animation,definition,image,model,region}/CMakeLists.txt` | Split registrations by test ownership. Move the existing architecture check registration too. |
| `tests/assets/CheckAssetDependencies.cmake` | `tests/architecture/CheckAssetDependencies.cmake` |  |
| `tests/assets/DefinitionCodecTests.cpp` | `tests/assets/definition/DefinitionCodecTests.cpp` |  |
| `tests/assets/DefinitionIndexTests.cpp` | `tests/assets/definition/DefinitionIndexTests.cpp` |  |
| `tests/assets/DefinitionWriterTests.cpp` | `tests/assets/definition/DefinitionWriterTests.cpp` |  |
| `tests/assets/FloorAuthoringTests.cpp` | `tests/assets/definition/FloorAuthoringTests.cpp` |  |
| `tests/assets/FrameTests.cpp` | `tests/assets/animation/FrameTests.cpp` |  |
| `tests/assets/IndexedImageTests.cpp` | `tests/{assets/image,graphics/image}/` | Move both PNG tests, both “Exact image compilation” tests, and “JPEG reader and compiler reject malformed or unrepresentable inputs with categories” to Graphics. Keep native image, shared-index, texture corpus, and sprite/title corpus tests in Assets. |
| `tests/assets/LocationDefinitionTests.cpp` | `tests/assets/definition/LocationDefinitionTests.cpp` |  |
| `tests/assets/LocationEncoderTests.cpp` | `tests/assets/definition/LocationEncoderTests.cpp` |  |
| `tests/assets/ModelEncoderTests.cpp` | `tests/assets/model/ModelEncoderTests.cpp` |  |
| `tests/assets/RegionStoreTests.cpp` | `tests/assets/region/RegionStoreTests.cpp` |  |
| `tests/assets/TextureStoreTests.cpp` | `tests/assets/image/TextureStoreTests.cpp` |  |
| `tests/binary/ByteUtilitiesTests.cpp` | `tests/binary/ByteUtilitiesTests.cpp` |  |
| `tests/binary/CMakeLists.txt` | `tests/binary/CMakeLists.txt` |  |
| `tests/binary/CompressionTests.cpp` | `tests/binary/CompressionTests.cpp` |  |
| `tests/forge/CMakeLists.txt` | `tests/forge/CMakeLists.txt` |  |
| `tests/forge/DefinitionForgeTests.cpp` | `tests/forge/DefinitionForgeTests.cpp` |  |
| `tests/forge/FrameEditingTests.cpp` | `tests/forge/FrameEditingTests.cpp` |  |
| `tests/forge/ImageForgeTests.cpp` | `tests/forge/ImageForgeTests.cpp` |  |
| `tests/forge/ModelForgeTests.cpp` | `tests/forge/ModelForgeTests.cpp` |  |
| `tests/gameplay-network/CMakeLists.txt` | `tests/{apps/elserver,protocol,integration}/CMakeLists.txt` | Split the mixed binary and retain the paired-replay Python registration in Integration. |
| `tests/gameplay-network/CombatPacketTests.cpp` | `tests/{protocol,integration}/` | Protocol owns the melee request, combat tick structure/validation and incomplete tick, frame budget, and negotiated skilling snapshot cases. Integration owns “Skilling paired complete ticks publish one Copper and fire lifecycle and award Ashes once” and “Private combined profile carries woodcutting, Goblin generations and Copper on both complete ticks”. |
| `tests/gameplay-network/GameplayIngressTests.cpp` | `tests/apps/elserver/GameplayIngressTests.cpp` |  |
| `tests/gameplay-network/GameplayPacketTests.cpp` | `tests/protocol/GameplayPacketTests.cpp` |  |
| `tests/gameplay-network/GameplaySessionTests.cpp` | `tests/integration/GameplaySessionTests.cpp` |  |
| `tests/render/AnimationTests.cpp` | `tests/graphics/animation/AnimationTests.cpp` |  |
| `tests/render/CMakeLists.txt` | `tests/{render,visual,graphics,apps,benchmarks}/CMakeLists.txt` | Split registrations following the case assignments in this table. |
| `tests/render/GenericAnimationTests.cpp` | `tests/graphics/animation/GenericAnimationTests.cpp` |  |
| `tests/render/GroundPileRenderTests.cpp` | `tests/visual/GroundPileRenderTests.cpp` |  |
| `tests/render/MapViewTests.cpp` | `tests/{graphics,apps/elforge}/` | Graphics owns “Region builder preserves terrain source layers and native picking ordinals”. ElForge owns the plane/decoration/ordinal preview case. |
| `tests/render/ModelDocumentTests.cpp` | `tests/graphics/model/ModelDocumentTests.cpp` |  |
| `tests/render/ModelInterchangeTests.cpp` | `tests/{graphics/model,integration}/` | Move “GLB authors a native model that cold reads, builds, renders and updates” to Integration. Graphics owns the GLB/OBJ and native compilation cases. |
| `tests/render/NpcSceneTests.cpp` | `tests/apps/elclient/NpcSceneTests.cpp` |  |
| `tests/render/OverlayRaycastFixture.cpp` | `tests/visual/OverlayRaycastFixture.cpp` |  |
| `tests/render/OverlayVisualFixture.cpp` | `tests/visual/OverlayVisualFixture.cpp` |  |
| `tests/render/PoseTests.cpp` | `tests/{render,visual,benchmarks}/` | Render owns “Poses validate their binding and deform software and transparent picking consistently”. Visual owns the two OpenGL correctness cases. Benchmarks owns “Measure weighted OpenGL and CPU reference deformation”. |
| `tests/render/RenderResourceTests.cpp` | `tests/{render,graphics/model,graphics/image}/` | Move “The model library shares native IDs and publishes transient models independently” to Graphics Model. Move “Texture libraries share live native textures and rebuild expired textures” to Graphics Image. Keep publication validation, ownership, and software render sampling in Render. |
| `tests/render/TextureUploadTests.cpp` | `tests/visual/TextureUploadTests.cpp` |  |
| `tests/runtime/CMakeLists.txt` | `tests/{apps,game,integration,network,protocol}/CMakeLists.txt` | Split network/packet, server, client/movement, gameplay, and interface registrations. |
| `tests/runtime/ClassicInterfaceTests.cpp` | `tests/apps/elclient/ClassicInterfaceTests.cpp` |  |
| `tests/runtime/ClassicMinimapTests.cpp` | `tests/apps/elclient/ClassicMinimapTests.cpp` |  |
| `tests/runtime/ClientSessionTests.cpp` | `tests/integration/ClientSessionTests.cpp` |  |
| `tests/runtime/CombatFixture.h` | `tests/support/CombatFixture.h` |  |
| `tests/runtime/DamageHitsplatTests.cpp` | `tests/apps/elclient/DamageHitsplatTests.cpp` |  |
| `tests/runtime/EquipmentTests.cpp` | `tests/game/EquipmentTests.cpp` |  |
| `tests/runtime/FiremakingTests.cpp` | `tests/game/FiremakingTests.cpp` |  |
| `tests/runtime/GameplayFixture.h` | `tests/support/GameplayFixture.h` |  |
| `tests/runtime/GroundItemTests.cpp` | `tests/game/GroundItemTests.cpp` |  |
| `tests/runtime/LootTests.cpp` | `tests/game/LootTests.cpp` |  |
| `tests/runtime/MeleeTests.cpp` | `tests/game/MeleeTests.cpp` |  |
| `tests/runtime/MultiplayerServerTests.cpp` | `tests/apps/elserver/MultiplayerServerTests.cpp` |  |
| `tests/runtime/NpcTests.cpp` | `tests/game/NpcTests.cpp` |  |
| `tests/runtime/OnlineMovementTests.cpp` | `tests/apps/elclient/OnlineMovementTests.cpp` |  |
| `tests/runtime/ProtocolTests.cpp` | `tests/{network,protocol}/` | Move “TCP frame decoder handles each split point and coalesced frames” to Network. Protocol owns the other three packet cases. |
| `tests/runtime/TcpSessionTests.cpp` | `tests/network/TcpSessionTests.cpp` |  |
| `tests/runtime/WoodcuttingTests.cpp` | `tests/game/WoodcuttingTests.cpp` |  |
| `tests/spatial/CMakeLists.txt` | `tests/{apps/elclient,assets/region,forge,graphics,integration,protocol,render,world}/CMakeLists.txt` | Split the spatial test target and keep the native qualification bridge available to Integration. |
| `tests/spatial/ClassicMinimapMapTests.cpp` | `tests/apps/elclient/ClassicMinimapMapTests.cpp` |  |
| `tests/spatial/NativeMapCodecTests.cpp` | `tests/assets/region/NativeMapCodecTests.cpp` |  |
| `tests/spatial/PlacementEditorTests.cpp` | `tests/{apps/elclient,assets/region,forge,integration,world}/` | World owns the shared placement definitions and RegionLoader cases. Assets owns native scenery encoding. ElClient owns terrain stroke dabs. Integration owns grouping metadata native readback and shared terrain/scenery publication. Forge owns seam collision, building selection rollback, and named placement groups. |
| `tests/spatial/RegionCodecFixture.h` | `tests/support/RegionCodecFixture.h` |  |
| `tests/spatial/RegionCorpusTests.cpp` | `tests/assets/region/RegionCorpusTests.cpp` |  |
| `tests/spatial/ScenePickingTests.cpp` | `tests/{graphics,render}/` | Graphics owns static vertex compaction and batched same-definition placements. Render owns the rendered depth and visibility/clip/alpha picking cases. |
| `tests/spatial/SpatialConventionTests.cpp` | `tests/{apps/elclient,graphics,protocol,render,world}/` | World owns compass, native wall turns, region seam collision, and cache decode/region lookup. ElClient owns offline walk destination and upper-plane movement. Protocol owns wire tiles. Graphics owns native model facing and terrain picking against bridge decks/seams. Render owns camera-rotation and forward-depth picking. |
| `tests/spatial/TerrainAuthoringTests.cpp` | `tests/{forge,integration,world}/` | World owns RegionLoader and WorldStreamer. Integration owns the authored four-region corner, native paint and clipping, real terrain/scenery publication, and World 005. Forge owns all other terrain edits and recipe cases. |
| `tests/spatial/TerrainCodecTests.cpp` | `tests/assets/region/TerrainCodecTests.cpp` |  |
| `tests/storage/archive/ArchiveTests.cpp` | `tests/storage/archive/ArchiveTests.cpp` |  |
| `tests/storage/archive/ArchiveWriterTests.cpp` | `tests/storage/archive/ArchiveWriterTests.cpp` |  |
| `tests/storage/archive/CMakeLists.txt` | `tests/storage/archive/CMakeLists.txt` |  |
| `tests/storage/cache/CMakeLists.txt` | `tests/storage/cache/CMakeLists.txt` |  |
| `tests/storage/cache/CacheSmokeTests.cpp` | `tests/storage/cache/CacheSmokeTests.cpp` |  |

The `Static scenery registration checks` and `Skilling paired relay socket-free checks` CTest registrations are integration checks. Keep their Python implementations with the corresponding tools. The World 005 readback remains an independent qualification stage.
