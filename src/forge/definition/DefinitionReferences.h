#pragma once

#include "cache/Cache.h"
#include "definition/DefinitionCommand.h"
#include "session/Validation.h"

namespace eld::forge {

Validation validateDefinitionReferences(const cache::Cache& cache,
                                        const DefinitionDraft& draft,
                                        const DefinitionDraft& inherited);

}
