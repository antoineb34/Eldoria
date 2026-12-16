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
publishes one logical file by updating its IDX entry. On local Linux filesystems
Store readers hold a shared advisory lock on the DAT inode while copying their
bytes. Store writers hold the exclusive lock through DAT and IDX publication.
`Store::replace` also checks the original entry so an optimistic update can
reject a stale snapshot. Decompression happens from owned data outside the
read lock.

The locks coordinate cooperating processes. `Cache::editStaged` edits a
marked, idle cache copy, verifies the complete candidate, and exchanges the
directory on Linux. It verifies the result again and restores the old directory
if this readback fails. This is an isolated editing workflow. Storage has no
live multi-record transaction API, fsync-level crash durability, deletion,
sector reuse, orphan-sector recovery, or compaction.
