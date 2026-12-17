#include "definition/spot_animation/SpotAnimationDecoder.h"

#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>

#include "binary/ByteReader.h"

namespace eld::spot_animation {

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


SpotAnimationDefinition SpotAnimationDecoder::decode(
    std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout
) const {
    eld::binary::ByteReader reader(payload);
    if (layout) layout->clear();

    const auto opcodeName = [](std::uint8_t code) -> std::string_view {
        switch (code) {
            case 0: return "Terminator";
            case 1: return "Model";
            case 2: return "Sequence";
            case 4: return "Scale X";
            case 5: return "Scale Y";
            case 6: return "Rotation";
            case 7: return "Ambient";
            case 8: return "Contrast";
            case 40: return "Recolor source 0";
            case 41: return "Recolor source 1";
            case 42: return "Recolor source 2";
            case 43: return "Recolor source 3";
            case 44: return "Recolor source 4";
            case 45: return "Recolor source 5";
            case 46: return "Recolor source 6";
            case 47: return "Recolor source 7";
            case 48: return "Recolor source 8";
            case 49: return "Recolor source 9";
            case 50: return "Recolor destination 0";
            case 51: return "Recolor destination 1";
            case 52: return "Recolor destination 2";
            case 53: return "Recolor destination 3";
            case 54: return "Recolor destination 4";
            case 55: return "Recolor destination 5";
            case 56: return "Recolor destination 6";
            case 57: return "Recolor destination 7";
            case 58: return "Recolor destination 8";
            case 59: return "Recolor destination 9";
            default: return "Native property";
        }
    };


    SpotAnimationDefinition spotAnimation;

    while (!reader.atEnd()) {
        const auto opcodeOffset = reader.position();
    const auto opcode = reader.readU8();

        switch (opcode) {
            case 0:
                if (!reader.atEnd()) {
                    throw std::runtime_error(
                        "Spot animation payload contains trailing data"
                    );
                }

                if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
      return spotAnimation;

            case 1:
                spotAnimation.modelId =
                    readOptionalId(reader);
                break;

            case 2:
                spotAnimation.sequenceId =
                    readOptionalId(reader);
                break;

            case 4:
                spotAnimation.scaleX =
                    reader.readU16();
                break;

            case 5:
                spotAnimation.scaleY =
                    reader.readU16();
                break;

            case 6:
                spotAnimation.rotation =
                    reader.readU16();
                break;

            case 7:
                spotAnimation.ambient =
                    reader.readU8();
                break;

            case 8:
                spotAnimation.contrast =
                    reader.readU8();
                break;

            default:
                if (
                    opcode >= 40 &&
                    opcode < 50
                ) {
                    spotAnimation.recolorSources[
                        opcode - 40
                    ] = reader.readU16();

                    break;
                }

                if (
                    opcode >= 50 &&
                    opcode < 60
                ) {
                    spotAnimation.recolorDestinations[
                        opcode - 50
                    ] = reader.readU16();

                    break;
                }

                throw std::runtime_error(
                    "Unknown spot animation opcode"
                );
        }
        if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
    }

    throw std::runtime_error(
        "Spot animation payload is missing terminator"
    );
}

}
