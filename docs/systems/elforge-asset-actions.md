# Create, copy, import and export assets

[Host an editable workspace](elforge-live-studio.md#host-an-editable-workspace)
and open the Explorer. **New** and **Import** let you choose a family.
**Copy** and **Export** use the selected asset and its current edits. You can
enter paths directly or use **Browse** where the SDL file picker is available.
Choose a new output name outside the cache. Export preserves existing files.

The host opens the result in its usual editor. Creation, copying and importing
produce drafts. Validate and commit them to the project when ready. Cache
[publication](forge-project-releases.md) remains a separate human decision.
The same actions are available to a joined client through `forge live asset`.
Run `forge catalogue` for arguments and limits.

## Native 317 coverage

| Family | New and Copy | Import | Export |
| --- | --- | --- | --- |
| Model | Empty model or cube, plane, sphere, cylinder, cone or torus. Copies preserve editable geometry. | OBJ or GLB | OBJ or native bytes |
| Texture | RGBA fill or snapshot of current pixels | PNG, JPEG or still WebP | PNG |
| Sprite | Create a group or copy one frame into a new group in media or title | PNG, JPEG or still WebP | PNG of one frame |
| Title image | Copy to a new sprite group | — | PNG |
| NPC, scenery, item, floor, identity kit, sequence, spot animation, parameter, varbit, varp | New definition or independent copy with the original reference IDs | — | Native bytes |
| Frame set | New set or copy of slots, frames and transforms | — | Native bytes |
| Region | Create a region or copy to another ID in the world draft | Native terrain and locations together | Native terrain and locations together |

A named draft also supports recipe export. A recipe includes the applied
commands and any staged sources. Native references still need a compatible
project and cache. An OBJ can omit attributes that have no supported
representation. Inspect the warning before consenting with `geometry_only=true`.
A native model export must pass native encoding constraints.

Commit pending private NPC links before copying a definition. A definition
copy shares the referenced assets. Use [NPC component editing](elforge-npc-components.md)
for an independent model in one slot. A fitted model copy uses its compiled
result. A frame set copy is limited to 4,096 recipe operations.

## Examples for a joined client

Use unique names and existing source files. Read the returned draft name,
revision and generation after each operation. In the copy example, replace
`0` with the reported revision if the model has changed.

```bash
forge live asset new block family=model primitive=cube name=Block 'size=[8,8,8]'
forge live asset new tile family=texture width=64 height=64 'fill=[0,255,0,255]'
forge live asset import marker family=model "file=$PWD/marker.obj"
forge live asset import icon family=sprite archive=media name=icon.dat "file=$PWD/icon.webp"
forge live asset copy twin family=model source_draft=marker revision=0
forge live asset copy actor family=npc id=0
forge live inspect marker validate
forge live asset export marker family=model format=recipe output=marker.json
forge live asset export tile family=texture output=tile.png
forge live asset export - family=model id=0 format=native output=source.bin
```

A dash selects a native key in the working project. Specify `project_revision`
to reject changes to that view. Use `revision` to pin a named source. After
a handoff supply the current `--generation` before a write. Reinspect on a
conflict. Use [project commits](forge-project-releases.md) for linked assets.

For a new world draft select an unused destination ID and a matching pair of
decoded native payloads. The designated world builder can run the following.

```bash
forge live asset import district family=region id=13107 terrain=terrain.bin locations=locations.bin
forge live asset export district family=region id=13107 output=tilemap.bin locations_output=objects.bin
```

If a world already exists, supply its observed `revision` or `project_revision`
when editing and use the returned world name. One operation adds a single
undoable world command. At most 16 regions may be open. A 317 import resolves
implicit terrain heights at the destination coordinates. Copying a region
preserves its resolved heights.

## Replay and storage

ElForge and the CLI read local files through `prepareAssetAction`. The live
host receives bytes instead of a request to open a client path. Each input
contains its format, SHA-256 content ID, decoder version, options and base64
data. Version 1 accepts an empty options object. The host checks the content
and decodes it with the appropriate Forge session before accepting the change.
A failed input, including either half of a region pair, leaves the draft and
its history intact. Standalone path-based recipes remain available offline.

Keep the private journal with the project. It contains the imported bytes,
so the original files can move or disappear. Status omits the payload.
Treat a recipe export like the source material. To check replay, export an
asset, move a disposable copy of its original input away, restart with the
same cache, project and state directory, and export to a second name.
Compare the outputs with `cmp`.

Use regular files up to 6 MiB each. A recipe export can be up to 16 MiB.
Base64 increases the size of the journal and publication plans. The 64 MiB
journal and 16 MiB plan limits still apply to a collection of inputs.
Export writes on the requesting machine and requires a filesystem with hard
links. The client stages both region files before installing them and rolls
back the first if installation of the second fails.
