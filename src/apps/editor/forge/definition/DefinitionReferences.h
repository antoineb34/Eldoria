#pragma once

#include "cache/Cache.h"
#include "definition/DefinitionCommand.h"
#include "session/Validation.h"

namespace eld::forge {

enum class DefinitionReferenceFamily : std::uint8_t {
    Model, Texture, IdentityKit, Item, Location, Npc, Sequence, Frame, Varbit, Varp, Count
};

struct DefinitionReferenceTarget {
    DefinitionReferenceFamily asset;
    std::uint16_t id;
    bool operator==(const DefinitionReferenceTarget&) const = default;
};

using DefinitionReference = std::pair<std::string, DefinitionReferenceTarget>;
std::vector<DefinitionReference> definitionReferences(const DefinitionDraft& draft);
struct ResolvedDefinitionReference {
    std::string field;
    DefinitionReferenceTarget target;
    bool present;
    std::optional<std::string> error;
};

std::vector<ResolvedDefinitionReference> inspectDefinitionReferences(const cache::Cache& cache,
                                                                    const DefinitionDraft& draft);


Validation validateDefinitionReferences(const cache::Cache& cache,
                                        const DefinitionDraft& draft,
                                        const DefinitionDraft& inherited);

}
