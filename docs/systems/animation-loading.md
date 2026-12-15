# Animation Loading

## Status

The native Index 2 layout was validated against all 582 animation bundles
and 16,926 distinct frame IDs in the review cache.

## Cache Location

Animation archives are stored in cache Index 2 (`IndexId::Animations`).

All 582 tested files were gzip-compressed at the cache layer.

## File Layout

After cache decompression:

```text
u16 frameCount

frame-header section
    repeated frameCount times:
        u16 globalFrameId
        u8  slotCount

flag section
    one u8 flag per referenced skeleton slot per frame

transform-value section
    signed-smart values selected by flag bits

delay section
    one u8 delay per frame

skeleton section
    u8 slotCount
    u8 transformType[slotCount]

    repeated slotCount times:
        u8 groupCount
        u8 groups[groupCount]

8-byte footer
    u16 frameHeaderBytes
    u16 flagBytes
    u16 transformValueBytes
    u16 delayBytes
```

The leading `frameCount` is not included in `frameHeaderBytes`.

## Transform Flags

```text
bit 0 = X encoded
bit 1 = Y encoded
bit 2 = Z encoded
```

Values use the RS signed-smart convention.

Missing components default to 128 for scale transforms and 0 otherwise.
An all-zero flag omits the transform. When a frame contains an explicit
transform whose three components all equal their defaults, the encoder
writes its X component so the slot stays present. Omitted slots before the
last explicit transform receive zero flags. Trailing omitted slots take no
space in the canonical encoding.

## Transform Types

```text
0 = pivot/origin
1 = translation
2 = rotation
3 = scale
4 = unknown
5 = alpha
```

Type 4 remains intentionally uninterpreted.

## Native encoders

Assets expose one encoder per production animation decoder. Each returns
deterministic, uncompressed bytes. The cache or archive supplies the file or
record identity. Index 2 frame IDs are stored in the frame header and are
part of that payload.

- `AnimationEncoder` writes the Index 2 bundle, including ordered frame
  headers, delays, sparse transform flags and signed-smart X/Y/Z values, and
  the shared skeleton's types and ordered groups. It checks slot and group
  counts, duplicate frame IDs, ascending in-range slot references, supported
  transform types, signed-smart values from −16384 to 16383, and the
  16-bit stream lengths. A bundle can contain at most 21845 frame headers.
- `SequenceEncoder` writes one `seq.dat` record with ordered primary and
  optional secondary frame references, durations, frame step, interleave
  order, stretch flag, priority, hand item IDs, maximum loops, animation and
  walking precedence, replay mode, and packed data. The frame and interleave
  counts fit in one byte. The secondary frame and hand item fields reserve
  65535 for absence. The required primary frame field and frame step use the
  full 16-bit range.
- `SpotAnimationEncoder` writes one `spotanim.dat` record with optional
  model and sequence IDs, scale, rotation, ambient and contrast, and the
  ten optional recolour sources and ten optional destinations. The two
  optional references reserve 65535 for absence.
- `MessageAnimationEncoder` writes one `mesanim.dat` record. The supported
  record consists of one zero terminator byte.

Definition records use ascending opcode order and omit absent fields and
explicit native defaults where doing so preserves the decoded value. The
encoders preserve reference fields as native numbers. Stores and assemblers
resolve those references against the cache. Re-encoding decoded output yields
the same bytes, even when the source used a different equivalent layout.

## Production Boundary

```text
AnimationStore
    -> cache Index 2 file
    -> AnimationDecoder
    -> AnimationData (frames + skeleton)
```

The store resolves file identity and exposes decoded data to the animation
pipeline. The codecs operate on native asset data independently of playback
and model deformation.

## Open Questions

- Exact behavior of transform type 4.
- Exact semantic role of `anim_index`.
- Whether implicit pivot transforms should be materialized during decode or
  resolved later while applying a frame to a model.
