# Inspecting native assets in ElForge and Forge

Open the [hosted editor](elforge-live-studio.md) and use its normal document tabs.
Select a group to browse its children. Select a file or a record without a
rendered preview to inspect its bytes. A failed preview leaves the native
inspector available. The right inspector still owns typed edits.

Run `forge catalogue` without a cache to read `native_profile`,
`asset_capabilities`, `definition_fields` and the argument descriptions under
`actions`. The 317 profile covers 22 asset families. The New menu shares
the 15 creation targets with Forge. Copy can also use a title background
as the source of a sprite. New and Import always let you choose a supported
destination, including when the current selection has no writer.

| Selection | What to inspect | Project authoring in 317 |
|---|---|---|
| Models, textures, sprite frames, regions | Mesh, canvas, indexed frames, terrain and placements | Edit, create, copy and import. Region inputs require both terrain and locations. |
| Frame sets | Native frames, transforms and a compatible model pose | Edit, create and copy |
| Definitions with properties | Fields, references, native bytes and applicable previews | Edit, create and copy. The table below lists the fields per family. |
| Message and Message Animation | Record and native bytes | Only a terminator is decoded. No editable content. |
| Title background | JPEG image | Copy to a sprite or export PNG. No title JPEG write. |
| Widgets | Layout, direct children, references and bounded text dump | The standalone encoder still needs project editing and publication tests. |
| Fonts | Glyph metrics, offsets, advance and alpha | No verified font writer |
| MIDI | Tracks, events, playback in ElForge and normalized MIDI export | No track writer |
| Index, archive or raw bytes | File table, payload, hex, ASCII and storage sectors | Export bytes or a text dump. Arbitrary byte writes are unavailable. |

## Definition fields

| Family | Fields | Family | Fields |
|---|---:|---|---:|
| floor | 6 | identity_kit | 6 |
| item | 34 | location | 35 |
| message | 0 | message_animation | 0 |
| npc | 27 | parameter | 4 |
| sequence | 12 | spot_animation | 9 |
| varbit | 7 | varp | 11 |

A field edit starts or updates the draft. Enter a parameter type as one
native character or clear the field. Array edits replace the full field.
Preserve fixed slot counts and complete entry objects. Related fields
such as recolor pairs may need to change together for validation to pass.

Use the name and revision returned by the live host. For a draft named
`scout` at revision 3, inspect the difference and restore one field.

```sh
forge live inspect scout definition_original basis=draft
forge live reset_definition scout 3 'fields=["name"]'
```

Omit `fields` to restore all editable values as a single undoable edit.
The reset CLI defaults to the draft baseline, including previous project
commits. Pass `basis=source` to use the original cache when a source ID
exists. The older inspection query and unqualified journal requests default
to source. Explicitly specify the same basis when comparing and resetting.
Refresh the draft revision and authority after other edits.

## Inspect and export

The commands below assume an authenticated [live session](forge-live.md).
Replace example IDs with available records. For fonts use the title archive
member ID. A widget's font slot has a different meaning. List assets to
discover IDs. Follow `next_offset` on detail pages, up to 250 rows per
request. Widget dumps stop at their traversal limits. A partial reverse
reference result cannot rule out other users of the asset.

```sh
forge live project list family=widget first=0 last=99 limit=25
forge live project asset family=widget id=0 dump=true
forge live project uses family=widget id=1 search_family=widget
forge live project asset family=font id=1 glyph=65
forge live project asset family=midi id=0 track=0 offset=0 limit=20
forge live asset export - family=midi id=0 output=track.mid
```

For a binary query, leave out `file` to list an index. Use `payload=stored`
by default, `payload=decoded` for the unwrapped file or `payload=archive`
for a config archive body. Supply `member` alone to read one decoded archive
member. Compressed content cannot be mapped directly to physical byte offsets.

```sh
forge live project binary index=0 first=0 limit=10
forge live project binary index=0 file=2 payload=archive limit=10
forge live project binary index=0 file=2 member=0 offset=0 length=2
forge live asset export - family=binary index=0 file=2 member=0 format=dump output=record.txt
forge live asset export - family=binary index=1 file=0 payload=decoded output=model.bin
```

Read at most 4,096 bytes per query. Follow `next_first` for files or
members, `next_offset` for bytes and `provenance.next_sector` for sectors.
Use `project_revision` from the first response to reject stale pages and
exports. Project reads and MIDI or binary exports support `view=working`
by default, `view=committed` and `view=source`. Check working diagnostics.
An incomplete working view blocks these exports. Choose a new output path
for each export. The file limit is 6 MiB.

## Aliases

Use `catalog_key` from the asset result. In the desktop browser, press
Enter to save an inline alias. In Forge, pass the previous name as the final
argument to guard against concurrent changes. An empty expected name
requires an unlabelled key. This example uses a local cache directory
named by `CACHE`.

```sh
forge "$CACHE" aliases get index/1/file/0
forge "$CACHE" aliases set index/1/file/0 Scout ""
forge "$CACHE" aliases list scout
forge "$CACHE" aliases clear index/1/file/0 Scout
```

Each alias is one UTF-8 line of at most 255 bytes. ElForge and Forge
share the sibling file `CACHE.asset-catalog.txt` under the same path
spelling. Aliases are local metadata shared across projects using that
path. They have no draft history or cache publication. If an older setup
with a trailing slash wrote `CACHE/.asset-catalog.txt`, review that file
and merge any wanted names into the sibling catalog with the editor closed.
Keep both originals until the result is verified.

## Diagnostics and playtesting

Open F9 or use [Forge diagnostics](forge-diagnostics.md). A tile query
such as `forge live inspect town tile x=5184 y=5130 plane=0` includes
`playtest_spawn`. The selected terrain layer remains the edit target.
Play Here resolves the tile's movement plane, including bridge projection.
F5 opens a new [playtest tab](elforge-documents.md#playtest-tabs) using
the selected map tile unless Custom spawn is enabled. Play Here always
uses the selected tile. On a map without a selected tile or custom
spawn, gameplay refuses to start instead of falling back to the project start.
The startup log includes the exact effective coordinates and plane.
With **Committed only** cleared, ElForge lists any omitted
changes and asks whether to open a draft, play the available content or cancel.
Open draft abandons the review without altering any draft and navigates to
the normal editor and commit controls. Private NPC preview links require
a commit even if encodable because they lack a native model ID. Approval
uses the same disposable snapshot prepared before review. Drafts are never
committed, discarded or altered. Omissions and startup errors are written to
stderr. Close a playtest with its tab ×. Switching tabs pauses simulation.
An agent can [launch a tab, direct the character and capture the game](forge-live.md#agent-playtests)
through the hosted desktop. Use the desktop directly to check audio or
adjust widget overlays. A headless world capture cannot validate those interactions.

## Coverage checks

Run the [catalogue and UI checks](forge-live.md#reviewing-parity) and
the specialist and world test labels. The catalogue maps all 28 tree
types, including groups, and checks routes and family capabilities.
The UI audit requires an explanation in `tests/elforge/ui_action_limits.json`
for each partial or missing route. These checks detect changes to the
inventory. Use behavioral tests before claiming equivalence or retiring
a tool. See `DefinitionParityTests.cpp`, `live_project.py` and
`live_specialists.py` for synthetic 317 examples. Other revisions and
cross-revision conversion remain unqualified.
