# Native model authoring

Assets owns native `eld::assets::model::Model`, its binary encoder and
decoder, and `ModelStore`. A model ID is an IDX addressing detail. The
decoded model retains coordinate and triangle order, face colours, priorities,
alpha, render type, vertex and face groups, texture IDs, and texture projection
vertices. The encoder validates the native layouts and emits deterministic
uncompressed model bytes.

`ModelStore::read` and `find` share immutable decoded models. Callers make an
owned copy for animated or composed models. A successful update installs a new
decoded identity while existing owners keep their original value. Refresh a
model when a revision changes outside its Store. `ModelLibrary` detects the
new source identity and builds a new immutable Render model. Existing render
objects keep the model they own.

## Publication

Model edits require a marked, exclusively owned cache working copy created by
the asset pipeline. ModelStore validates the encoded model and patches version,
CRC, and flag tables in config archive 5 through ArchiveWriter. It preserves
the outer archive wrapper, unchanged members, model IDs, flags and unrelated
cache data. New IDs append at the end of the model index. The stored Gzip
body carries a two-byte version trailer, and the CRC covers the compressed
body before that trailer. Expected models and the Store's cached model are
compared before updates so a stale draft can be rejected.

Storage copies the isolated working directory and applies writes to the
candidate through its normal Stores. It independently reads back both the
model and its metadata before exchanging the directories, then verifies the
published result. An ordinary validation failure leaves the working copy
intact. If verification after the exchange fails, Storage restores the old
directory. If the filesystem also rejects that exchange, Storage retains the
old directory and includes its path in the error.

This workflow requires a local Linux filesystem supporting atomic directory
exchange. Authors must leave the marked working copy idle apart from staged
edits. The parent directory lock serializes staged edits. Deploying a staged
revision to a live cache and fsync-level crash durability are outside this
workflow.
