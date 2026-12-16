# Native cache archives

`ArchiveReader` reads a stored cache archive. Its six-byte header contains
the decoded and stored body sizes as unsigned 24-bit values. The decoded
body starts with a 16-bit member count and a ten-byte row per member. Each
row contains the unsigned 32-bit name hash and two unsigned 24-bit member
sizes. Member bytes follow in row order. A difference between the two size
fields signals Bzip2 at the corresponding level.

`Archive` owns the decoded members and their metadata. Section offsets refer
to the decoded archive body. When the stored members are all raw, the reader
retains only the count and table alongside the owning member vectors.
`payload()` materializes the exact decoded body on first use and synchronizes
concurrent const access. If any member is stored compressed, the archive
retains the original body, including the stored compressed member bytes.
Copies have independent member vectors. Moves retain references into the
transferred member vector. `header()` and `sections()` expose the archive
metadata.

`ArchiveReader::read(bytes)` reports an `ArchiveReadError` for a truncated
header, an invalid file table, a declared size mismatch, or a Bzip2 failure.
`ArchiveReader::read(store, archiveId)` adds the archive ID to categorized
read errors and handles cache compression around the native archive. Callers
can catch `ArchiveReadError` when an invalid archive has a local fallback.
Allocation failures propagate to the caller.

## Writing archives

`ArchiveWriter` owns an ordered sequence of decoded `ArchiveMember` values.
Construct it from a vector of members, from an existing `Archive`, or empty.
`add` appends a raw hash and payload and returns its member ID. `replace`
changes the payload at an ID and preserves its hash and position. `remove`
erases that row and shifts later IDs down. IDs are zero-based table positions
and should be resolved again after a removal. Duplicate hashes are kept in
order, including collisions with known names. Archive lookup by name still
returns the first match. Use IDs when editing individual occurrences.

`serialize` returns cache bytes in one of three layouts:

- `None` writes raw member bytes under a raw archive header.
- `WholeBzip2` compresses the count, table, and member data as one stream.
  The table contains raw member sizes.
- `MemberBzip2` leaves the count and table raw and compresses each member,
  including empty members, as a distinct stream.

The two Bzip2 modes omit the `BZh1` prefix used by the shared compressor.
They report an error if a compressed stream has the same length as its raw
input, since equal size fields mark a raw section. Callers can choose another
mode in that case. The writer checks the 16-bit count, the 24-bit size fields,
and the cache's 24-bit file size limit including the six-byte archive header.

`serializePreservingMembers(original)` keeps the original whole-archive compression
and copies unchanged members' stored bytes at their original IDs. New or
changed members are stored raw within the archive body.
`ArchiveReplacementCompression::Preserve` keeps per-member Bzip2 on
replacements whose original members were compressed. If a headerless
recompression for that mode would have the same length as the raw bytes,
the writer retains the framing so the decoder can distinguish the stream.

Callers can publish the resulting bytes without an outer cache wrapper or
preserve the existing wrapper with `ArchiveReader::wrapperCompression(file)`.
That method and `ArchiveReader::read(file)` use the same native header check
to distinguish a native size field from outer Gzip or Bzip2 compression.

## Shared compression

The reader passes a view of each stored section to the shared Bzip2 decoder
with the declared decoded size as its output limit. Archive streams must
consume their entire stored section. The reader checks the exact decoded
size and reports size mismatches separately from invalid or truncated
streams. The decoder accepts both full Bzip2 framing and native streams
with the `BZh1` prefix removed.

The writer uses the shared Bzip2 compressor for every section, including
empty members, and strips the `BZh1` prefix from its output.

## Deferred migrations

The existing producers can move to `ArchiveWriter` after the concurrent
storage and binary changes have been reviewed.

- `writeArchive` in [PlacementRevisions.cpp](../../src/map/PlacementRevisions.cpp)
  rewrites config archive 5. Construct the writer from the loaded archive,
  resolve `map_version` and `map_crc` to the existing member IDs, replace
  those payloads, then pass `serialize()` to `config.update(5, ...)`. Keep
  the map CRC calculation, native version trailers, staging and readback in
  the placement publisher.
- `installScenery` in [cache_bridge.cpp](../../tools/asset_pipeline/cache_bridge.cpp)
  also rewrites archive 5. Use the loaded archive to resolve `model_version`,
  `model_crc`, and `model_index`, then replace those three IDs and update the
  config store with the serialized bytes. Keep model ID allocation and
  metadata preparation in the bridge.
- `pack_archive` in [classic_cache.py](../../tools/asset_pipeline/classic_cache.py)
  builds the remaining location config blob for
  [pipeline.py](../../tools/asset_pipeline/pipeline.py) and
  [registration.py](../../tools/asset_pipeline/registration.py). Extend the
  bridge to take the source archive ID plus a manifest of replacements by
  member ID and ordered additions with raw hashes. Have the bridge load the
  source, apply the edit list with `ArchiveWriter` and emit the raw archive
  bytes for the existing install stage. Change extraction and Python editing
  to carry the original IDs and hashes in order. The current hash-named
  extraction files overwrite duplicate hashes and the current packer sorts
  by hash. Migrate both halves together so a collision survives readback.
  Images publish through the C++ TextureStore and SpriteStore.
  [Native image authoring](native-image-authoring.md)
- The archive fixture helpers in
  [PlacementEditorTests.cpp](../../tests/spatial/PlacementEditorTests.cpp)
  and [TerrainAuthoringTests.cpp](../../tests/spatial/TerrainAuthoringTests.cpp)
  can build ordered `ArchiveMember` lists with `hashName` and use
  `ArchiveWriter::serialize()`. The archive reader tests use independent
  golden bytes and deliberate corruption to verify the native format.

The ElForge cache tree uses the Store overload so a native size field that
resembles outer compression magic gets the same handling as other archive
reads. It falls back to a file entry when it catches `ArchiveReadError`.

## Verification

```sh
cmake --build build --target eldoria_archive_tests
ELDORIA_ARCHIVE_TEST_CACHE=/path/to/cache \
  ctest --test-dir build -R '^Archive' --output-on-failure
```

The optional cache fixture test opens the supplied cache read-only and
round-trips config archives 1 through 8. The other archive tests run with
synthetic data and a disposable cache.
