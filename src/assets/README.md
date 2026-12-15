# Assets

`eld::asset::Assets` connects native cache access to the asset Stores used by
applications. Stores look up native assets, call their format Decoders, and
cache decoded Data where needed. The animation frame table connects the
animation and sequence Stores, and the spot animation Store resolves models
and sequences through their respective Stores.

`ModelStore` provides `NativeModel` and `RegionStore` provides `RegionData`.
World Loaders and Graphics Builders consume asset data at their own
boundaries. Graphics owns `ModelLibrary` and `TextureLibrary` for shared
immutable render models and textures.

Assets are split by semantic role.

## resources/

Reusable building blocks that other assets can reference:

- animation
- font
- image
- midi
- model
- sequence
- sprite
- texture

## content/

Game-authored concepts composed from or referring to resources:

- animation presentation
- floor
- identity kit
- interface
- item
- location
- map
- message
- message animation
- NPC
- parameter
- spot animation
- varbit
- varp

`content/definition/` contains only the shared definition-table format
infrastructure. Individual game domains do not live under a generic
`definition/` umbrella.

## Indexed definition tables

`Assets` loads configuration archive 2 once for `LocationStore`, `ItemStore`,
and `NpcStore`. Each Store shares ownership of the immutable archive and builds
a `DefinitionIndex` on first access to its table. A native data/index pair starts
each file with the same big-endian 16-bit record count. The index then stores a
16-bit length for each record in order. The data file holds those records end to
end. `DefinitionIndex` validates the table and retains the record offsets. The
Stores pass views of individual records to their domain decoders and cache
the decoded results by ID.

`LocationStore` and `NpcStore` return shared pointers to immutable decoded
definitions. Each Store creates one definition object for each loaded ID and
returns that same object on subsequent reads. A placement or live NPC can keep
its definition after the originating Store is destroyed.

`DefinitionWriter` accepts a data/index pair and an encoded record. It returns
the resulting file payloads and the affected ID. Appending adds the next ID and
updates both counts. Replacing keeps the existing ID and updates its length.
Each operation copies untouched records verbatim, so their opcodes and field
encodings survive an edit. `FloorStore` combines the domain codec with
`ArchiveWriter` to publish the two floor table members, verifies the candidate
before writing, and cold-reads the published archive.
[Floor authoring](../../docs/systems/floor-authoring.md)

## Native location records

`LocationDecoder` reads one opcode record into `LocationData`.
`LocationEncoder` emits the native representation of that data, omitting fields
with their default values. The record's position in `loc.dat` and `loc.idx`
supplies its definition ID. Model lists use either typed or untyped references
throughout, actions occupy five fixed slots, and text ends with byte 10.
Scale and translation fields use native integer units. Optional IDs reserve
`0xffff` for absence.

Morph tables store one to 256 indexed IDs and a separate optional fallback ID.
The encoder uses opcode 92 when a fallback ID is present and opcode 77 otherwise.
The encoder validates that a record fits the native field widths. Model and
morph ID resolution belongs to the code managing the corresponding asset tables.
