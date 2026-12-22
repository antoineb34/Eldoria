#include "ModelAnimator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

#include "ModelSkinGroups.h"

namespace eld::graphics {

namespace {

struct PivotState {
    std::int64_t x = 0;
    std::int64_t y = 0;
    std::int64_t z = 0;
};

// A legal signed-smart scale can overflow a 32-bit intermediate, especially
// when several slots affect the same group. Widen before arithmetic and check
// the native coordinate range before converting a mesh float to an integer.
void checkCoordinate(double value) {
    if (!(value >= std::numeric_limits<std::int32_t>::min() &&
          value <= std::numeric_limits<std::int32_t>::max())) {
        throw std::overflow_error("Animation pose exceeds native coordinate range. Reduce scale or offsets.");
    }
}

std::int64_t vertexCoordinate(float value) {
    checkCoordinate(value);
    return static_cast<std::int64_t>(value);
}

float posedCoordinate(std::int64_t value) {
    const auto coordinate = static_cast<float>(value);
    // INT32_MAX itself rounds up to 2^31 in the float mesh.
    checkCoordinate(coordinate);
    return coordinate;
}

template <typename Function>
std::size_t forEachVertexInGroups(
    eld::assets::model::Model& mesh,
    const ModelSkinGroups& groups,
    const std::vector<std::uint8_t>& skinGroups,
    Function&& function
) {
    std::size_t count = 0;

    for (const std::uint8_t groupId : skinGroups) {
        for (
            const std::size_t vertexIndex :
            groups.vertices(groupId)
        ) {
            if (vertexIndex >= mesh.vertices.size()) {
                continue;
            }

            function(mesh.vertices[vertexIndex]);
            ++count;
        }
    }

    return count;
}

void applyPivot(
    eld::assets::model::Model& mesh,
    const ModelSkinGroups& groups,
    const eld::assets::animation::SkeletonSlot& slot,
    int x,
    int y,
    int z,
    PivotState& pivot
) {
    long long totalX = 0;
    long long totalY = 0;
    long long totalZ = 0;
    std::size_t vertexCount = 0;

    forEachVertexInGroups(
        mesh,
        groups,
        slot.groups,
        [&](eld::assets::model::Vertex& vertex) {
            totalX += vertexCoordinate(vertex.x);
            totalY += vertexCoordinate(vertex.y);
            totalZ += vertexCoordinate(vertex.z);
            ++vertexCount;
        }
    );

    if (vertexCount > 0) {
        const auto count = static_cast<std::int64_t>(vertexCount);
        pivot.x = totalX / count + x;
        pivot.y = totalY / count + y;
        pivot.z = totalZ / count + z;
        checkCoordinate(static_cast<double>(pivot.x));
        checkCoordinate(static_cast<double>(pivot.y));
        checkCoordinate(static_cast<double>(pivot.z));
    }
    else {
        pivot.x = x;
        pivot.y = y;
        pivot.z = z;
    }
}

std::size_t applyTranslation(
    eld::assets::model::Model& mesh,
    const ModelSkinGroups& groups,
    const eld::assets::animation::SkeletonSlot& slot,
    int x,
    int y,
    int z
) {
    return forEachVertexInGroups(
        mesh,
        groups,
        slot.groups,
        [&](eld::assets::model::Vertex& vertex) {
            vertex.x = posedCoordinate(vertexCoordinate(vertex.x) + x);
            vertex.y = posedCoordinate(vertexCoordinate(vertex.y) + y);
            vertex.z = posedCoordinate(vertexCoordinate(vertex.z) + z);
        }
    );
}

// The C++20 signed right shift rounds toward negative infinity, matching Java.
std::int64_t arithmeticShift16(std::int64_t value) {
    return value >> 16;
}

const std::array<int, 2048>& rsSineTable() {
    static const std::array<int, 2048> table = [] {
        std::array<int, 2048> values {};

        constexpr double twoPi =
            6.283185307179586476925286766559;

        for (
            std::size_t i = 0;
            i < values.size();
            ++i
        ) {
            const double angle =
                static_cast<double>(i) *
                twoPi /
                2048.0;

            values[i] =
                static_cast<int>(
                    65536.0 *
                    std::sin(angle)
                );
        }

        return values;
    }();

    return table;
}

const std::array<int, 2048>& rsCosineTable() {
    static const std::array<int, 2048> table = [] {
        std::array<int, 2048> values {};

        constexpr double twoPi =
            6.283185307179586476925286766559;

        for (
            std::size_t i = 0;
            i < values.size();
            ++i
        ) {
            const double angle =
                static_cast<double>(i) *
                twoPi /
                2048.0;

            values[i] =
                static_cast<int>(
                    65536.0 *
                    std::cos(angle)
                );
        }

        return values;
    }();

    return table;
}

// Classic RS317 transform type 2.
//
// Each component becomes (value & 0xff) * 8 in the 2048-entry trig table.
// Rotation order is exactly Z -> X -> Y around the current pivot.
std::size_t applyRotation(
    eld::assets::model::Model& mesh,
    const ModelSkinGroups& groups,
    const eld::assets::animation::SkeletonSlot& slot,
    int x,
    int y,
    int z,
    const PivotState& pivot
) {
    const int angleX = (x & 0xff) * 8;
    const int angleY = (y & 0xff) * 8;
    const int angleZ = (z & 0xff) * 8;

    const auto& sine = rsSineTable();
    const auto& cosine = rsCosineTable();

    return forEachVertexInGroups(
        mesh,
        groups,
        slot.groups,
        [&](eld::assets::model::Vertex& vertex) {
            auto vx = vertexCoordinate(vertex.x) - pivot.x;
            auto vy = vertexCoordinate(vertex.y) - pivot.y;
            auto vz = vertexCoordinate(vertex.z) - pivot.z;

            if (angleZ != 0) {
                const int sinZ = sine[angleZ];
                const int cosZ = cosine[angleZ];

                const auto rotatedX =
                    arithmeticShift16(
                        vy * sinZ +
                        vx * cosZ
                    );

                vy =
                    arithmeticShift16(
                        vy * cosZ -
                        vx * sinZ
                    );

                vx = rotatedX;
            }

            if (angleX != 0) {
                const int sinX = sine[angleX];
                const int cosX = cosine[angleX];

                const auto rotatedY =
                    arithmeticShift16(
                        vy * cosX -
                        vz * sinX
                    );

                vz =
                    arithmeticShift16(
                        vy * sinX +
                        vz * cosX
                    );

                vy = rotatedY;
            }

            if (angleY != 0) {
                const int sinY = sine[angleY];
                const int cosY = cosine[angleY];

                const auto rotatedX =
                    arithmeticShift16(
                        vz * sinY +
                        vx * cosY
                    );

                vz =
                    arithmeticShift16(
                        vz * cosY -
                        vx * sinY
                    );

                vx = rotatedX;
            }

            vertex.x = posedCoordinate(vx + pivot.x);
            vertex.y = posedCoordinate(vy + pivot.y);
            vertex.z = posedCoordinate(vz + pivot.z);
        }
    );
}

std::size_t applyScale(
    eld::assets::model::Model& mesh,
    const ModelSkinGroups& groups,
    const eld::assets::animation::SkeletonSlot& slot,
    int x,
    int y,
    int z,
    const PivotState& pivot
) {
    return forEachVertexInGroups(
        mesh,
        groups,
        slot.groups,
        [&](eld::assets::model::Vertex& vertex) {
            vertex.x = posedCoordinate((vertexCoordinate(vertex.x) - pivot.x) * x / 128 + pivot.x);
            vertex.y = posedCoordinate((vertexCoordinate(vertex.y) - pivot.y) * y / 128 + pivot.y);
            vertex.z = posedCoordinate((vertexCoordinate(vertex.z) - pivot.z) * z / 128 + pivot.z);
        }
    );
}

// Classic transform type 5. Only X is used. RS alpha uses 0 = opaque,
// 255 = transparent, and each animation unit changes alpha by x * 8.
std::size_t applyAlpha(
    eld::assets::model::Model& mesh,
    const ModelSkinGroups& groups,
    const eld::assets::animation::SkeletonSlot& slot,
    int x
) {
    std::size_t count = 0;

    for (const std::uint8_t groupId : slot.groups) {
        for (
            const std::size_t faceIndex :
            groups.faces(groupId)
        ) {
            if (faceIndex >= mesh.faces.size()) {
                continue;
            }

            eld::assets::model::Face& face =
                mesh.faces[faceIndex];

            const auto alpha = std::clamp<std::int64_t>(face.alpha + static_cast<std::int64_t>(x) * 8, 0, 255);
            face.alpha = static_cast<std::uint8_t>(alpha);

            ++count;
        }
    }

    return count;
}

void applyTransform(
    eld::assets::model::Model& mesh,
    const ModelSkinGroups& groups,
    const eld::assets::animation::SkeletonSlot& slot,
    int x,
    int y,
    int z,
    PivotState& pivot,
    AnimationApplyStats& stats,
    bool implicit
) {
    switch (slot.type) {
        case eld::assets::animation::TransformType::Pivot:
            applyPivot(
                mesh,
                groups,
                slot,
                x,
                y,
                z,
                pivot
            );

            if (implicit) {
                ++stats.implicitPivots;
            }
            break;

        case eld::assets::animation::TransformType::Translate:
            stats.translatedVertices +=
                applyTranslation(
                    mesh,
                    groups,
                    slot,
                    x,
                    y,
                    z
                );
            break;

        case eld::assets::animation::TransformType::Rotate:
            stats.rotatedVertices +=
                applyRotation(
                    mesh,
                    groups,
                    slot,
                    x,
                    y,
                    z,
                    pivot
                );
            break;

        case eld::assets::animation::TransformType::Scale:
            stats.scaledVertices +=
                applyScale(
                    mesh,
                    groups,
                    slot,
                    x,
                    y,
                    z,
                    pivot
                );
            break;

        case eld::assets::animation::TransformType::Unknown4:
            ++stats.ignoredUnknownType4;
            break;

        case eld::assets::animation::TransformType::Alpha:
            stats.alphaFaces +=
                applyAlpha(
                    mesh,
                    groups,
                    slot,
                    x
                );
            break;

        default:
            break;
    }
}

}

AnimatedModelFrame ModelAnimator::apply(
    const eld::assets::model::Model& source,
    const eld::assets::animation::Frame& frame,
    std::span<const eld::assets::animation::SkeletonSlot> skeleton
) const {
    AnimatedModelFrame result;
    result.mesh = source;

    result.stats =
        applyInPlace(
            result.mesh,
            frame,
            skeleton
        );

    return result;
}

AnimationApplyStats ModelAnimator::applyInPlace(
    eld::assets::model::Model& mesh,
    const eld::assets::animation::Frame& frame,
    std::span<const eld::assets::animation::SkeletonSlot> skeleton
) const {
    const ModelSkinGroups groups =
        ModelSkinGroups::build(mesh);

    AnimationApplyStats stats;
    PivotState pivot;

    int lastExplicitSlot = -1;

    for (
        const eld::assets::animation::FrameTransform& transform :
        frame.transforms
    ) {
        ++stats.explicitTransforms;

        if (transform.slot >= skeleton.size()) {
            ++stats.invalidSkeletonSlots;
            continue;
        }

        const int currentSlot =
            static_cast<int>(transform.slot);

        const eld::assets::animation::SkeletonSlot& current =
            skeleton[transform.slot];

        // Classic decoder/application behavior: when a non-pivot explicit
        // slot is reached, execute the nearest skipped type-0 slot between
        // the previous explicit transform and this one as an implicit pivot.
        if (current.type != eld::assets::animation::TransformType::Pivot) {
            for (
                int candidate = currentSlot - 1;
                candidate > lastExplicitSlot;
                --candidate
            ) {
                if (candidate < 0) {
                    break;
                }

                const eld::assets::animation::SkeletonSlot& skipped =
                    skeleton[
                        static_cast<std::size_t>(candidate)
                    ];

                if (skipped.type == eld::assets::animation::TransformType::Pivot) {
                    applyTransform(
                        mesh,
                        groups,
                        skipped,
                        0,
                        0,
                        0,
                        pivot,
                        stats,
                        true
                    );
                    break;
                }
            }
        }

        applyTransform(
            mesh,
            groups,
            current,
            transform.x,
            transform.y,
            transform.z,
            pivot,
            stats,
            false
        );

        lastExplicitSlot = currentSlot;
    }

    return stats;
}

}
