# Native animation frames

## Ownership

```text
Cache index 2 -> FrameStore -> FrameDecoder -> shared_ptr<const FrameSet>
FrameSet -> FrameEncoder -> validated native payload -> FrameStore -> isolated cache
```

An `eld::assets::animation::FrameSet` owns its native `Skeleton` and ordered
`Frame`s. A frame ID is global and a file ID identifies the containing cache
record. `FrameStore::findFrame` returns a reference that retains the complete
set. Store refresh and publication replace the lookup snapshot. Existing
owners keep their original frames and skeleton until they release them.

Graphics resolves the shared native `SequenceDefinition` returned by
`SequenceStore::read(id)` through `AnimationBuilder` and `FrameStore`. Each
reference retains its FrameSet and skeleton. AnimationLibrary observes changes
to the definition's immutable identity and the FrameStore revision. Existing
playback keeps its owned animation snapshot until explicitly replaced.

## Index 2 payload

After decompression the payload has a two-byte frame count, followed by
three-byte frame headers containing the global frame ID and declared slot
count. Separate streams hold one flag byte per slot, the selected signed
smart components, one delay byte per frame, and a shared skeleton. The
skeleton holds a slot count, one transform type per slot, and a list of
skin group IDs per slot. The final eight bytes are four unsigned 16-bit
lengths for the frame headers, flags, values and delays. The leading count
is outside the header-length field.

The low three flag bits select X, Y and Z. A zero flag omits the slot.
Missing components default to 128 for scale and 0 for other transforms.
An explicit default-valued transform has at least one encoded component.
It still participates in ordered evaluation and in deciding whether an
implicit pivot is needed. The encoder preserves those transforms and can
canonicalize redundant component flags or trailing omitted slots.
Transform types 0 through 5 are preserved, including uninterpreted type 4.

## Isolated native publication

FrameStore always supports immutable reads. Frame publication requires the
active candidate passed to the editing callback of `Cache::editStaged`.
Storage ties the write capability to that cache and editing thread and
expires it before verification. A reopened cache can read saved frames.

In the native review cache, the 16,926 published global frame IDs were
mapped in `anim_index` to the owning cache file ID plus one. All 582 records had a two-byte
version trailer matching `anim_version` and a CRC32 of the gzip stream,
excluding that trailer, matching `anim_crc`. The staged writer validates
the table lengths and index against the decoded frame sets before editing.
It preserves unrelated archive members, appends a cache file ID for
creation, and updates the existing cache file ID for replacement. It never
renumbers unrelated global frame IDs. Creation can use explicit IDs or
allocate available IDs in draft order. Updates retain published IDs.
The writer rejects ID collisions and removal of a published frame before writing.

FrameStore checks the candidate payload with FrameDecoder before writing
and reads the saved payload and metadata directly from Storage to verify
the result. A candidate without animation metadata needs one record.
A metadata-bearing candidate contains the Index 2 file and updated
configuration archive together. For a related sequence, Forge allocates the
frame IDs before writing the definition and verifies the resolved animation
from a cold Cache. Storage exchanges the complete candidate on Linux and
rolls back a failed post-exchange verification. Publication assumes a marked,
cooperatively owned cache copy. Workspace sidecars have a separate lifetime.

[Forge publication and staging guarantees](forge-publication.md)
