# Native map codecs

The map codecs in `src/assets/map` convert uncompressed 317 map payloads
to and from source data. Region X and Y are unsigned bytes. Local tile X
and Y range from 0 to 63 across four source planes. See the
[coordinate system guide](coordinate-system.md) for world conversions.

## Map index

`MapIndexEncoder` writes seven-byte records in input order. Each record
stores the packed region ID, terrain file ID and location file ID as
big-endian 16-bit values, followed by a preload byte. Preload flags are
written as 0 or 1. The encoder and decoder both reject an empty index and
duplicate region IDs. The decoder sorts entries by region ID for lookup.
Use `MapIndexEntry::fromCoordinates` to validate authoring values before
packing the region ID and narrowing the file IDs.

## Location spawns

`LocationSpawnEncoder` accepts source placements in native order. IDs
increase between groups and each group's packed positions are
nondecreasing. The codec preserves every placement and its attribute byte
order at tied positions, including exact duplicates. An unsigned smart
stores the positive difference from the previous ID, starting at -1.
The first position in each group is relative to zero. Each position
delta adds one so that zero can terminate the group. A final zero
terminates the stream. ID deltas greater than 32767 are unrepresentable
by the encoder. The attribute byte contains a six-bit shape and a
two-bit rotation.

The editor encodes its ordered region placements during publication. The
asset bridge stably sorts incoming placement rows by ID, plane, X and Y
before calling the same encoder. The pipeline verifies the exact ordered
sequence on native readback.

## Terrain

`TerrainData::tile` checks the source plane and both local coordinates.
The backing array and the native stream use plane, X, Y order.

`TerrainEncoder::encode(terrain, regionId)` creates a payload from
decoded-form tiles. It uses the implicit height tag when the requested
height matches the procedural ground height at that region and tile, or
the height of the layer below minus 240 on upper planes. Explicit heights
store a nonnegative step in units of eight, measured from zero on the
ground and from the height immediately below on upper planes. The value
1 aliases zero, so only steps of 0 and 2 through 255 are representable.

Underlay IDs can reach 174, overlay IDs can reach 255, and settings can
reach 32. Overlay shape and rotation range from 0 through 11 and 0
through 3 respectively. An overlay tag can carry shape or rotation even
with a zero floor ID. The encoder rejects tile fields and heights that
the decoder could not reproduce exactly.

The overload taking an original payload retains unchanged tags, including
redundant fields and height terminators. An upper tile's height tag is
retained when its offset from the lower layer is unchanged. Both overloads
return uncompressed terrain bytes.

## Map loading and cache revisions

`MapLoader` owns a maps `Store` by value and reads the region index during
construction. The `Cache` passed to its constructor can go out of scope.
The caller owns the cache revision on disk and must keep its files
available and unchanged while the loader uses them. Create a loader for
each opened revision.

On first access, the loader reads and decodes a region's terrain or
placements into its own region caches. References to decoded regions and
references or pointers into the region index stay valid across later
loads and are tied to the loader's lifetime. `terrainPayload` reads
uncompressed bytes from the store on each call and returns an owned copy.
Callers must serialize concurrent access to a loader's lazy caches.
