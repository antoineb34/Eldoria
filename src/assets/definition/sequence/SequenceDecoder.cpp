#include "definition/sequence/SequenceDecoder.h"

#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>

#include "binary/ByteReader.h"

namespace eld::sequence {

namespace {

std::optional<std::uint16_t> readOptionalId(
    eld::binary::ByteReader& reader
) {
    const auto id = reader.readU16();

    return id == 65535
        ? std::nullopt
        : std::optional{id};
}

}


SequenceDefinition SequenceDecoder::decode(
    std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout
) const {
    eld::binary::ByteReader reader(payload);
    if (layout) layout->clear();

    const auto opcodeName = [](std::uint8_t code) -> std::string_view {
        switch (code) {
            case 0: return "Terminator";
            case 1: return "Frames";
            case 2: return "Frame step";
            case 3: return "Interleave order";
            case 4: return "Stretches";
            case 5: return "Priority";
            case 6: return "Shield item";
            case 7: return "Weapon item";
            case 8: return "Maximum loops";
            case 9: return "Animating precedence";
            case 10: return "Walking precedence";
            case 11: return "Replay mode";
            case 12: return "Packed data";
            default: return "Native property";
        }
    };


    SequenceDefinition sequence;

    while (!reader.atEnd()) {
        const auto opcodeOffset = reader.position();
    const auto opcode = reader.readU8();

        switch (opcode) {
            case 0:
                if (!reader.atEnd()) {
                    throw std::runtime_error(
                        "SequenceDefinition payload contains trailing data"
                    );
                }

                if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
      return sequence;

            case 1: {
                const auto count = reader.readU8();

                sequence.frames.reserve(count);

                for (
                    std::uint8_t index = 0;
                    index < count;
                    ++index
                ) {
                    sequence.frames.push_back({
                        reader.readU16(),
                        readOptionalId(reader),
                        reader.readU16()
                    });
                }

                break;
            }

            case 2:
                sequence.frameStep =
                    reader.readU16();
                break;

            case 3: {
                const auto count = reader.readU8();

                sequence.interleaveOrder.reserve(count);

                for (
                    std::uint8_t index = 0;
                    index < count;
                    ++index
                ) {
                    sequence.interleaveOrder.push_back(
                        reader.readU8()
                    );
                }

                break;
            }

            case 4:
                sequence.stretches = true;
                break;

            case 5:
                sequence.priority =
                    reader.readU8();
                break;

            case 6:
                sequence.shieldItemId =
                    readOptionalId(reader);
                break;

            case 7:
                sequence.weaponItemId =
                    readOptionalId(reader);
                break;

            case 8:
                sequence.maximumLoops =
                    reader.readU8();
                break;

            case 9:
                sequence.animatingPrecedence =
                    reader.readU8();
                break;

            case 10:
                sequence.walkingPrecedence =
                    reader.readU8();
                break;

            case 11:
                sequence.replayMode =
                    reader.readU8();
                break;

            case 12:
                sequence.packedData =
                    reader.readU32();
                break;

            default:
                throw std::runtime_error(
                    "Unknown sequence opcode"
                );
        }
        if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
    }

    throw std::runtime_error(
        "SequenceDefinition payload is missing terminator"
    );
}

}
