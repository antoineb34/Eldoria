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

The legacy specialized image, frame-animation and recipe tools remain
auxiliary dialogs reachable through Tools. The world presenter retains
the established terrain and location commands and scene hierarchy; the
shared shell supplies the region browser. This change does not introduce
new Forge commands or a UI-only edit path.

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

Native references still describe the underlying cache, not the unpublished
Forge dependency graph. Multiple bytes contributing to one logical field
may require separate selection. Unsupported opaque formats remain
inspection-only.

## Inspector and project delivery

Native and model-draft inspectors share the property table (label, value,
action column) and category presentation. Model-reference fields use typed
selectors rather than exposing their JSON representation. Variable-length
lists can append and remove references; optional fixed slots are cleared
without shifting their native opcode. Location model ID and placement-type
spans are recorded individually by the decoder. Recolor removal replaces the
typed recolor list in the same revisioned definition transaction as adding
or changing a pair.

New NPC and location drafts prompt for a model. The picker lists models in
the current Forge project overlay, including delivered model IDs; native
thumbnails are not substituted for an updated or newly delivered project
model. Definition preview geometry is loaded from the session's source
cache (the project overlay for refreshed shared sessions). Native texture
and animation preview libraries are still tied to the original cache.

Accepted edits are journaled for crash recovery. Model and definition
tabs opened by the editor use explicit document checkpoints. **Save**
(Ctrl+S) records a revision-checked checkpoint without allocating a native
ID or sealing the draft. Closing an unsaved editor-owned asset removes a
new working copy, or restores the last saved recipe and transaction
boundaries. Changes made by another agent since that checkpoint block
discard; the tab remains open and the owner can save them explicitly.
Normal window close attempts the same discard, preserving the recovery
journal if it cannot safely do so. Existing editor-owned legacy drafts
receive an initial checkpoint of their already-journaled content when
opened. AI-owned live drafts are not automatically discarded by the UI.

**Commit asset** is a separate, explicit Forge `deliver` request. It
validates the draft, assigns a native identity where needed, and seals
that draft. **Publish cache** exports the project to a new destination.
Uncommitted model documents are not exported; managed definition documents
export only their explicitly saved checkpoint, not unsaved working edits.
Legacy agent drafts and the world keep live export semantics.
The source cache is never changed. Agents use the same `document=true`,
`save_document` and `discard_document` operations.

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

In the shared model document, Materials offers a texture picker backed by
the project overlay, selected-face or whole-mesh application, removal,
and the existing projection, unwrap and UV transform commands. The UV canvas lives within the same stable Materials inspector child,
shows the selected overlay texture, and remains usable without an active
face selection. It defaults to polygon selection. These commands go through the revision-checked
Forge model transaction, not an editor-specific cache writer.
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
