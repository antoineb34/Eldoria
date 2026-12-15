# Native floor authoring

`FloorStore` reads config archive 2 and validates the complete `flo.dat` and
`flo.idx` pair with `DefinitionIndex`. It decodes each requested record from
its indexed span and caches the result. The zero-based table position
identifies the floor. Keep that position separately from `FloorData`.
Native terrain uses one-based references to those positions, with zero
meaning no floor.

| Opcode | Native field |
| --- | --- |
| 1 | Optional primary RGB as unsigned 24 bits |
| 2 | Optional texture ID as unsigned 8 bits, including 0 and 255 |
| 3 | Overlay marker with no operand, absent by default |
| 5 | Disables occlusion, enabled by default |
| 6 | Optional name terminated by byte 10 |
| 7 | Optional secondary RGB as unsigned 24 bits |
| 0 | Terminates the record |

The historical 225 floor decoder names opcode 3 `overlay`. The marker is
present on native Eldoria records and is preserved independently of the
underlay or overlay reference used by a particular terrain tile.
[Historical FloType decoder](https://raw.githubusercontent.com/2004Scape/Client/lastmain/runetek3/src/main/java/jagex2/config/FloType.java)

`FloorEncoder` emits the overlay marker first, then present properties in
opcode order and the final zero. It omits an empty name and default flags.
The encoder checks RGB and texture widths, excludes byte 10 from names,
and bounds the complete record to the 16-bit length stored in `flo.idx`.
Primary RGB, texture and secondary RGB are independent optional fields.
The bridge checks any requested texture against `TextureStore`. The codec
and Store validate native representability without opening the texture archive.

## Publishing a floor

`FloorStore::create(data)` appends a record and returns its ID.
`FloorStore::update(id, data)` replaces a record at the same position.
Both start from the current config archive. `DefinitionWriter` preserves
untouched records and `ArchiveWriter` replaces only the two floor members
at their current member IDs. Whole-archive and per-member compression
behavior is retained, along with the original stored bytes of untouched
members and any cache compression wrapper.

Before publication, `ArchiveReader` reads the candidate archive, the floor
index is validated, and `FloorDecoder` verifies the edited definition.
`Store::update` publishes config archive 2. The Store then reads that archive
again from the cache, verifies the affected floor, and refreshes its lookup
snapshot. Publication invalidates previously borrowed floor data references.
Other `FloorStore` instances can reopen the cache to refresh their snapshots.

Callers serialize writes to the cache. A floor write publishes one logical
file. Staging and transactions that span floor definitions, terrain or other
cache files belong to higher-level publication. [Storage guarantees](../../src/storage/README.md)

## Asset pipeline bridge

Build `eldoria_review_cache_bridge` or the standalone `cache-bridge`. Floor
writes use the same marked staging copies as other asset pipeline writes.
For the three positional material arguments, supply six hexadecimal digits
for an RGB, a decimal texture ID, or `-` for an absent field. Pass an empty
quoted string to omit the name.

```sh
bridge=build/bin/eldoria_review_cache_bridge
floor_id=$("$bridge" floor-create "$staged_cache" 507020 - - underlay occlude "Garden earth")
"$bridge" floor-update "$staged_cache" "$floor_id" 607830 - - underlay occlude "Garden earth"
"$bridge" floor "$staged_cache" "$floor_id"
```
