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

[Widget assets](../../src/assets/widget/) use archive 3 with their separately
framed `data` member. A widget record encodes its own ID and inherits the last
parent marker. WidgetStore preserves existing native parent groups and has its
own lookup and publication path for widget types 0–8.

## Store interface and publication

- `read(id)` returns a `std::shared_ptr<const Definition>` and throws for a
  missing ID. `find(id)` returns an empty shared pointer for a missing ID.
- `listIds()`, `contains(id)` and `count()` describe the current snapshot.
- `create(value)` appends the next ID. `update(id, value, expected)` replaces
  the existing record. Pass the original definition as `expected` to reject a
  conflicting edit made after the session opened.
- `refresh()` checks disk for a newer archive snapshot. Applications can call
  `Assets::refreshDefinitions()` to refresh all twelve Stores. The Stores share
  the immutable archive snapshot and retain decoded definition identities when
  their record bytes stay the same. Previously returned definitions remain
  valid after refresh and publication.

The internal indexed Store implementation owns lookup and publication.
It validates both the table and the encoded definition, and uses
`DefinitionWriter` to copy unchanged records verbatim. `ArchiveWriter`
preserves unrelated members and their compression. The Store compares the
original file entry through Storage's conditional `replace`, verifies the cold
read, and installs its new snapshot. An intervening writer can cause a
conflict even when it changes a different family. The contract covers one
logical cache file. [Storage](../../src/storage/README.md)

## Forge validation

Native validation checks whether the draft survives encode/decode.
Contextual validation checks newly authored model, texture, sequence and
configuration references against the target cache. This includes model lists,
item note and stack links, morph targets and selectors, Spot Animation
references, and Varbit links. Native sequence hand overrides use the cache
appearance numbering. Zero clears the slot, values starting at 256 address
identity kits, and values starting at 512 address items. Frame, map icon, and
other presentation references have their own validation boundaries.

A legacy unresolved value can survive an update or an explicit duplication
when the inherited reference stays in the same field and slot. Changing that
reference requires a resolvable target. The preview reports native and
contextual findings separately. Commit requires both to pass.

## Forge authoring

Open the selected definition, duplicate it into a fresh draft, or start a
blank draft in ElForge's **Definition Forge** panel. **Preview draft** reports
the authored fields, their changes, encoded size, and validation findings.
**Commit draft to cache** allocates the new ID or updates the selected record.
Preview, recipe replay, undo, redo and rollback work in memory.

Headless Forge and ElForge both use
[`DefinitionSession`](../../src/apps/editor/forge/definition/DefinitionSession.h).
C++ callers can inspect or replace the typed `DefinitionDraft`. JSON recipes
use `definition.set` to assign named fields. The reader converts input into
typed values and a field selection. Omitted fields retain their current
values. `null` clears an optional field. A replacement nested record supplies
all its fields. Use `inspect` to get the exact field names and shape. Native
byte strings use corresponding Latin-1 code points in the UTF-8 recipe.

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
To duplicate it, use `{"type":"duplicate_definition","family":"item","source_id":42}`.
The original record and references are preserved, and the Store allocates the
destination when the copy is committed.

`forge CACHE preview RECIPE` reports the draft, changes, native size and
validation findings. `validate` returns a nonzero status for either kind of
validation failure. `inspect` and `compare` print the draft and its changes.
`canonicalize RECIPE OUTPUT` writes the recipe in canonical form, and
`export RECIPE OUTPUT` saves the final draft as a recipe. Use `--append RECIPE`
to replay another recipe with the same target.

A recipe runs on a working copy of the draft. If any command fails, the
original draft and its undo and redo history are preserved. A successful
recipe that changes the draft adds one undo step.
