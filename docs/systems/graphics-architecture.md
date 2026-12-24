# Graphics model, appearance, and region boundaries

Graphics turns native asset Models and constructed World Regions into immutable render resources. It also owns `ModelDocument`, the editable polygonal representation shared with Forge. Assets retains the native model and Render retains `render::Model`.

## Model construction and interchange

- [Model](../../src/graphics/model/) contains the document builder, native compiler, render builder, and sharing library. `ModelAttributes` contains the existing coordinate, color, alpha, and UV conversions. `ModelBuilderDocument.cpp` implements direct editable previews through `ModelBuilder`.
- [Document](../../src/graphics/model/document/) contains editable nodes, meshes, materials, skins, and animation clips. `Types.h` provides stable IDs and shading modes. Native texture bases, priorities, skin groups, and packed colors retain their existing meaning through editing and compilation.
- [Format](../../src/graphics/model/format/) contains `GlbReader`, `ObjReader`, and `ObjWriter`. Forge chooses a reader from the import path extension. The export command uses `ObjWriter` and retains `--geometry-only`. The readers share categorized `ModelReadError` and bounded file loading. Export remains geometry-only OBJ when explicitly authorized for documents that carry unsupported attributes. GLB export and MTL interchange remain unsupported.

[Model compilation and Forge workflow](native-model-authoring.md)

## Native appearances and playback

[Appearance](../../src/graphics/appearance/) assembles native models using asset definitions. `appendModelPart` offsets face indices and texture basis references while retaining native attribute values and order. Animated parts keep their original vertices and skin labels.

- `ItemAppearanceBuilder` prepares inventory, worn runtime, and equipped inspector appearances. Runtime attachment requires its declared worn parts. The inspector retains its body-part fallback and can use the equipment models it finds.
- `NpcAppearanceBuilder` applies the existing native scale and recolors. Definition sequence bindings remain with their callers.
- `PlayerAppearanceBuilder` shares identity-kit choice, recoloring, and body assembly between ElClient and ElForge. A selected `shared_ptr<const IdentityKitDefinition>` keeps its definition alive while the model parts are read, including after a Store refresh.
- `LocationAppearanceBuilder` prepares rotated definition variants and retains its variant and missing-model counters. The inspector keeps its native model fallback and floating-point preview scaling. Region placement supplies hillskew for contoured geometry and leaves that geometry outside the definition variant cache.

[Graphics animation](../../src/graphics/animation/) builds and samples animations and applies native deformation. ElClient's `PlayerActionPresentation` owns activity bindings, server-tick age, wraparound, facing, and grounding. The CPU path uses project-owned animation bindings through `AnimationPresentationCatalog`. The content catalog and provenance stay with the applications.

## Regions and minimaps

[RegionBuilder](../../src/graphics/region/) composes `TerrainBuilder`, location placement, and static batching. `TerrainLighting` owns classic palette, modulation, and lighting calculations. `TerrainShape` owns classic overlay topology and rotations. `DeduplicateStaticVertices` compares rendering vertex bit patterns in terrain and location batches. `TerrainPicker` maps terrain intersections to tiles and source planes. The generic scene picker retains the approved-base API for the separate Render topic.

[Minimap](../../src/graphics/minimap/) contains the generated RGBA image, tile origin, and icon positions. `MinimapBuilder` renders the loaded World regions with the existing scenery overrides. ElClient's canvas owns aperture, camera projection, interaction, and icon presentation.

## Migration reference

| Previous source or type | Current source or type |
| --- | --- |
| Model document and single-header model type directories | `model/document/` |
| `ModelCoordinates` | `ModelAttributes` |
| `ModelDocumentPreview.cpp` | `ModelBuilderDocument.cpp` |
| `ModelReader`, `GlbModelReader`, and `ModelWriter` | `format/GlbReader`, `format/ObjReader`, and `format/ObjWriter` |
| `InventoryModel` and ElForge `ItemView` | `appearance/ItemAppearanceBuilder` |
| `NpcModel` and ElForge `NpcView` | `appearance/NpcAppearanceBuilder` |
| ElClient `PlayerAppearanceBuilder` and ElForge `IdentityKitView` | Graphics `appearance/PlayerAppearanceBuilder` |
| `LocationModelBuilder` and ElForge `LocationView` | `appearance/LocationAppearanceBuilder` and region `LocationBuilder` for placement geometry |
| `WoodcuttingPresentation`, `ConfirmedChopPose`, and `ChopFrame` | ElClient `PlayerActionPresentation`, `ConfirmedActionPose`, and `PlayerActionFrame` |
| `ClassicTerrainLighting` and `ClassicTerrainAppearance` | `region/terrain/TerrainLighting` |
| `ClassicTerrainShape` | `region/terrain/TerrainShape` |
| `region/location/DeduplicateVertices` | `region/DeduplicateStaticVertices` |
| `graphics/map/ClassicMinimapMap` | `graphics/minimap/Minimap` and `MinimapBuilder` |

ElClient and ElForge call the shared appearance builders. Forge selects concrete file operations at the model session boundary. The woodcutting probe links the shared appearance code and retains ElForge's clip presets. Render owns the generic scene picker, scene ray, pose, and camera view. Graphics uses the Render ray to identify terrain in the constructed scene.
