# Native map codecs

The asset region pipeline in `src/assets/region` reads and writes
uncompressed 317 payloads through the native codecs in `src/assets/map`.
A `RegionData` holds the 16-bit region ID, four levels of 64 × 64 source
tiles, and the ordered native placement vector. Region X and Y are unsigned
bytes. Local X and Y range from 0 to 63. See the
[coordinate system guide](coordinate-system.md) for world conversions.

## Region assets

`RegionDecoder::decode(id, terrain, locations)` validates both streams and
returns one `RegionData`. `RegionEncoder::encode(region)` returns the two
uncompressed payloads. For data representable by the native codecs, decoding
those payloads with the same region ID reproduces all tile and placement values.

`RegionStore::read(id)` looks up both file IDs in the map index, reads their
payloads, and caches the decoded region. A returned reference stays valid
until the store is destroyed and reflects any update that the same store
applies to that region. `contains`, `listIds`, and `count` query the index
without decoding payloads.

`RegionStore::create(region)` uses the ID in `RegionData`. It checks that two
consecutive append slots are available and unreserved, encodes both map files,
and appends a native map-index record. The first region can be created in a
cache with an empty `map_index` member. `RegionStore::update(region)` retains
both map file IDs and uses the existing terrain bytes to preserve unchanged
native tags. Updates require exclusive use of both file IDs by that region.

Both operations prepare the encoded map files and config archive before
writing. Each file carries a two-byte version after its Gzip stream. New
files start at version 1, and updates increment the version and wrap 65535
to 1. The CRC covers the Gzip bytes. The store writes the map files before
updating config archive 5, which holds the map index, versions, and CRCs.
Existing map-index records and untouched archive member bytes are preserved.
Use one writer at a time and reopen other stores to refresh their cached
regions. The cache writes are separate operations, so an I/O failure can
interrupt a write after one file has been persisted.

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

## Terrain

`RegionData::tile(level, position)` checks the source level and both local coordinates.
The backing array and the native stream use plane, X, Y order.

`TerrainEncoder` encodes native tiles using the region ID in `RegionData`. It uses the implicit height tag when the requested
height matches the procedural ground height at that region and tile, or
the height of the layer below minus 240 on upper planes. Explicit heights
store a nonnegative step in units of eight, measured from zero on the
ground and from the height immediately below on upper planes. The value
1 aliases zero, so only steps of 0 and 2 through 255 are representable.

Underlay IDs can reach 174 and overlay IDs can reach 255. The flags field
retains the raw native value, including the unknown bit at value 32. Overlay shape and rotation range from 0 through 11 and 0
through 3 respectively. An overlay tag can carry shape or rotation even
with a zero floor ID. The encoder rejects tile fields and heights that
the decoder could not reproduce exactly.

The overload taking an original payload retains unchanged tags, including
redundant fields and height terminators. An upper tile's height tag is
retained when its offset from the lower layer is unchanged. Both overloads
return uncompressed terrain bytes.

## Editor revisions

The placement editor reads the map index separately for native file IDs and
publishes encoded payloads through the existing cache revision writer.
Terrain authoring reads the original uncompressed terrain payload directly
so the terrain rewrite can preserve existing tag order and bytes.
World and render consumers perform their conversions from these native fields.
