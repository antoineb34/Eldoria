# Eldoria asset production workflow

Use this workflow for assets requested by an active World or Gameplay milestone.
The external asset pipeline at `250f6a4` is the production starting point. Its
`classic-cache-static-v1` target is the supported path for native static
scenery. Item, wearable and creature authoring use the same brief and review
stages, with additional runtime acceptance where their integration supports it.
The eight experiments and the approved Alderfall kit remain available as source
references. Production revisions are made from copies of approved inputs.

## 1. Commission the asset

World or Gameplay supplies the milestone, destination, acceptance owner and
required behaviour. Assets records the use, expected player distance, intended
silhouette, scale and a way to spot failure. For an Alderfall cliff prop, the
brief would give the terrain revision, cliff envelope, path clearances and
views from the two ledges. A combat request should supply equipment slots or
actor footprint, motion states, contact events and the affected client and server
catalogs. Confirm the intended build, cache fingerprint, render presets and
dependencies with the receiving owner. Reuse a suitable approved asset or native
binding where the brief allows it.

The style brief and the technical target are independent inputs. Eldoria's
current style uses classic RuneScape as a measured reference. The same workflow
can take a different style brief without changing the importer. New art
references record provenance, usage rights, a representative native peer, a
setting reference and any category-specific measurements. Author original meshes
and source textures. Keep reference meshes and textures used only for study
outside the deliverable.

## 2. Design and author

For a new silhouette, compare two or three inexpensive structural alternatives
at the intended use size. Record why the chosen direction reads more clearly.
For an approved variant, use the closest approved asset as the control. Put
triangles into silhouette, important openings and moving parts. Use a small
number of readable material values and paint repetitive detail into texture
where it survives distance. Prefer structural, growth or use differences for
variants. Review Classic at the ordinary follow distance first, then review
Enhanced Classic and the close views. A 12-tile follow view and a roughly
1.58-tile player are useful starting references for ordinary scenery. Record the
actual camera and scale used.

Keep the Blender scene or equivalent editable source, named parts,
source textures and masks, any actions or animation source, authoring and export
instructions, and the exact interchange files. The manifest records a stable
asset key, revision, label, author, provenance, rights, editable files, style
brief, target, geometry, coordinate contract and pilot test placement. Keep
input paths relative to the package. Treat a human-made Blender edit and a
scripted construction as equally valid sources when the retained package can
reproduce the export. Use the [pilot package specification](../../tools/asset_pipeline/README.md#package-contract).

## 3. Convert and stage

Record pivot, front axis, scale, native footprint and intended collision.
Follow the [coordinate guide](coordinate-system.md). The normal Blender basis
is east, north and up, with one authored unit per tile. Native model coordinates
are `(128E, -128U, 128N)` for locations aligned to the native grid. Keep the
native source plane and effective movement plane explicit. A rendered mesh may
extend beyond its declared collision footprint.

Use the existing pilot's `fingerprint`, `plan` and `stage` commands. Supply a
triangulated OBJ/MTL with supported diffuse inputs, or the pilot's indexed mesh
with packed HSL colours, face shading flags and explicit texture bases. Author
native-size 64×64 or 128×128 textures with opaque or intentionally cutout
palettes. The target supports up to 64 explicit texture bases per model and at
most 254 opaque texture colours. Bake or simplify features the target cannot
represent, and record any loss. Check quantized degeneracy, thin geometry,
winding, texture limits, palette and alpha changes, mapping drift, scale,
readable materials and attachment boundaries where relevant. Review a changed
target fingerprint as a new staging job.

For model textures, an approved cutout threshold runs before native
compilation. The model tool reports any hidden RGB it clears from transparent pixels. Both staging and static registration use the C++ TextureStore
on a disposable cache copy. Standalone authoring and format limits are
described in [Native image authoring](native-image-authoring.md).

The pilot works on a fresh copy, checks native model, texture, config and
placement readback, and records its assigned native IDs and source hashes.
Its current manifest stages one shape-10 location on source plane zero with a
quarter turn, in one map region. Start with a fresh directory and the approved
target baseline. Rerun from the retained inputs before handing over a release
candidate. Keep the `technical-report.json`, native payloads, manifest and
exact target fingerprints. See [commands and limits](../../tools/asset_pipeline/README.md).

## 4. Verify by asset class

| Class | Use the existing path | Evidence required for release |
| --- | --- | --- |
| Static scenery | Run the native pilot, then use its matched ElClient capture. World fits the location to the receiving terrain. | Correct decode, pivot, turn, source plane and effective collision. Show normal and close views, placement neighbours and required routes. For gameplay-linked states such as ready and depleted, exercise both visuals in the live interaction if the milestone uses them. |
| Inventory item | Author a separate item-view pose using native inventory model, zoom, rotations, offsets and lighting. Stock ElClient's `ItemIconRenderer` renders the 32×32 icon from these fields. | Read all native fields back. Compare the actual pixel-size icon beside likely neighbours. Inspect clipping, quantity or noted variants if used, and verify the intended item ID in the live milestone inventory. If relevant, test pickup, ground pile and drop. |
| Wearable or held equipment | Keep inventory and worn models independently reviewable. Fit body variants, offsets, hand/grip, covers and overlaps to the supported player bind poses. Use the existing item definition slots and ElForge equipped and animation previews. | Inspect idle, walk and the actions named by the brief for all supported body profiles. Verify held position, clipping and skin-group behaviour. Exercise equip/unequip and the requested action on the milestone client, including a remote player when the feature is visible online. |
| Creature | Retain the Blender rig, Actions, named attachment markers, facing, footprints and pose references. Author rigid native skin-group assignments explicitly. Sample compatible group transforms for the cache skeleton and verify unresolved frames, ordering, timing and quantization. | Round-trip native model, skeleton/frame and sequence/NPC definitions. Inspect grounded idle and travel, attack anticipation/contact/recovery and hit/death where required. Review screen-scale silhouettes, foot sliding, joint intersections, effects anchors and event timing. For a playable creature, spawn it through the real catalog and verify authoritative movement and combat as rendered on clients. |

The Hollow Star demonstrates narrower proofs for avatar fit, rigid creature
animation and effect playback. It used an identity-kit substitution for the
armour and isolated playback for the creatures. Experiment 008 proves
the stock renderer's item poses and exact live 32×32 slot pixels using temporary
Oakwatch presentation aliases. Those aliases and the Hollow Star substitutions
are review fixtures. The shipped woodcutting path supplies a live reference for
known tree and stump states, axe bindings and action poses.

## 5. Approve art and technology separately

Capture a matched ElClient baseline and candidate with the same build, cache
lineage, camera, lighting, scale and viewport. Record both currently supported
presets when the asset ships into both. Measure the target drawable and verify
that camera changes appear in the world viewport. The legacy pilot capture
needs a compatible camera driver for multiple views on the woodcutting baseline. Keep raw frames, visibility checks and
the client executable hash. For items or animation, compare at the native pixel
size or intended playback speed. Pixel differences verify display and repeatability. Artistic acceptance
comes from the separate review.

In the artistic report, ask a fresh reviewer context to name the subject and
its role from the frame before showing labels or the author's rationale.
Use shuffled matched views where a viable control exists. Judge the intended
silhouette, perceived materials, scale, compatibility with approved peers,
visual hierarchy, pose or composition as applicable. Compare in grayscale or
as a silhouette if the diagnosis needs it. Record the failing frame and a
specific revision. Re-render the same shot. Stop release for a failed defining
cue, such as an unreadable contact frame or a missing ore-state distinction,
even if every file decoded successfully. Retain useful rejected revisions for
calibration.

Assets owns artistic acceptance. The receiving owner signs technical fit and
runtime use for its milestone. Graphics or Interface signs the relevant
presentation proof for animated assets and inventory changes. A category can
pass its authoring and preview checks while live runtime acceptance remains
open. Mark decoder proof, preview proof and integrated proof explicitly.

## 6. Identify the revision and publish to a development world

Use the manifest's `asset.id` as the durable project key. For new packages use
lowercase, milestone-independent dot-separated names such as
`alderfall.scenery.rock-face-a`. Pick a key before publishing the first
revision, keep it through compatible art revisions, and assign separate
keys to independently placeable parts or states. A related-state group can share
a named family while still having distinct native location bindings. Use a new
revision and hashes when content changes. Review any footprint, pivot or
behaviour change against all affected placements. Record retired keys in the
release log so that a future asset cannot silently assume an old reference.

Store each release's resolved IDs under its cache fingerprint. Model, texture,
location, inventory item, NPC, sequence and frame IDs are separate native
namespaces. A placement has its own identity, and Gameplay owns the identity and
revision of a live object or item. The pilot's append allocations can change
between cache baselines. For current small releases, Assets and the receiving
owner review a single release record with the mapping, parent cache, approved
revision, dependants and results before staging. Use the record as the handoff
until Engineering supplies a shared registry.

World selects the destination revision and retains ownership of actual
placements, terrain and traversal. Run the existing pilot against a copy of
that revision. Its placement is a test location. Transfer only approved
assets and placements, with their native dependency mappings, into a clean
World-owned revision. Keep the parent cache, base hash, replay recipe and
rollback path. If two assets were separately staged from the same base, serially
restage against the latest accepted copy or use an eventual verified batch
import. Two complete generated archives can contain overlapping allocations
and overwrites. On the approved scenery editor checkpoint, the browser can
place an already registered definition in its workspace. Check the ghost, turn,
footprint and warnings, then reopen the new revision in stock ElClient and
re-run affected routes and collision, including adjacent regions when needed.
For gameplay assets, verify the client and server are using the intended content
mapping before merging their milestone.

Retain the editable package, exact exports, rights, brief, reports, captures,
bind data, release mapping, checksums and replay recipe with the accepted record.
Keep shipped manifests and mappings reviewable in source control. Engineering
must agree on durable storage for the larger editable and generated artifacts
and verify a restore before a local copy is retired.

## Editor and ElForge integration

The approved single-placement editor is an offline ElClient workspace that
places existing native definitions and publishes verified cache revisions. Its
placement identity sidecar and revision publisher are existing systems to reuse.
ElForge already previews native models, item fits, NPCs and animations. Keep the
external pilot as the conversion and validation boundary. The first ElForge
increment should import a reviewed package or report into a disposable
workspace, read its target and fingerprints, present the plan and losses, and
open the registered native asset in the existing inspection views. Hand the
registered asset and its mapping to the scenery editor for placement and save.
Use the pilot's CLI and reports during that increment. Agree with Editor and
Engineering on the revision boundary before adding any shared interface or
new cache ownership. Older cache revisions must remain reopenable after a
failed import.

## Static scenery registration

The existing pilot can register an approved static package into a private
cache without adding a spawn. The shared scenery registry identifies immutable
source revisions. Native bindings are recorded in the editor revision and
verified on subsequent imports. The first workspace revision uses an explicit
playtest spawn. Registration into an existing workspace keeps its spawn,
placement and group identities. Open the published revision in the offline
editor to use the native asset browser. Ordinary ElClient opens the same saved
cache directly. [Commands and registry](../../tools/asset_pipeline/README.md#register-approved-static-scenery-in-an-editor-workspace)

## Remaining production gaps

| Priority | Gap and completion condition | Owners |
| --- | --- | --- |
| Static delivery | Commission-by-commission World clearance and artistic acceptance. Use the registered definition in the offline editor, then verify play from the saved cache. Adopt any future batch UX around the same locked publication boundary. | Assets, World, Editor |
| Static integration and retention | Promote the tested static registration branch to the agreed dev baseline. Keep the reviewed registry in source control and preserve an independent durable copy of large editable asset packages. | Engineering, Assets |
| Inventory and equipment | A reusable native item registration target with real gameplay-to-native bindings, per-item icon poses, supported worn models and slot metadata. Replace fixture aliases with an agreed catalog path and demonstrate live icon, equip and action through the current milestone build. | Gameplay, Interface, Graphics, Assets |
| Rigged assets and effects | A reusable, validated export and registration path for skin groups, skeletons, frame banks, sequences, NPCs and any needed effects. Bind authored clips to agreed authoritative events and verify in live client play. Limit scope to actions and effects an active milestone needs. | Assets, Graphics, Gameplay, Engineering |
| Editor usability | A reversible, target-checked ElForge handoff using the same manifest, command and report contract, with native preview and a tested route to the existing scenery revision writer. | Editor, Engineering, Assets |

Begin with the next owner-confirmed deliverable. World 005 already calls for
a small fitted rock-face trial against Alderfall's walkable ledges. Use the
approved Alderfall detail kit where it fits. The active Oakwatch melee review
provides a separate opportunity to verify existing item, Goblin and animation
bindings, then commission replacements only where the milestone calls for
them. Keep The Hollow Star and The Molten Depths as research references until
a production milestone requests specific assets.
