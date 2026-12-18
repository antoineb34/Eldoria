#include "relationship/AssetAppearance.h"
#include "relationship/AssetRelationships.h"
#include "Assets.h"

#include <map>
#include <exception>
#include <utility>

namespace eld::asset {
namespace {

using K = AssetKind;
using S = ReferenceStatus;

template<class Range>
void collectRecolors(
    AssetAppearanceResult& result,
    const Range& recolors) {

    for (std::size_t i=0;i<recolors.size();++i) {
        result.recolors.push_back({
            i,recolors[i].source,recolors[i].destination
        });
    }
}

template<class Definition>
void collectSlots(
    AssetAppearanceResult& result,
    const Definition& definition) {

    for (std::size_t i=0;
         i<definition.recolorSources.size();++i) {

        const auto from = definition.recolorSources[i];
        const auto to = definition.recolorDestinations[i];

        if (from || to) {
            result.recolors.push_back({i,from,to});

            if (!from || !to) {
                result.complete = false;
                result.diagnostics.push_back(
                    "Incomplete recolor slot "+
                    std::to_string(i));
            }
        }
    }
}

}

AssetAppearanceResult AssetAppearance::inspect(
    AssetIdentity source) const {

    AssetAppearanceResult result{source};

    const AssetRelationships relationships(assets_);

    switch (source.kind) {
        case K::Model:
        case K::Npc:
        case K::Location:
        case K::Item:
        case K::IdentityKit:
        case K::SpotAnimation:
            break;

        default:
            result.status = S::Unsupported;
            return result;
    }

    const auto native = relationships.direct(source);

    result.status = native.status;

    if (native.status != S::Resolved) {
        result.diagnostics.push_back(native.diagnostic);
        return result;
    }

    result.complete = true;

    std::map<AssetIdentity,TextureUsage> textures;

    const auto collectTextures = [&](
        const AssetRelationshipsResult& model,
        const AssetReference* component) {

        if (model.status != S::Resolved) {
            result.complete = false;

            result.diagnostics.push_back(
                "Model #"+std::to_string(model.source.id)+
                ": "+model.diagnostic);

            return;
        }

        for (const auto& ref : model.references) {
            if (ref.target.kind != K::Texture)
                continue;

            auto& usage = textures.try_emplace(
                ref.target,
                TextureUsage{ref.target}).first->second;

            if (component)
                usage.components.push_back(*component);
        }
    };

    if (source.kind == K::Model) {
        collectTextures(native,nullptr);
    } else {
        std::map<AssetIdentity,AssetRelationshipsResult> models;

        for (auto component : native.references) {
            if (component.target.kind != K::Model)
                continue;

            auto found = models.find(component.target);

            if (found == models.end()) {
                found = models.emplace(
                    component.target,
                    relationships.direct(component.target)
                ).first;
            }

            component.status = found->second.status;
            component.diagnostic = found->second.diagnostic;

            result.components.push_back(component);

            collectTextures(found->second,&component);
        }
    }

    for (auto& [identity,usage] : textures) {
        usage.status = relationships.resolve(
            identity,&usage.diagnostic);

        if (usage.status != S::Resolved)
            result.complete = false;

        result.textures.push_back(std::move(usage));
    }

    try {
        switch (source.kind) {
            case K::Npc:
                collectRecolors(result,
                    assets_.npcs.read(source.id)->recolors);
                break;

            case K::Location:
                collectRecolors(result,
                    assets_.locations.read(source.id)->recolors);
                break;

            case K::Item:
                collectRecolors(result,
                    assets_.items.read(source.id)->recolors);
                break;

            case K::IdentityKit:
                collectSlots(result,
                    *assets_.identityKits.read(source.id));
                break;

            case K::SpotAnimation:
                collectSlots(result,
                    *assets_.spotAnimations.read(source.id));
                break;

            default:
                break;
        }
    } catch (const std::exception& error) {
        result.complete = false;
        result.diagnostics.push_back(error.what());
    }

    return result;
}

} // namespace eld::asset
