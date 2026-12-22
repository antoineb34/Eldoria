#include "animation/FrameDecoder.h"

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>

#include "binary/ByteReader.h"

namespace eld::assets::animation {

FrameSet FrameDecoder::decode(
    std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout
) const {
    constexpr std::size_t FooterSize = 8;
    constexpr std::size_t FrameCountSize = 2;
    constexpr std::size_t FrameHeaderSize = 3;

    if (
        payload.size() <
        FrameCountSize + FooterSize
    ) {
        throw std::runtime_error(
            "FrameSet payload is too small"
        );
    }

    eld::binary::ByteReader header(
        payload.first(FrameCountSize)
    );

    const auto frameCount =
        header.readU16();

    eld::binary::ByteReader footer(
        payload.last(FooterSize)
    );

    const auto frameHeaderBytes =
        footer.readU16();

    const auto flagBytes =
        footer.readU16();

    const auto valueBytes =
        footer.readU16();

    const auto delayBytes =
        footer.readU16();

    if (
        frameHeaderBytes !=
        static_cast<std::size_t>(
            frameCount
        ) *
        FrameHeaderSize
    ) {
        throw std::runtime_error(
            "Invalid animation frame-header length"
        );
    }

    if (
        delayBytes !=
        frameCount
    ) {
        throw std::runtime_error(
            "Invalid animation delay length"
        );
    }


    // Body streams

    const auto body =
        payload.first(
            payload.size() -
            FooterSize
        );

    std::size_t offset =
        FrameCountSize;


    if (layout) {
        layout->clear();
        layout->add("Frame count", 0, FrameCountSize);

    }

    auto section = [&](std::string_view name,
                       std::size_t size) {

        if (
            offset > body.size() ||
            size > body.size() - offset
        ) {
            throw std::runtime_error(
                "FrameSet section exceeds body"
            );
        }

        eld::binary::ByteReader reader(
            body.subspan(
                offset,
                size
            )
        );


        if (layout)
            layout->add(name, offset, size);

        offset += size;
        return reader;
    };

    const auto headersOffset=offset;
    auto frameHeaders = section("frame headers", frameHeaderBytes);

    const auto flagsOffset=offset;
    auto flags = section("flags", flagBytes);

    const auto valuesOffset=offset;
    auto values = section("values", valueBytes);

    const auto delaysOffset=offset;
    auto delays = section("delays", delayBytes);

    if (
        offset >=
        body.size()
    ) {
        throw std::runtime_error(
            "Invalid animation layout"
        );
    }

    const auto skeletonOffset=offset;
    auto skeletonData = section("skeleton data",
            body.size() -
            offset
        );


    // FrameSet

    FrameSet animation;


    // Skeleton

    const auto skeletonSlotCount =
        skeletonData.readU8();

    if (layout) layout->field("Slot count",skeletonOffset,skeletonOffset+1);
    animation.skeleton.slots.resize(
        skeletonSlotCount
    );

    for (auto& slot : animation.skeleton.slots) {
        const auto begin=skeletonOffset+skeletonData.position();
        const auto type = skeletonData.readU8();
        if (layout) layout->field("Slot "+std::to_string(&slot-animation.skeleton.slots.data())+" type",begin,begin+1);
        if (type > static_cast<std::uint8_t>(TransformType::Alpha)) {
            throw std::runtime_error("Unsupported animation transform type");
        }
        slot.type = static_cast<TransformType>(type);
    }

    for (
        SkeletonSlot& slot :
        animation.skeleton.slots
    ) {
        const auto begin=skeletonOffset+skeletonData.position();
        const auto groupCount =
            skeletonData.readU8();

        slot.groups.reserve(
            groupCount
        );

        for (
            std::size_t group = 0;
            group < groupCount;
            ++group
        ) {
            slot.groups.push_back(
                skeletonData.readU8()
            );
        }
        if (layout) layout->field("Slot "+std::to_string(&slot-animation.skeleton.slots.data())+" groups",begin,
            skeletonOffset+skeletonData.position());
    }

    if (!skeletonData.atEnd()) {
        throw std::runtime_error(
            "FrameSet skeleton did not consume its section exactly"
        );
    }


    // Frames

    std::bitset<65536> frameIds;
    animation.frames.reserve(
        frameCount
    );

    for (
        std::size_t frameIndex = 0;
        frameIndex < frameCount;
        ++frameIndex
    ) {
        Frame frame;

        const auto frameBegin=headersOffset+frameHeaders.position();
        frame.id =
            frameHeaders.readU16();
        const auto label="Frame "+std::to_string(frame.id);
        if (layout) layout->field(label+" id",frameBegin,frameBegin+2);
        if (frameIds.test(frame.id)) {
            throw std::runtime_error("Duplicate animation frame ID");
        }
        frameIds.set(frame.id);

        const auto slotCount =
            frameHeaders.readU8();

        if (
            slotCount >
            animation.skeleton.slots.size()
        ) {
            throw std::runtime_error(
                "FrameSet frame references more slots than its skeleton owns"
            );
        }

        for (
            std::size_t slotIndex = 0;
            slotIndex < slotCount;
            ++slotIndex
        ) {
            const auto flagBegin=flagsOffset+flags.position();
            const auto sourceFlags =
                flags.readU8();
            const auto transformLabel=label+" slot "+std::to_string(slotIndex);
            if (layout) layout->field(transformLabel+" flags",flagBegin,flagBegin+1);
            if (sourceFlags > 7) {
                throw std::runtime_error("Invalid animation transform flags");
            }

            if (sourceFlags == 0) {
                continue;
            }

            const TransformType transformType =
                animation.skeleton.slots[
                    slotIndex
                ].type;

            const int defaultValue =
                transformType ==
                    TransformType::Scale
                    ? 128
                    : 0;

            FrameTransform transform;

            transform.slot =
                static_cast<std::uint16_t>(
                    slotIndex
                );

            transform.x = defaultValue;
            transform.y = defaultValue;
            transform.z = defaultValue;

            if (sourceFlags & 1) {
                const auto begin=valuesOffset+values.position();
                transform.x=values.readSignedSmart();
                if (layout) layout->field(transformLabel+" x",begin,valuesOffset+values.position());
            }

            if (sourceFlags & 2) {
                const auto begin=valuesOffset+values.position();
                transform.y=values.readSignedSmart();
                if (layout) layout->field(transformLabel+" y",begin,valuesOffset+values.position());
            }

            if (sourceFlags & 4) {
                const auto begin=valuesOffset+values.position();
                transform.z=values.readSignedSmart();
                if (layout) layout->field(transformLabel+" z",begin,valuesOffset+values.position());
            }

            frame.transforms.push_back(
                transform
            );
        }

        const auto delayBegin=delaysOffset+delays.position();
        frame.delay=delays.readU8();
        if (layout) layout->field(label+" delay",delayBegin,delayBegin+1);

        animation.frames.push_back(
            std::move(frame)
        );
    }

    if (
        !frameHeaders.atEnd() ||
        !flags.atEnd() ||
        !values.atEnd() ||
        !delays.atEnd()
    ) {
        throw std::runtime_error(
            "FrameSet streams were not consumed exactly"
        );
    }


    if (layout)
        layout->add(
            "Footer",
            payload.size() - FooterSize,
            FooterSize);

    return animation;
}

}
