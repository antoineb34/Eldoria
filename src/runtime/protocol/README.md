# Eldoria protocol v2

TCP frames contain a big-endian u16 payload size, a u8 opcode, and up to
4,096 payload bytes. Client and server opcodes are separate enums. Packet
codecs write and read typed values with ByteWriter and ByteReader.

| Direction | Opcode | Payload fields in order |
| --- | --- | --- |
| Client | 0x01 | ClientHello (version u16) |
| Client | 0x02 | WalkRequest (sequence u32, source tile, count u16, signed byte dx/dy pairs) |
| Server | 0x01 | ServerHello (accepted u8, version u16) |
| Server | 0x03 | WorldJoined (self ID u32, tick duration in milliseconds u16) |
| Server | 0x04 | WorldSnapshot (tick u32, last walk sequence u32, outcome u8, steps taken u16, player count u16, player records) |

A tile is an absolute u16 x, u16 y, and u8 gameplay plane. Walk deltas must
be adjacent and nonzero, with one to 512 steps. Player records contain a
nonzero u32 ID, a tile, and a u8 facing from north through northwest in
clockwise order. Records are in strictly increasing ID order. Outcome values
are none (0), accepted (1), rejected (2), and interrupted (3). A sequence
of zero identifies the initial state before any walk has been processed.

The snapshot protocol describes runtime world state independently of map
and avatar data sources. The application owns admission, collision checks,
and phase validation.
