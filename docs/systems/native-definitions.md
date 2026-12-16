# Native definitions and Forge authoring

Assets owns the native records, codecs and ID lookup. Configuration archive 2
contains twelve indexed tables under [assets/definition](../../src/assets/definition/).

| Family | Native member prefix | Definition |
| --- | --- | --- |
| Floor | `flo` | `FloorDefinition` |
| Identity kit | `idk` | `IdentityKitDefinition` |
| Item | `obj` | `ItemDefinition` |
| Location | `loc` | `LocationDefinition` |
| Message | `mes` | `MessageDefinition` |
| Message animation | `mesanim` | `MessageAnimationDefinition` |
| NPC | `npc` | `NpcDefinition` |
| Parameter | `param` | `ParameterDefinition` |
| Sequence | `seq` | `SequenceDefinition` |
| Spot animation | `spotanim` | `SpotAnimationDefinition` |
| Varbit | `varbit` | `VarbitDefinition` |
| Varp | `varp` | `VarpDefinition` |

A table's matching `.dat` and `.idx` members start with the same 16-bit record
count. The index holds the 16-bit length of every record. A record's position
is its ID. References inside records use native IDs and are resolved by the
consumer. Message and Message Animation records in the supported cache have a
terminator and no fields. Their codecs validate that layout.

Archive 3 holds the separately framed Widget definitions in its `data`
member. A widget record encodes its own ID and inherits the last parent marker.
The Store assigns new IDs and preserves record order within each existing
parent group. Existing widgets can be edited within their native parent group.
The widget encoder supports types 0–8 and preserves legacy text fields.
Item quantities and occupied inventory slots are runtime state.

## Store interface and publication

- `read(id)` returns a `std::shared_ptr<const Definition>` and throws for a
  missing ID. `find(id)` returns an empty shared pointer for a missing ID.
- `listIds()`, `contains(id)` and `count()` describe the current snapshot.
- `create(value)` appends the next ID. `update(id, value, expected)` replaces
  the existing record. Pass the original definition as `expected` to reject a
  conflicting edit made after the session opened.
- `refresh()` checks disk for a newer archive snapshot. Shared application
  Stores observe publication through the same archive object. Independent
  Stores refresh explicitly. Previously returned definitions remain valid.

Indexed Stores encode and decode the candidate before requesting publication.
`DefinitionWriter` copies unchanged records verbatim. `ArchiveWriter`
serializes the replacement members and preserves the stored bytes of unrelated
members. `DefinitionArchive` validates the complete candidate archive and
calls the Storage Store's conditional `replace` using the file read to prepare
the candidate. An intervening writer causes a conflict, even when it changed a
different table. The Store verifies the returned cold read and installs the new
snapshot. This is publication of one logical cache file. Changes spanning
multiple cache files require separate coordination. Storage's failure and
locking guarantees apply. [Storage](../../src/storage/README.md)

## Forge authoring

Open the selected definition or start a new one in ElForge's **Definition
Forge** panel. The field editor applies explicit draft changes. Compare,
validation, undo, redo, recipe save and replay, and rollback work on the draft.
**Commit draft to cache** publishes through the relevant native Store.

Headless Forge and ElForge both use
[`DefinitionSession`](../../src/forge/definition/DefinitionSession.h).
C++ callers can inspect or replace the typed `DefinitionDraft`. JSON recipes
use `definition.set` to assign named fields. Omitted fields retain their
current values. `null` clears an optional field. A replacement nested record
supplies all its fields. Use `inspect` to get the exact field names and shape.
Native byte strings are represented as the corresponding Latin-1 code points
in the UTF-8 recipe so legacy non-ASCII bytes survive replay.

```json
{
  "format": "eldoria.forge",
  "version": 1,
  "target": {"type": "new_definition", "family": "item"},
  "commands": [
    {"type": "definition.set", "fields": {"name": "Copper clasp", "value": 12}}
  ]
}
```

For an existing record use `{"type":"definition","family":"item","id":42}`.
The `forge CACHE inspect RECIPE` and `compare` commands show the final draft
and its changes. `validate` checks native representability and `commit`
publishes. `canonicalize RECIPE OUTPUT` writes the recipe in canonical form.
`export RECIPE OUTPUT` saves the final draft as a recipe.
Use `--append RECIPE` to replay another recipe with the same target.
Command failures report their position and leave that command's draft changes
unapplied. Earlier commands in the same sequence remain in the draft.
