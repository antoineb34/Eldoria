#include "relationship/AssetRelationships.h"

#include "Assets.h"

#include <exception>
#include <set>
#include <utility>

namespace eld::asset {
namespace {

using K = AssetKind;
using R = ReferenceRole;

class Collector {
public:
    explicit Collector(AssetRelationshipsResult& result)
        : result_(result) {}

    void add(
        K kind,
        std::uint16_t id,
        R role,
        const char* field,
        std::optional<std::size_t> ordinal = {},
        ReferenceOrigin origin = ReferenceOrigin::Native) {

        result_.references.push_back({
            result_.source,
            {kind,id},
            role,
            origin,
            ordinal,
            field,
            ReferenceStatus::Unchecked,
            {}
        });
    }

    void optional(
        K kind,
        std::optional<std::uint16_t> id,
        R role,
        const char* field,
        std::optional<std::size_t> ordinal = {}) {

        if (id)
            add(kind,*id,role,field,ordinal);
    }

    template<class Range>
    void list(
        K kind,
        const Range& ids,
        R role,
        const char* field) {

        std::size_t ordinal = 0;

        for (const auto& id : ids)
            optional(kind,id,role,field,ordinal++);
    }

private:
    AssetRelationshipsResult& result_;
};

template<class Store>
ReferenceStatus check(
    const Store& store,
    std::uint16_t id) {

    return store.find(id)
        ? ReferenceStatus::Resolved
        : ReferenceStatus::Missing;
}

} // namespace

ReferenceStatus AssetRelationships::resolve(
    AssetIdentity target,
    std::string* diagnostic) const {

    if (diagnostic)
        diagnostic->clear();

    try {
        const auto id = target.id;

        switch (target.kind) {
            case K::InvalidAppearanceSlot:
                if (diagnostic)
                    *diagnostic = "Invalid native appearance slot";
                return ReferenceStatus::Invalid;

            case K::Npc: return check(assets_.npcs,id);
            case K::Location: return check(assets_.locations,id);
            case K::Item: return check(assets_.items,id);
            case K::SpotAnimation: return check(assets_.spotAnimations,id);
            case K::Region: return check(assets_.regions,id);
            case K::Widget: return check(assets_.widgets,id);

            case K::Model: return check(assets_.models,id);
            case K::Texture: return check(assets_.textures,id);
            case K::FrameSet:
            case K::Skeleton:
                return check(assets_.frames,id);
            case K::Frame:
                return assets_.frames.findFrame(id)
                    ? ReferenceStatus::Resolved
                    : ReferenceStatus::Missing;

            case K::Sprite: return check(assets_.sprites,id);
            case K::TitleSprite: return check(assets_.titleSprites,id);
            case K::Font: return check(assets_.fonts,id);
            case K::Midi: return check(assets_.midi,id);

            case K::Sequence: return check(assets_.sequences,id);
            case K::IdentityKit: return check(assets_.identityKits,id);
            case K::Floor: return check(assets_.floors,id);
            case K::Parameter: return check(assets_.parameters,id);
            case K::Varbit: return check(assets_.varbits,id);
            case K::Varp: return check(assets_.varps,id);
            case K::Message: return check(assets_.messages,id);
            case K::MessageAnimation:
                return check(assets_.messageAnimations,id);
        }
    } catch (const std::exception& error) {
        if (diagnostic)
            *diagnostic = error.what();

        return ReferenceStatus::Invalid;
    }

    return ReferenceStatus::Unsupported;
}

AssetRelationshipsResult AssetRelationships::direct(
    AssetIdentity source,
    bool resolveTargets) const {

    AssetRelationshipsResult result{source};

    result.status = resolve(source,&result.diagnostic);

    if (result.status != ReferenceStatus::Resolved)
        return result;

    Collector c(result);
    const auto id = source.id;

    try {
        switch (source.kind) {
            case K::Npc: {
                const auto d = assets_.npcs.read(id);

                c.list(K::Model,d->modelIds,
                       R::BodyModel,"modelIds");

                c.list(K::Model,d->headModelIds,
                       R::HeadModel,"headModelIds");

                c.list(K::Model,d->additionalModelIds,
                       R::AdditionalModel,"additionalModelIds");

                c.optional(K::Sequence,d->idleAnimationId,
                           R::IdleAnimation,"idleAnimationId");

                c.optional(K::Sequence,d->walkAnimationId,
                           R::WalkAnimation,"walkAnimationId");

                c.optional(K::Sequence,d->turnAroundAnimationId,
                           R::TurnAroundAnimation,"turnAroundAnimationId");

                c.optional(K::Sequence,d->turnLeftAnimationId,
                           R::TurnLeftAnimation,"turnLeftAnimationId");

                c.optional(K::Sequence,d->turnRightAnimationId,
                           R::TurnRightAnimation,"turnRightAnimationId");

                c.optional(K::Varbit,d->morphVarbitId,
                           R::MorphVarbit,"morphVarbitId");

                c.optional(K::Varp,d->morphVarpId,
                           R::MorphVarp,"morphVarpId");

                for (std::size_t i=0; i<d->morphIds.size(); ++i) {
                    const bool fallback =
                        d->hasMorphFallback &&
                        i+1 == d->morphIds.size();

                    c.optional(K::Npc,d->morphIds[i],
                               fallback ? R::MorphFallback : R::Morph,
                               "morphIds",i);
                }

                // Head icon mapping is not yet resolved.
                result.complete = !d->headIconId;
                break;
            }

            case K::Location: {
                const auto d = assets_.locations.read(id);

                for (std::size_t i=0; i<d->models.size(); ++i)
                    c.add(K::Model,d->models[i].id,
                          R::LocationModel,"models",i);

                c.optional(K::Sequence,d->animationId,
                           R::Animation,"animationId");

                c.optional(K::Varbit,d->morphVarbitId,
                           R::MorphVarbit,"morphVarbitId");

                c.optional(K::Varp,d->morphVarpId,
                           R::MorphVarp,"morphVarpId");

                c.list(K::Location,d->morphIds,
                       R::Morph,"morphIds");

                c.optional(K::Location,d->morphFallbackId,
                           R::MorphFallback,"morphFallbackId");

                result.complete =
                    !d->mapFunctionId && !d->mapSceneId;
                break;
            }

            case K::Item: {
                const auto d = assets_.items.read(id);

                c.optional(K::Model,d->inventoryModelId,
                           R::InventoryModel,"inventoryModelId");

                c.list(K::Model,d->maleModelIds,
                       R::MaleModel,"maleModelIds");

                c.list(K::Model,d->femaleModelIds,
                       R::FemaleModel,"femaleModelIds");

                c.list(K::Model,d->maleHeadModelIds,
                       R::MaleHeadModel,"maleHeadModelIds");

                c.list(K::Model,d->femaleHeadModelIds,
                       R::FemaleHeadModel,"femaleHeadModelIds");

                c.optional(K::Item,d->noteItemId,
                           R::NoteItem,"noteItemId");

                c.optional(K::Item,d->noteTemplateId,
                           R::NoteTemplate,"noteTemplateId");

                for (std::size_t i=0; i<d->stackVariants.size(); ++i)
                    c.optional(K::Item,d->stackVariants[i].itemId,
                               R::StackVariant,"stackVariants",i);

                result.complete = !d->opcode10Value;
                break;
            }

            case K::SpotAnimation: {
                const auto d = assets_.spotAnimations.read(id);

                c.optional(K::Model,d->modelId,
                           R::EffectModel,"modelId");

                c.optional(K::Sequence,d->sequenceId,
                           R::Animation,"sequenceId");

                result.complete = true;
                break;
            }

            case K::Frame: {
                const auto owner =
                    assets_.frames.owningFrameSet(id);

                if (!owner) {
                    result.status = ReferenceStatus::Missing;
                    break;
                }

                c.add(K::FrameSet,*owner,
                      R::OwningFrameSet,"frameOwner",
                      {},ReferenceOrigin::Derived);

                c.add(K::Skeleton,*owner,
                      R::EmbeddedSkeleton,"frameOwner.skeleton",
                      {},ReferenceOrigin::Derived);

                result.complete = true;
                break;
            }

            case K::FrameSet: {
                const auto d = assets_.frames.read(id);

                for (std::size_t i=0;i<d->frames.size();++i) {
                    c.add(K::Frame,d->frames[i].id,
                          R::ContainedFrame,"frames.id",i);
                }

                c.add(K::Skeleton,id,
                      R::EmbeddedSkeleton,"skeleton",
                      {},ReferenceOrigin::Derived);

                result.complete = true;
                break;
            }

            case K::Skeleton: {
                c.add(K::FrameSet,id,
                      R::OwningFrameSet,"skeletonOwner",
                      {},ReferenceOrigin::Derived);

                result.complete = true;
                break;
            }

            case K::IdentityKit: {
                const auto d = assets_.identityKits.read(id);

                c.list(K::Model,d->modelIds,
                       R::BodyModel,"modelIds");

                c.list(K::Model,d->headModelIds,
                       R::HeadModel,"headModelIds");

                result.complete = true;
                break;
            }

            case K::Model: {
                const auto d = assets_.models.read(id);

                std::set<std::uint16_t> textures;

                for (const auto& face : d->faces) {
                    if (face.textureId)
                        textures.insert(*face.textureId);
                }

                for (const auto texture : textures)
                    c.add(K::Texture,texture,
                          R::Texture,"faces.textureId");

                result.complete = true;
                break;
            }

            case K::Region: {
                const auto d = assets_.regions.read(id);

                std::set<std::uint16_t> locations;
                std::set<std::uint16_t> underlays;
                std::set<std::uint16_t> overlays;

                for (const auto& location : d->locations)
                    locations.insert(location.definitionId);

                for (const auto& tile : d->tiles) {
                    if (tile.underlay)
                        underlays.insert(
                            static_cast<std::uint16_t>(
                                tile.underlay-1));

                    if (tile.overlay)
                        overlays.insert(
                            static_cast<std::uint16_t>(
                                tile.overlay-1));
                }

                for (const auto target : locations)
                    c.add(K::Location,target,
                          R::RegionLocation,
                          "locations.definitionId");

                for (const auto target : underlays)
                    c.add(K::Floor,target,
                          R::UnderlayFloor,
                          "tiles.underlay");

                for (const auto target : overlays)
                    c.add(K::Floor,target,
                          R::OverlayFloor,
                          "tiles.overlay");

                result.complete = true;
                break;
            }

            case K::Floor: {
                const auto d = assets_.floors.read(id);

                c.optional(K::Texture,d->textureId,
                           R::Texture,"textureId");

                result.complete = true;
                break;
            }

            case K::Sequence: {
                const auto d = assets_.sequences.read(id);

                for (std::size_t i=0; i<d->frames.size(); ++i) {
                    const auto& frame = d->frames[i];

                    c.add(K::Frame,frame.primaryFrameId,
                          R::PrimaryFrame,"frames.primaryFrameId",i);

                    c.optional(K::Frame,frame.secondaryFrameId,
                               R::SecondaryFrame,
                               "frames.secondaryFrameId",i);
                }

                const auto equipment = [&](
                    std::optional<std::uint16_t> slot,
                    R role,
                    const char* field) {

                    if (!slot || *slot == 0)
                        return;

                    if (*slot >= 512) {
                        c.add(K::Item,*slot-512,role,field);
                    } else if (*slot >= 256) {
                        c.add(K::IdentityKit,*slot-256,role,field);
                    } else {
                        c.add(K::InvalidAppearanceSlot,
                              *slot,role,field);

                        auto& reference = result.references.back();
                        reference.status = ReferenceStatus::Invalid;
                        reference.diagnostic =
                            "Invalid native appearance slot";
                    }
                };

                equipment(d->shieldItemId,
                          R::ShieldOverride,"shieldItemId");

                equipment(d->weaponItemId,
                          R::WeaponOverride,"weaponItemId");

                result.complete = !d->packedData;

                break;
            }

            case K::Varbit: {
                const auto d = assets_.varbits.read(id);

                c.optional(K::Varp,d->varpId,
                           R::Variable,"varpId");

                result.complete = true;
                break;
            }

            case K::Widget: {
                const auto d = assets_.widgets.read(id);

                c.optional(K::Widget,d->parentId,
                           R::ParentWidget,"parentId");

                c.optional(K::Widget,d->hoverId,
                           R::HoverWidget,"hoverId");

                for (std::size_t i=0; i<d->children.size(); ++i)
                    c.add(K::Widget,d->children[i].id,
                          R::ChildWidget,"children",i);

                c.optional(K::Model,d->modelId,
                           R::BodyModel,"modelId");

                c.optional(K::Model,d->secondaryModelId,
                           R::BodyModel,"secondaryModelId");

                c.optional(K::Sequence,d->animationId,
                           R::Animation,"animationId");

                c.optional(K::Sequence,d->secondaryAnimationId,
                           R::Animation,"secondaryAnimationId");

                // Sprite strings, scripts and font slots need
                // dedicated reference interpretation.
                result.complete = false;
                break;
            }

            case K::Texture:
            case K::Midi:
                result.complete = true;
                break;

            default:
                // Not yet enumerated. Never report an
                // unimplemented family as dependency-free.
                result.complete = false;
                break;
        }

        if (resolveTargets) {
            for (auto& reference : result.references) {
                reference.status =
                    resolve(reference.target,&reference.diagnostic);
            }
        }

    } catch (const std::exception& error) {
        result.status = ReferenceStatus::Invalid;
        result.diagnostic = error.what();
        result.complete = false;
    }

    return result;
}

} // namespace eld::asset
