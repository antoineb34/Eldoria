# Assets

`eld::asset::Assets` connects native cache access to the asset Stores used by
applications. A Store owns native ID lookup and decoded snapshots. Its Decoder
validates the native format and its Encoder writes that format where supported.

`definition/` contains the native configuration families and shared table
format. Configuration records use their domain names, including
`FloorDefinition`, `LocationDefinition` and `SequenceDefinition`. Indexed
definition IDs come from the Store. Models, images, region data and animation
frames have their own representations and Stores.

World and Graphics resolve references at their respective boundaries.
World Loaders consume stored definitions and construct world objects.
Graphics builds presentations, resolves animation frames and shares immutable
render models and textures through `ModelLibrary` and `TextureLibrary`.

[Native definitions and publication](../../docs/systems/native-definitions.md)

## Native location records

`LocationDecoder` reads one opcode record into `LocationDefinition`.
`LocationEncoder` emits the native representation, omitting default values.
Model lists use either typed or untyped references throughout, actions occupy
five fixed slots, and text ends with byte 10. Scale and translation fields
use native integer units. Optional IDs reserve `0xffff` for absence.

Morph tables store one to 256 indexed IDs and a separate optional fallback ID.
The encoder uses opcode 92 when a fallback ID is present and opcode 77
otherwise. Model and morph ID resolution belongs to the consuming code.
