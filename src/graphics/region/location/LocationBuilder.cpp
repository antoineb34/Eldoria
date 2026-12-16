#include "LocationBuilder.h"
#include "appearance/LocationAppearanceBuilder.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace eld::graphics {

namespace {

constexpr float ModelScale =
    1.0f / 128.0f;

constexpr float QuarterTurnRadians =
    1.57079632679f;

constexpr float EighthTurnRadians =
    0.78539816339f;


float sourceContourDelta(
    const eld::world::Location& location,
    float modelX,
    float modelZ
) {
    // World heights are source terrain heights * (-1 / 128).
    // Convert the classic hillskew delta back into source-model units.
    const float southwest =
        location.groundHeights[0];

    const float southeast =
        location.groundHeights[1];

    const float northeast =
        location.groundHeights[2];

    const float northwest =
        location.groundHeights[3];


    const float x =
        (modelX + 64.0f) /
        128.0f;

    const float z =
        (modelZ + 64.0f) /
        128.0f;


    const float south =
        southwest +
        (
            southeast -
            southwest
        ) *
        x;

    const float north =
        northwest +
        (
            northeast -
            northwest
        ) *
        x;

    const float height =
        south +
        (
            north -
            south
        ) *
        z;


    const float average =
        (
            southwest +
            southeast +
            northeast +
            northwest
        ) *
        0.25f;


    return
        -(height - average) *
        128.0f;
}

void contourToGround(
    eld::assets::model::Model& mesh,
    const eld::world::Location& location
) {
    for (
        auto& vertex :
        mesh.vertices
    ) {
        vertex.y +=
            sourceContourDelta(
                location,
                vertex.x,
                vertex.z
            );
    }
}

std::uint8_t modelTypeForShape(
    std::uint8_t shape
) {
    if (shape == 11) {
        return 10;
    }

    if (
        shape >= 5 &&
        shape <= 8
    ) {
        return 4;
    }

    return shape;
}


eld::render::RenderObject objectFor(
    const std::shared_ptr<const eld::render::RenderModel>& model,
    eld::render::Transform transform
) {
    eld::render::RenderObject object;

    object.model =
        model;

    object.transform =
        transform;

    object.visible =
        true;

    return object;
}


void applyYaw(
    eld::render::Transform& transform,
    float radians
) {
    transform.rotation.y -=
        radians;
}


void applySceneOffset(
    eld::render::Transform& transform,
    int sourceX,
    int sourceZ
) {
    transform.position.x +=
        static_cast<float>(
            sourceX
        ) /
        128.0f;

    transform.position.z -=
        static_cast<float>(
            sourceZ
        ) /
        128.0f;
}

}


std::shared_ptr<const render::RenderModel> buildPlacedLocationModel(
    LocationAppearanceBuilder& appearances, const world::Location& location, std::uint8_t modelType, int modelRotation
) {
    if (!location.definition) return {};
    if (!location.definition->contouredGround) {
        return appearances.build(location.id, *location.definition, modelType, modelRotation);
    }
    return appearances.build(location.id, *location.definition, modelType, modelRotation,
        [&](assets::model::Model& mesh) { contourToGround(mesh, location); });
}

namespace {

eld::render::Transform locationRenderTransform(
    eld::world::TerrainOrigin origin,
    const eld::world::Location& location
) {
    eld::render::Transform transform;


    transform.position = {
        location.position.x -
            origin.x,

        location.position.y,

        -(
            location.position.z -
            origin.y)
    };


    transform.scale = {
        ModelScale,
        ModelScale,
        -ModelScale
    };

    if (location.shape == 11) {
        applyYaw(transform, EighthTurnRadians);
    }

    return transform;
}


}

eld::render::Transform locationRenderTransform(
    const eld::world::Region& region,
    const eld::world::Location& location
) {
    return locationRenderTransform(region.origin(), location);
}


namespace {

LocationBuildResult buildLocations(
    eld::world::TerrainOrigin origin,
    const auto& placements,
    std::size_t scenePlane,

    const eld::assets::model::ModelStore& models,
    eld::graphics::ModelLibrary& modelLibrary
) {
    LocationBuildResult result;


    LocationAppearanceBuilder modelBuilder(
        models,
        modelLibrary
    );


    for (std::size_t locationIndex = 0; locationIndex < placements.size(); ++locationIndex) {
        const auto& location = placements[locationIndex];
        if (
            location.tile.plane !=
            static_cast<int>(
                scenePlane
            )
        ) {
            continue;
        }


        ++result.locations;


        if (!location.definition) {
            ++result.missingDefinitions;
            continue;
        }


        const int rotation =
            static_cast<int>(
                eld::world::quarterTurns(
                    location.rotation
                )
            );

        const auto shape =
            location.shape;

        const auto addObject = [&](eld::render::RenderObject object) {
            result.objects.push_back({locationIndex, std::move(object)});
        };


        // ----------------------------------------------------
        // L-shaped wall:
        // two separately rotated model pieces.
        // ----------------------------------------------------

        if (shape == 2) {
            const int nextRotation =
                (rotation + 1) & 3;


            const auto first =
                buildPlacedLocationModel(modelBuilder,
                    location,
                    2,
                    rotation + 4
                );


            if (first) {
                addObject(
                    objectFor(
                        first,
                        locationRenderTransform(
                            origin,
                            location
                        )
                    )
                );
            }


            const auto second =
                buildPlacedLocationModel(modelBuilder,
                    location,
                    2,
                    nextRotation
                );


            if (second) {
                addObject(
                    objectFor(
                        second,
                        locationRenderTransform(
                            origin,
                            location
                        )
                    )
                );
            }


            continue;
        }


        // ----------------------------------------------------
        // Wall decorations 4..8 all use model type 4,
        // rotation 0. Their visual orientation happens here.
        // ----------------------------------------------------

        if (
            shape >= 4 &&
            shape <= 8
        ) {
            const auto variant =
                buildPlacedLocationModel(modelBuilder,
                    location,
                    4,
                    0
                );


            if (!variant) {
                continue;
            }


            if (
                shape == 4 ||
                shape == 5
            ) {
                auto transform =
                    locationRenderTransform(
                        origin,
                        location
                    );


                applyYaw(
                    transform,
                    static_cast<float>(
                        rotation
                    ) *
                    QuarterTurnRadians
                );


                addObject(
                    objectFor(
                        variant,
                        transform
                    )
                );


                continue;
            }


            constexpr std::array<int, 4>
                InsetX{
                    53, -53, -53, 53
                };

            constexpr std::array<int, 4>
                InsetZ{
                    -53, -53, 53, 53
                };

            constexpr std::array<int, 4>
                OutsetX{
                    -45, 45, 45, -45
                };

            constexpr std::array<int, 4>
                OutsetZ{
                    45, 45, -45, -45
                };


            auto inset =
                locationRenderTransform(
                    origin,
                    location
                );

            applySceneOffset(
                inset,
                InsetX[rotation],
                InsetZ[rotation]
            );

            applyYaw(
                inset,
                static_cast<float>(
                    rotation
                ) *
                    QuarterTurnRadians +
                EighthTurnRadians
            );


            auto outset =
                locationRenderTransform(
                    origin,
                    location
                );

            applySceneOffset(
                outset,
                OutsetX[rotation],
                OutsetZ[rotation]
            );

            applyYaw(
                outset,
                static_cast<float>(
                    rotation
                ) *
                    QuarterTurnRadians +
                5.0f *
                    EighthTurnRadians
            );


            if (shape == 6) {
                addObject(
                    objectFor(
                        variant,
                        inset
                    )
                );
            }
            else if (shape == 7) {
                addObject(
                    objectFor(
                        variant,
                        outset
                    )
                );
            }
            else {
                CameraDependentLocation
                    cameraLocation;
                cameraLocation.locationIndex = locationIndex;

                cameraLocation.scenePlane =
                    static_cast<std::uint8_t>(
                        scenePlane
                    );

                cameraLocation.inset =
                    objectFor(
                        variant,
                        inset
                    );

                cameraLocation.outset =
                    objectFor(
                        variant,
                        outset
                    );

                result.cameraDependent.push_back(
                    std::move(
                        cameraLocation
                    )
                );
            }


            continue;
        }


        // ----------------------------------------------------
        // Ordinary objects, walls, roofs, ground decorations.
        // ----------------------------------------------------

        const auto variant =
            buildPlacedLocationModel(modelBuilder,
                location,
                modelTypeForShape(
                    shape
                ),
                rotation
            );


        if (!variant) {
            continue;
        }


        addObject(objectFor(variant, locationRenderTransform(origin, location)));
    }


    result.modelVariants =
        modelBuilder.createdVariants();

    result.missingModels =
        modelBuilder.missingModels();


    return result;
}

}

LocationBuildResult LocationBuilder::build(
    const eld::world::Region& region, std::size_t scenePlane,
    const eld::assets::model::ModelStore& models,
    ModelLibrary& modelLibrary
) const {
    return buildLocations(region.origin(), region.locations(), scenePlane, models, modelLibrary);
}

LocationBuildResult LocationBuilder::build(
    eld::world::TerrainOrigin origin, std::span<const eld::world::Location> placements, std::size_t scenePlane,
    const eld::assets::model::ModelStore& models,
    ModelLibrary& modelLibrary
) const {
    return buildLocations(origin, placements, scenePlane, models, modelLibrary);
}

}
