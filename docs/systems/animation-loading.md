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

The existing definition-side `SequenceAssembler` still accepts
`AnimationFrameTable`, a temporary bridge that pins the borrowed legacy
views. Active playback resolves through Graphics and FrameStore directly.
Remove the table, resource view and spelling aliases when Agent 2 replaces
the remaining sequence and spot animation resource APIs. The bridge does
not provide refresh semantics to legacy definition callers.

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

FrameStore opens read-only by default. The authoring caller must supply a
disposable cache and choose `Access::IsolatedStaging` for writes. This is
a caller contract. The Store does not copy a live cache or publish a
workspace pointer.

In the native review cache, all 16,926 entries of `anim_index` were equal
to the owning cache file ID plus one. All 582 records had a two-byte
version trailer matching `anim_version` and a CRC32 of the gzip stream,
excluding that trailer, matching `anim_crc`. The staged writer validates
the table lengths and index against the decoded frame sets before editing.
It preserves unrelated archive members, appends a cache file ID for
creation, and updates the existing cache file ID for replacement. It never
renumbers unrelated global frame IDs. Its input frame IDs are explicit.
Global ID collisions and removal of existing published frame IDs are
rejected before writing.

FrameStore checks the candidate payload with FrameDecoder before writing
and reads the saved payload and metadata directly from Storage to verify
the result. A staging cache without animation metadata uses single-record
publication. A staged metadata-bearing cache writes both the Index 2 file
and the configuration archive. Discard the stage if either write or cold
read fails. This operation provides no cross-record transaction or live
concurrent-write guarantee.
