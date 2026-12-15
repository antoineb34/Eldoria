# Storage

Storage provides strict, validated access to native cache files and archives.
It depends on Binary for byte I/O and compression.

- [Cache](cache/README.md) opens an index as a `Store` and provides its
  `File`, `Payload`, and `Sector` data. `Cache::open` supplies every index
  that shares the DAT so the writer can validate ownership of a short tail.
- [Archives](../../docs/systems/archives.md) use `ArchiveReader` to read
  native bytes or a `Store` entry, and `ArchiveWriter` to serialize ordered
  members from an `Archive` or a caller-provided list.

Each replacement appends a new sector chain, flushes the DAT stream, and
publishes one logical file by updating its IDX entry. Callers must serialize
writes to a shared cache. Higher-level publishers own staging and publishing
changes that span several files.

Cross-process locking, multi-file DAT/IDX/archive transactions, and rollback
across logical files are outside the current API. Storage provides no
fsync-level crash durability, deletion, sector reuse, orphan-sector recovery,
or compaction.
