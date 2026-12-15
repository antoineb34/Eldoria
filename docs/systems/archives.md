# Native cache archives

`ArchiveParser` reads a stored cache archive. Its six-byte header contains
the decoded and stored body sizes as unsigned 24-bit values. The decoded
body starts with a 16-bit member count and a ten-byte row per member. Each
row contains the unsigned 32-bit name hash and two unsigned 24-bit member
sizes. Member bytes follow in row order. A difference between the two size
fields signals Bzip2 at the corresponding level.

`Archive` owns the decoded members and their metadata. Section offsets refer
to the decoded archive body. When the stored members are all raw, the parser
retains only the count and table alongside the owning member vectors.
`getPayload()` materializes the exact decoded body on first use. If any member
is stored compressed, the archive retains the original body so
`getPayload()` can return its original bytes. Copies have independent member
vectors. Moves retain references into the transferred member vector.

`ArchiveParser::parse` returns an empty optional for a malformed archive.
`parseOrThrow` reports an `ArchiveParseError` for a truncated header, an
invalid file table, a declared size mismatch, or a Bzip2 failure.
`archive::load` adds the cache archive ID when reporting a parse failure.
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

Pass the resulting bytes to `Store::create` or `Store::update` with
`CompressionType::None`. `archive::load` recognizes native archive headers
before applying any outer compression reported by the store.

## Binary subsystem handoff

Engineering Boy can replace the archive-local Bzip2 read in
`ArchiveParser.cpp` once the shared compression API can accept a byte span
and enforce a caller-supplied decoded size. The archive needs to distinguish
short or oversized output from invalid, truncated, or corrupt streams.
Support full Bzip2 framing and native streams with the `BZh1` prefix
removed. Require complete consumption of the declared stored section, and
stop when the decoder needs more input or makes no progress. The baseline
decoder was observed to stall on a valid Bzip2 stream with its final byte
removed. The archive-local adapter calls libbz2 with a fixed output buffer
pending that shared API.

The writer uses the shared Bzip2 compressor for nonempty input and emits the
canonical empty native Bzip2 stream for an empty member. The binary API can
take over the empty case once it accepts an empty input buffer.
