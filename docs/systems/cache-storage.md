# Native cache DAT allocation

`Cache` opens a `Store` for an index and shares the read-only catalog of
index paths with the writer. That catalog lets a write in one index validate
a DAT tail owned by another. A standalone `Store` or `Writer` knows only the
index supplied by its caller and rejects a short tail whose owner is
unavailable.

A native DAT can end before the unused bytes of its final 520-byte sector.
Before extending an unaligned DAT, the writer reads the final sector header
and resolves its owning IDX entry. It uses the reader's sector-chain checks
to verify that the indexed file ends in that sector and that every declared
payload byte already exists. A missing owner, a broken chain, or a truncated
header or payload fails before the writer changes either file.

The writer starts the new chain at the next sector boundary and flushes it
before publishing the IDX entry. Existing bytes are preserved. Cache copies
can retain the original DAT length. Writers sharing a DAT must be serialized
by the caller.
