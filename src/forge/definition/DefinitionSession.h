#pragma once

#include "cache/Cache.h"
#include "command/CommandSequence.h"
#include "session/History.h"
#include "session/Validation.h"

namespace eld::forge {

struct DefinitionPreview {
    std::optional<std::size_t> nativeBytes;
    Validation native;
    Validation references;
};

class DefinitionSession {
public:
    DefinitionSession(const cache::Cache& cache, DefinitionTarget target);

    DefinitionTarget target() const { return target_; }
    const DefinitionDraft& draft() const { return draft_; }

    void replace(DefinitionDraft draft);
    void execute(const DefinitionCommand& command);
    void execute(const CommandSequence& sequence);
    std::string inspect() const;
    std::string compare() const;
    CommandSequence recipe() const;
    DefinitionPreview preview() const;
    Validation validate() const;
    bool undo();
    bool redo();
    void rollback();
    DefinitionTarget commit();

private:
    friend class PublicationPlan;
    DefinitionTarget writeDraft() const;
    cache::Cache cache_;
    DefinitionTarget target_;
    DefinitionDraft original_;
    DefinitionDraft draft_;
    History<DefinitionDraft> history_;
};

}
