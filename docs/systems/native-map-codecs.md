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
