# Native animation definitions

Sequence and Spot Animation definitions are native configuration records in
Config archive 2. SequenceStore owns IDs for the records in the seq table.
SpotAnimationStore owns IDs for the records in the spotanim table. The
definition values themselves carry the encoded fields.

| Asset | Native representation | Codec | Lookup |
| --- | --- | --- | --- |
| Sequence | eld::sequence::SequenceDefinition | SequenceDecoder, SequenceEncoder | SequenceStore::data(id) |
| Spot Animation | eld::spot_animation::SpotAnimationDefinition | SpotAnimationDecoder, SpotAnimationEncoder | SpotAnimationStore::data(id) |

The codecs take or return one record, including its terminator. Sequence
frames are ordered SequenceFrameReference values. Each holds the primary
frame ID, optional secondary frame ID, and stored duration. A duration of
zero is preserved for the runtime to interpret through the frame data.
Interleave ordering, loop fields, and hand item references also retain their
native values. Spot Animation definitions store optional model and sequence IDs,
scale, rotation, lighting, and sparse recolor entries.

## Animation integration

The Graphics animation builder can consume SequenceStore::data(sequenceId)
through the const SequenceDefinition reference. The animation topic's
AnimationLibrary already calls this Store operation. Its AnimationBuilder
and runtime definition references take SequenceDefinition instead of the
previous configuration type. The constructing caller keeps
the sequence ID and resolves the definition's frame references through the
frame pipeline. Diagnostics in AnimationBuilder and ElForge preview keys
therefore use the lookup or playback context for the sequence ID. Keep the
ID out of Animation::definition when merging those callers. A Spot Animation consumer resolves its model and sequence
references through the respective composition boundary.

The existing runtime assembly calls on this topic preserve baseline playback
until the animation topic replaces them. Their sequence diagnostics and
presentation keep the ID beside the definition in runtime or view context.
ElForge retains a Spot Animation ID with its inspection data, including
when a frame archive usage opens the preview indirectly.

## Forge integration

The shared command reader, writer, sequence and executor already serve image
and model editing. The definitions and animation topics can add their domain
commands through those common entry points. Definition edits change native
records and their references. Frame edits and animation authoring work with
frame data and source animation content through the animation topic.
FrameSession can continue to use shared History independently of how the
command variant is registered. When wiring both command families, route the
versioned JSON through the existing CommandReader, CommandWriter, and
CommandExecutor, using distinct command types for native record edits and
frame edits.

This revision carries the native record codecs and read interfaces. Store
publication and shared Forge command changes are separate integration work.
