# Native animation definitions

`SequenceStore` and `SpotAnimationStore` own the IDs of the native `seq` and
`spotanim` tables. Their Definitions hold the wire fields and references.
Sequence frames are ordered `SequenceFrameReference` entries with a primary
frame ID, optional secondary frame ID and duration. A zero duration retains
its native frame-duration semantics for playback. Spot Animation definitions
carry native model and sequence IDs, scale, rotation, lighting and recolors.
[Native definitions and Forge authoring](native-definitions.md)

## Animation integration

Graphical construction starts with
`std::shared_ptr<const eld::sequence::SequenceDefinition> SequenceStore::read(id) const`
from `definition/sequence/SequenceStore.h`. For an optional ID, `find(id)`
returns an empty pointer when the entry is missing. Pass the ID separately
to the AnimationBuilder when it needs lookup context for diagnostics. Keep
the immutable definition as a shared owner and resolve its frame references
through the animation frame pipeline. When definitions are refreshed, compare
the resolved definition's shared identity before reusing a constructed
animation, or invalidate the AnimationLibrary at the refresh boundary.

This topic's Graphics `SequenceAssembler` uses the final Store interface and
preserves the current playback behavior pending the coordinated AnimationBuilder
migration. Spot Animation inspection resolves the model and sequence in
Graphics or application composition.

## Region integration

`eld::location::LocationStore::find(id)` returns the shared immutable
`eld::location::LocationDefinition` used by RegionLoader. The final headers
are `definition/location/LocationStore.h` and
`definition/location/LocationDefinition.h`. Use placement context for the
native definition ID. Existing loaded placements keep their immutable
definition. Rebuild them through RegionLoader when applying a configuration
refresh to the active world.

## Coordinated command registration

The existing `eld::sequence` and `eld::location` namespaces carry through
the integration. The shared Forge command variant and target variant include
`DefinitionCommand` and `DefinitionTarget`. `CommandReader` dispatches the
`definition`, `new_definition` and `duplicate_definition` target types and the
`definition.set` operation. `CommandWriter`, `CommandExecutor` and the headless Forge dispatcher
route these to `DefinitionSession` and preserve the shared versioned format.
Retain these arms alongside the frame target and command arms when combining
the topics. The native codecs have no dependency on the frame Store or Forge.
