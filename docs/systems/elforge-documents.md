# ElForge document presentation

The editor has one navigation shell: asset/cache browser, document tabs, and
document content. The application no longer switches to a separate Studio
screen to author a model. A native selection is inspected in the normal
asset presenter. A Forge model draft uses the same shell with the shared
model document presenter. A map region can opt into editing in place.

`DocumentPresentation` resolves the presenter from the selected document
and pending authoritative model requests. The model presenter attaches to
a Forge draft by identity and renders the revision it observes. Geometry,
materials and animation are tools for that document, not application modes.
Opening/closing tabs does not close, deliver, or publish a Forge draft.

Specialized tools remain available through Tools. The world presenter keeps
its terrain and location commands and scene hierarchy. The shared shell
supplies the region browser. Live project reads and document operations
are also available to [Forge clients](forge-live.md#project-reads-and-document-identity).

Use [New, Copy, Import and Export](elforge-asset-actions.md) in the hosted
Explorer toolbar. The same Forge operation handles manual and agent actions.

[Edit one NPC component](elforge-npc-components.md) from a visible face or a
body or dialogue head row. The linked model opens in its own tab.

## Browsing and following

The browser reuses one preview tab. Double-click its tab to keep it or
start editing to pin it. A link keeps both source and target available.
During the session, each tab remembers its camera, applicable selections,
animation position, plane, zoom, inspector sections and scroll position.
Model and placement selections are checked against the current revision.
Closing an asset tab offers to keep or abandon its working copy. Use the separate discard confirmation to
remove unsaved work.

In a [hosted workspace](elforge-live-studio.md#host-an-editable-workspace),
Follow reuses the main viewport. Navigating to another document detaches
from the agent. F8 waits for a fresh workspace snapshot before returning.
If the agent has no active draft, the last manual tab or Explorer is shown.
Use **Take over** or edit directly. The server checks the displayed
revision before changing authority and records the transfer in history.

## Native property links

`BinaryLayout` has two independent views of the same decoded payload:

- A non-overlapping partition of encoded records for binary structure and
  original/draft comparison.
- Named semantic field spans, emitted by decoders for composite records.

Typed property links prefer semantic spans. Otherwise, the property's
encoded opcode records provide actual value byte ranges (or the opcode
itself for flags). Disjoint records are presented as individual choices.
Defaults omitted by the codec have no native link; the field remains
editable. NPC movement/morph fields, item model offsets, location morphs,
varbit fields and individual recolor pairs have precise decoder ranges.

New definitions may have a draft-only encoding. Draft links carry the
observed encoding revision so a shifted range cannot silently select
different bytes after an edit. The reverse binary-to-property operation
still navigates by opcode; it scrolls into view without a persistent colored
property-row background.

Explorer resolves references, thumbnails, previews and native payloads
from the current project snapshot. In Binary, use the **Source /** entries
to inspect original bytes separately where available. A draft can also
provide its own encoding. Multiple bytes contributing to one logical field
may require separate selection. Reverse-reference searches have partial
coverage. An empty result only describes the searched range.

## Inspector and project delivery

Native and model-draft inspectors share the property table (label, value,
action column) and category presentation. Model-reference fields use typed
selectors rather than exposing their JSON representation. Variable-length
lists can append and remove references; optional fixed slots are cleared
without shifting their native opcode. Location model ID and placement-type
spans are recorded individually by the decoder. Recolor removal replaces the
typed recolor list in the same revisioned definition transaction as adding
or changing a pair.

New NPC and location drafts prompt for a model. For existing native IDs,
Explorer reads encodable working records first, followed by committed
project records and finally the original cache. An edit to a linked model
or texture can therefore change an NPC preview before delivery. Project
reads expose diagnostics when a record cannot be encoded. A new asset
has a temporary document identity until delivery assigns its native ID.

Browsing is a read. Reopening the same native target attaches to its
existing accessible draft. Explicit copies get separate identities. The
journal records accepted edits. **Save** (Ctrl+S) checkpoints a managed
model, definition, indexed image or frame set at the observed revision.
The draft stays editable and the checkpoint does not allocate an ID.

Closing an uncommitted asset tab asks whether to keep the draft or abandon
the complete working copy, including saved checkpoints. Abandon requires
explicit owner confirmation at the displayed revision. World region tabs and
committed asset tabs only close the view; closing the editor keeps its drafts.
To remove an unsaved managed copy or restore its last checkpoint, select that draft
and choose **Drafts** → **Discard unsaved changes** → **Confirm discard**.
Only the owner may save, discard or abandon. A stale revision or intervening
collaborator edits can block discard. Abandon warns about collaborator work
and removes the entire draft, rather than restoring a checkpoint.

**Commit asset** uses Forge `deliver`. Use **Project changes…** to select
several drafts for one atomic commit or commit the selected map document.
New maps use independent region claims; the former shared world is retained
for legacy journals. **Drafts → Maps** lists the region tabs of each open
document. Use **Include selected region** in an owned map's submenu to
extend it; only an unclaimed region can be added. Creating or copying a map
opens a new independent document, and committing one map does not commit
other pending map drafts. Ownership requests appear in **Drafts → Handoff
requests** and require explicit approval.
The world remains editable. **Undo project commit…** records a compensating
change. **Prepare release review** includes only committed records.
A separate [human publisher](forge-project-releases.md) approves installation.
Playtests run on a disposable copy of the working view, including encodable
pending edits. If the working view is partial, the operator must explicitly
approve the omitted changes before gameplay can start. The original source
and all drafts stay unchanged.

The viewport toolbar exposes transformation/selection and everyday display
controls directly. Camera presets/reset are grouped under View; diagnostic
rendering and background options are grouped under Display. At narrow widths
the toolbar scrolls horizontally instead of hiding primary actions.
The native inspector places relationships in its References tab, grouped by
role under Uses/Used by. These are compact navigation rows, not a second
viewport drawer. Their graph still represents native cache coverage; the
typed Inspector shows the current definition draft. Legacy drawer preference
keys are retained for compatibility but no longer control the layout.

Animation and floor texture references have typed asset pickers. The value
selector submits the same definition command as numeric editing; the
property label still links to its native byte range where available.
A model reference's context menu opens the shared model document directly
in Geometry or Materials. The Materials tab shows native UVs and can open
the same authoring document for a chosen component.

See [Model and pixel tools](elforge-model-and-pixel-tools.md) for hover,
selection, native conversion and the corresponding agent commands.

In the shared model document, Materials offers a texture picker backed by
the project overlay, selected-face or whole-mesh application, removal,
and projection, unwrap and UV transform commands. Both Geometry and
Materials expose the UV canvas. It shows the selected overlay texture
and remains usable without an active face selection. It defaults to
polygon selection. These commands use the revision-checked Forge
model transaction.
The retexture command accepts a numeric texture ID or null to remove it.
Its optional `prepare_native` flag replaces RGB tint (native textured
faces cannot represent it) and initializes missing triangle UVs while
preserving existing mappings. Arbitrary UV transforms still require
validation against the native planar projection format.

The model draft's Binary view encodes the current revision through the
same native model compiler and encoder used for publication. It displays
the real decoded structure and bytes only when encoding succeeds; an
unrepresentable draft displays the compiler diagnostic instead. Individual
editable model-document elements are not necessarily one-to-one native
byte ranges.

## Component inspection and fitted replacements

The inspector highlights model references by native face provenance, using
the same component selection as the reference cards. Posed render meshes
retain their source-face mapping; highlight triangles and display overlays
use the actual deformed vertices rather than the rest pose. Body components are numbered in their native list order (Model 1,
Model 2, etc.). The cache does not encode anatomical slot semantics.
Native NPC head-model references explicitly mean dialogue heads, not
anatomical attachments within the full-body model.

The picker can browse a donor NPC by name and list its numbered body and
dialogue-head models with thumbnails. Selecting a model changes only the
reference. The user decides whether the pieces match; height and bounds
alone cannot identify heads, limbs, clothing, equipment or compatible skin
groups. All model slots remain replaceable.

The self-contained `fit_model` Forge target remains available for explicit
model creation. It maps donor geometry into another model's XYZ bounds and
validates native representability, but is not rig retargeting or seam
matching. The previous eager Fit & replace button is removed because it
committed a model before the definition was saved. A future compound
document operation must keep the fitted copy and its reference unsaved
until explicit delivery.

The editing toolbar stays above the scene; display controls live in a
dedicated left-aligned strip below it, so they cannot intercept canvas
gestures. Camera preset views and standalone origin axes have been removed.
The existing free orbit/pan/zoom, focus and gizmos remain. Inspector section
headers are single clickable surfaces, and a fixed-width side rail is used
to collapse and reopen the inspector without moving its toggle.


## Images and native frame sets

Open a texture, sprite or frame set in the normal asset browser. A native
texture or sprite can be painted immediately. The first accepted command
opens its document and applies the transaction together. Drafts lists shared
working copies, including agent-owned drafts. The viewport previews a stroke
until release. The presenter serializes one typed Forge transaction at the
displayed revision. Undo and redo act on the whole gesture.

The image canvas supports pencil, eraser, connected fill, sampling, masks,
brightness, crop, rotation, flips, resize and sprite frame editing. Compare
the full RGBA draft with the native conversion before committing. Binary
shows the standalone indexed data and index streams. Publication assigns
the final archive offsets. Quantization requires explicit consent. Native
title JPEG publication remains unsupported.

Frame editing includes frame creation, duplication, deletion, delays,
skeleton slots/types/groups and transform components. Enter a compatible
native model ID in the Inspector to preview and play the current authored
frame set. The Binary tab encodes the working frame set with FrameEncoder.

Working project reads refresh after an edit, undo, redo, discard or
delivery. Frame and image documents use the same checkpoint and ownership
rules as models and definitions. Unsupported formats remain inspectable.

## Items and weapons

Start ElForge with a hosted workspace. The same steps are available through
[Forge item commands](forge-live.md#items-weapons-and-loot).

1. Open a committed model and choose **Create item…**. The source model is
   filled in for the inventory icon and ground pile. Choose a name and clear
   **Right-hand weapon** for an ordinary item. You can also use **New…**,
   select **Item** and enable **Start from a committed model**.
2. For an unrigged weapon, first make a held copy with **New… → Model**,
   then choose **Held weapon from model** under **Start with**. Enter the
   donor model and a reference weapon's native item ID. Choose the appearance
   and relative size. The reference must have one worn part and one vertex
   skin group. Inspect the resulting model and commit the copy. Repeat for
   the other appearance if needed. The playtest character uses the male model.
3. In **Create item…**, enable **Use separate held models** and enter the
   resulting model IDs. Start vertical offsets at zero for fitted copies.
   Use **Appearance** on the item draft to refine the icon, models and offsets.
   Check the equipped preview. Commit the native item and open its assigned ID.
4. Expand **Gameplay** in the item Inspector. Select the same profile as the
   NPC, such as **melee**. Use **Open gameplay profile** if necessary, then
   **Create gameplay binding**. The suggested ID is the first free gameplay
   item ID. **Change native item** moves an existing binding, affecting all
   inventories and drops that use it.
5. Enable **Show model on ground** to draw the pile. Set **Starting quantity**
   to zero for a drop-only test. Enable **Melee weapon** to edit the Attack
   requirement, bonuses, interval and player attack sequence. Apply the changes.
   An attack sequence is a player animation. The NPC's attack sequence belongs
   to its own rig.
6. Open the NPC's **Gameplay → Loot** section. Enable **Drop item**, select
   the new binding and set **Quantity**. Apply, then launch a local-server
   playtest with **Committed only** cleared to try the working profile.
   **Commit gameplay changes** saves the whole profile when ready.

An item form submits its weapon and starting quantity together. The shared
profile history covers items, NPCs and spawns. Only one weapon slot is
playable. Other native equipment slots remain available for definition
inspection. Taking an item out of a profile leaves the native asset in place.

## Gameplay in the NPC Inspector

On a committed native NPC in a hosted project, expand **Gameplay** at the top
of its normal Inspector. Choose a world profile (the initial choice matches the
editor launch profile). The Inspector and Gameplay menu share this setting.
It selects the profile for the next playtest. Open a profile if it has not been opened
by Forge already. Profiles and working bindings are read from the same live API
as the CLI. A native NPC may have multiple independent gameplay identities.

Select a binding or allocate an unused gameplay ID with **Create gameplay
binding**. Take over the gameplay profile if another agent owns it; ownership
of a gameplay profile is separate from ownership of a native NPC draft.
Edit combat/behavior values, native sequence bindings and the existing
gameplay item loot reference. **Apply gameplay changes** sends one atomic
npc.upsert transaction for the selected binding. Unapplied fields are retained
locally during this editor session; if another participant advances the revision,
the form must be explicitly reloaded before applying. They do not enter Forge
until applied. Discard local fields without changing accepted transactions if
necessary.

Undo, redo, handoff, commit and revert are **profile-wide**, not per NPC.
Commit and revert require confirmation at the reviewed revision, and never
publish the cache or rewrite source manifests. Remove gameplay binding uses the
same npc.remove validation as Forge (remove its spawns first). Use the map inspector for spawn placement. Launching a local server
validates a private copy of that profile and its native references.

## NPC spawns on the map

In a hosted world region editor, enable **NPC spawns** on the top toolbar.
Select the gameplay profile (for Mossbound Guardian, melee), open it if
necessary, and choose a gameplay NPC binding. Drag **Drag NPC onto map** to
the terrain or click a terrain tile and use **Place NPC at tile**. Existing
spawn markers are selectable; drag a marker to move it, or Ctrl-drag to
duplicate. The inspector also exposes move/duplicate to a picked tile,
facing, removal, history and profile commit/revert. Markers show gameplay and
native IDs; a selected spawn displays its wander (green) and leash (orange)
tile bounds, clipped at the region boundary. These are planar range
indicators, not pathfinding results or rendered NPC models.

Spawns are profile-scoped records keyed by gameplay NPC ID and effective
home tile, separate from native cache scenery. Terrain picking converts
source layers to effective planes, including bridge mapping. The GUI reads
the same live document as agents, and all changes use the existing
authenticated, revision-checked gameplay operations. A remote update cancels
a stale marker drag. Only the profile owner can edit; the local editor can
take over. Commit/revert affect the entire gameplay profile, not just
spawns. Source manifests and the native cache stay unchanged.

NPC homes accept optional facing 0–7 clockwise from north, defaulting to
south. Respawn restores that direction. Local server startup checks region
availability, NPC homes, movement collision and the player death respawn.

## Playtest tabs

**Gameplay → New playtest** (F5) opens a pinned tab in the asset document
strip. **Play Here** opens a new tab at the selected map tile. A playtest
has its own player, input, camera, cache copy, gameplay data and, in server
mode, an independent simulation. The strip retains the document you launched
from. Each game tab shows its profile, mode, start tile and snapshot revisions.

The hosted editor starts with **Local server** and **Committed only** enabled.
The settings affect future tabs. In a standalone editor the defaults are
offline preview and working changes. Use the same **Profile** as the map,
item and NPC inspectors. Clear **Committed only** to try pending Forge changes, including
accepted spawn edits. Text still waiting in a form must first be applied.
A profile that has never been opened in Forge uses its source manifests.

Changing tabs releases the previous game's input and pauses its simulation.
Returning resumes it. Short client-side visual effects can expire during a
pause. F5 from a playtest uses its original start tile unless **Custom spawn**
is enabled, and reads a fresh snapshot. The new character starts with the
profile's initial inventory. Closing a tab with its × ends that run and
removes its private files. Playtest progress is transient. No launch or close
commits content or publishes a cache. Each open tab uses additional disk
space for its private cache and memory for its client and world.

### Agent control

A [Forge playtest](forge-live.md#agent-playtests) opens in the same strip.
Watch **Controlled by** for the agent name, current tick and last input sent.
Keep the tab visible to let the simulation advance. **Take control** returns
the current character to your keyboard and mouse. It leaves the game running
and any action already received by the server can still finish. The former
controller loses access to this tab, including its screenshots.

Use **Give control** in a hosted local-server tab to pick a connected agent.
The agent can find the tab with `forge live playtest list`. It can also
return the tab to you with `release`. Use **Take control** if it disconnects.
Offline previews stay manual.

### Guardian smoke test

1. Choose **melee**. In the region editor enable **NPC spawns** and locate
   the home for gameplay NPC 2 (native 2266). If needed, place it on a free
   tile. For an eight-tile leash on plane 0, keep the home at least nine tiles
   away on X or Y from the stock death respawn at (3232, 3232, 0).
2. Use **Commit spawn profile** and confirm **Commit gameplay profile** if
   you want to commit the whole profile. To test pending changes, clear
   **Committed only** instead. Select an open tile beside the NPC, outside
   the well's collision footprint. Select **Gameplay → Play Here**.
3. Verify the header says **Local server** and shows the intended start.
   Click inside the game to move. Check the Guardian's appearance and idle.
   Equip the starter weapon, attack and check retaliation. Try the weaker
   stock opponent first to test loot if the Guardian is too strong.
4. Return to the map, select another tile and launch again. Switch between
   the two playtests and verify independent positions and inventories.
   Closing either tab must preserve the other and the map.
5. Try a blocked tile or an NPC home. Expect a launch error with coordinates.
   Existing playtests must remain available. Closing the error must leave
   the selected map and pending edits intact.
