# Animation Loading

## Reference cache

The binary layout was validated against all 582 files in cache Index 2.
The probe decoded 16,926 unique frame IDs covering exactly 0 through 16,925
with no duplicates.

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

## Production boundary

`FrameStore` locates files in cache Index 2. `FrameDecoder` reads each file into a
`FrameSetData` with its skeleton and native `FrameData` records. The file ID
belongs to the store and the global frame ID comes from the file payload.

`SequenceStore` decodes the sequence definitions in the config archive. When a
caller requests playback data, the store resolves the ordered primary and
secondary frames and their timing into shared immutable `AnimationData`.
The sequence ID belongs to the store. Multiple definitions can share the
same decoded frame and skeleton.

[Model animation](model-animation.md) describes playback, implicit pivots and
model deformation.

## Open questions

- Exact behavior of transform type 4.
- Exact semantic role of `anim_index`.
