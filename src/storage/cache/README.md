# cache

## Purpose

The `cache` subsystem provides structured access to Eldoria’s RuneScape cache.

It is responsible for:

* opening the cache
* accessing individual indexes
* finding and listing files
* reading sector chains
* returning stored or decompressed bytes
* creating files
* updating files safely

---

## Mental Model

The cache is represented as:

```text
Cache
    └── Store
          └── File
                └── Payload
                      └── Sector
```

### Cache

`Cache` represents the complete cache directory.

It knows about:

```text
main_file_cache.dat
main_file_cache.idx0
main_file_cache.idx1
main_file_cache.idx2
main_file_cache.idx3
main_file_cache.idx4
```

`NativeLayout` owns the ordered names used by cache opening, snapshots,
staging and project fingerprints. `probeLayout` reads directory metadata
without opening assets. It distinguishes a compatible DAT layout from
unknown, incomplete, mixed and unsupported inputs. Cache construction,
mutation and native copies require the compatible layout. Unrelated
sidecars stay outside the six-file fingerprint.

`Cache::open` opens one index as a `Store` and supplies the complete set
of indexes that share the DAT. The optional `checkIntegrity` scan checks
referenced chains under the shared DAT lock. It uses the existing
reader and does not decode game assets. See the [profile guide](../../../docs/systems/cache-profiles.md)
for evidence, limits and diagnostic commands.

### Store

`Store` represents one cache index.

The current index mapping is:

```text
idx0 = Config
idx1 = Models
idx2 = Animations
idx3 = Midi
idx4 = Maps
```

A store provides the main file-level API:

* `get`
* `find`
* `list`
* `contains`
* `count`
* `slotCount`
* `create`
* `update`

The store owns the reader and writer used by these operations.

### File

`File` represents one logical file inside a store.

It contains:

* the file ID from `id()`
* the index entry from `entry()`
* the detected compression type from `compression()`
* the payload from `payload()`

`storedBytes()` returns the indexed bytes exactly as stored. `decodedBytes()`
decodes the detected compression, and returns the same bytes when compression
is `None`.

### Payload

`Payload` owns the ordered sectors that make up a file. Use `sectors()` to
access them and `count()` to get their number.

### Sector

`Sector` represents one physical block in the DAT file.

Each sector is 520 bytes:

```text
8-byte header
512-byte data region
```

The header stores:

```text
2 bytes: file ID
2 bytes: chunk ID
3 bytes: next sector ID
1 byte: index ID
```

---

## Index Entries

Each file has a six-byte entry inside its IDX file:

```text
3 bytes: file size
3 bytes: first sector ID
```

The first-sector ID points to the beginning of the file’s sector chain.

An entry is valid when both values are nonzero.

```text
size = 0 and firstSector = 0
    empty entry

size > 0 and firstSector > 0
    valid file

only one value is zero
    malformed entry
```

Malformed entries are rejected rather than treated as free space.

---

## Reading a File

Reading follows this path:

```text
IDX entry
    ↓
first sector
    ↓
sector chain
    ↓
Payload
    ↓
File
```

The reader:

1. reads the index entry
2. calculates how many sectors are expected
3. follows the sector chain
4. validates every sector
5. assembles the stored bytes
6. detects compression
7. returns a `File`

Each sector must contain:

* the expected file ID
* the expected chunk ID
* the expected index ID

The chain must also end exactly where the declared file size says it should.

The final DAT sector may end as soon as its last indexed payload byte is
present. Before creating or replacing a file that extends a short DAT, the
writer uses the final header to look up the owning IDX entry. It checks the
entire chain and verifies that it ends in that sector and has no competing IDX
claim to its sectors. The check includes all five indexes sharing the DAT.

After validation, the writer seeks to the next sector boundary and leaves the
original DAT bytes intact. A tail validation failure occurs before either the
DAT or any IDX is written.

---

## File Identity

A file is identified by:

```text
IndexId + fileId
```

For example:

```text
Models + 123
```

That logical identity stays stable when the file is updated.

Sector IDs and DAT offsets are only physical storage details and may change.

---

## Creating a File

Creating a file works like this:

```text
source bytes
    ↓
compression
    ↓
choose an available file ID
    ↓
append a new sector chain
    ↓
flush the DAT file
    ↓
write the IDX entry
```

The writer validates the selected index before allocating. The default
`Reuse` policy chooses the first completely empty slot, or appends if there
are no gaps. `Append` chooses the slot after the last existing IDX slot.

---

## Updating a File

Updating keeps the same file ID but replaces its physical sector chain.

```text
replacement bytes
    ↓
compression
    ↓
append a complete new sector chain
    ↓
flush the DAT file
    ↓
update the existing IDX entry
```

The original chain is not overwritten in place.

This means the old file stays valid until the replacement has been written successfully.

After the IDX entry is updated, the old chain becomes unreachable.

---

## Why Updates Append

In-place updates are unsafe because the replacement may:

* be larger
* require more sectors
* compress to a different size
* fail partway through writing

Appending the replacement first avoids destroying the original valid file.

The cost is that old sector chains remain in the DAT file until a future compactor removes them.

---

## Compression

The cache uses the binary subsystem for compression.

Supported types are:

```text
None
Gzip
Bzip2
```

Files are written from uncompressed source bytes and compressed according to the requested type.

When reading, the detected compression type is stored in the `File`.

Headerless RuneScape Bzip2 cannot be reliably detected from bytes alone and must be handled by format-aware higher-level code.

---

## Current Limitations

The Store serializes one logical DAT/IDX write with an exclusive advisory
lock on the shared DAT inode. Readers hold a shared lock while copying bytes.
Image publication also verifies that the archive entry still matches its
prepared snapshot. These locks coordinate processes that use the Storage
library on the same local filesystem.

Flushing the DAT stream before publishing an IDX entry establishes the write
order for that file. `Cache::editStaged` prepares, exchanges, and verifies
an entire marked, idle cache copy on Linux. It restores the prior directory
on failed readback and reports the retained backup if rollback fails.
Live multi-record transactions, fsync-level crash durability, deletion,
sector reuse, orphan-sector recovery, and compaction are outside this API.

---

## Future Compaction

A future compactor will rebuild the physical cache using only live files.

It would:

1. read every live file
2. assign new contiguous sector IDs
3. write a new DAT file
4. rebuild every IDX file
5. validate the new cache
6. replace the old files

Compaction may change sector positions, but it must preserve:

```text
IndexId + fileId
```

---

## Ownership Boundary

The cache subsystem owns:

* DAT and IDX interpretation
* index entries
* sector chains
* stored file bytes
* compression detection and decoding
* file creation
* file updates

It does not own:

* archive contents
* model decoding
* texture decoding
* map decoding
* rendering
* gameplay
* networking
* application UI

Higher-level loaders use the cache to obtain bytes, then decode those bytes according to the asset format.

---

## Source Structure

```text
Cache
    complete cache directory

Store
    one cache index

File
    one logical cache file

Payload
    ordered sectors belonging to a file

Sector
    physical DAT block

Index
    index IDs and index entries

Reader
    reading and validation

Writer
    creation and safe replacement
```

---

## Safety

Never test writes against the only copy of a cache.

The DAT file is shared by every index, so damage to it can affect the entire cache.
