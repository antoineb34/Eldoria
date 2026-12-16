# Native region codecs

`eld::assets::region::Region` owns the 16-bit region ID, four planes of 64 × 64 native tiles, and the ordered placement vector. Region X and Y are unsigned bytes. Local X and Y range from 0 to 63. A source tile owns the southwest world corner.

`RegionDecoder::decode(id, terrain, locations)` validates both uncompressed streams. `RegionEncoder::encode(region)` returns the two canonical uncompressed streams. `encode(originalTerrain, region)` retains redundant tags, unchanged fields and the original relative height terminator when its lower-plane dependency permits. Both paths serialize edits and preserve every field after decoding.

## Region index and Store

`RegionIndexDecoder` and `RegionIndexEncoder` process `map_index` in config archive 5. Seven-byte records store the region ID, terrain file ID and location file ID as big-endian 16-bit values, followed by a preload byte. A nonzero preload byte decodes as true. The encoder emits 0 or 1. Duplicate IDs and incomplete records throw. An empty index supports initial creation. Lookups are sorted by region ID. Updating a region retains the original member bytes. Creating a region appends its entry after the original records.

`RegionStore::read(id)` returns a `shared_ptr<const Region>`. `find(id)` returns an empty pointer for an unindexed region and throws for an indexed region with corrupt or missing records. Repeated reads share a snapshot. `listIds`, `count`, `contains` and `index` query the association table. `refresh` reloads the index and invalidates affected sources. Earlier snapshots remain usable.

`create(id, region)`, `update(id, region, expected)` and batch `publish` use the same isolated Storage staging operation. Updates reject stale baselines and aliased target files. Creation requires two available unreserved append IDs. New records start at version 1, and changed records increment the version, wrapping 65535 to 1. The version trailer follows the Gzip stream and is excluded from its CRC. Storage verifies the candidate before and after publication.

## Terrain records

The stream traverses plane, local X, local Y. An implicit ground height uses the coordinate-dependent procedural rule. An implicit upper height is the height below minus 240 native units. An explicit height stores a nonnegative difference in eight-unit steps, measured from zero on the ground or from the height below. The encoded step 1 aliases step 0, so steps 0 and 2–255 are representable.

Underlays span native IDs 0–174 and overlays 0–255. A zero floor ID means absent. The overlay tag retains shape 0–11 and rotation 0–3 even with a zero overlay ID. The flags field retains supported raw values 0–32, including value 32 with undetermined semantics.

## Location records

Definition groups increase by unsigned-smart ID deltas. The first delta is relative to −1. Positions are packed as source plane, local X and local Y and rise within a group. Position encoding adds one to the difference, allowing zero to close the group. A final zero closes the stream. The attribute byte has six shape bits and two rotation bits. The codec retains exact duplicates and tied position order, and rejects ID deltas exceeding 32767.

[Region authoring and publication](native-region-authoring.md) · [Coordinate conventions](coordinate-system.md)
