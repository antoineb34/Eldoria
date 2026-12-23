#pragma once

#include <functional>
#include <cstdint>
#include <vector>

#include "cache/Cache.h"
#include "command/CommandSequence.h"
#include "session/History.h"
#include "session/Validation.h"

namespace eld::forge {

void visitDefinitions(const cache::Cache& cache, DefinitionFamily family,
                      std::uint16_t first, std::uint16_t last,
                      const std::function<bool(std::uint16_t, const DefinitionDraft&)>& visit);

struct DefinitionPreview {
    std::optional<std::size_t> nativeBytes;
    Validation native;
    Validation references;
};

class DefinitionSession {
public:
    DefinitionSession(const cache::Cache& cache, DefinitionTarget target);

    const cache::Cache& sourceCache() const { return cache_; }
    DefinitionTarget target() const { return target_; }
    const DefinitionDraft& draft() const { return draft_; }
    const DefinitionDraft& original() const { return original_; }

    void replace(DefinitionDraft draft);
    void execute(const DefinitionCommand& command);
    void execute(const CommandSequence& sequence);
    std::string inspect() const;
    std::string compare() const;
    CommandSequence recipe() const;
    // Authoritative native encoding shared by CLI inspection and graphical clients.
    std::vector<std::uint8_t> nativeEncoding() const;
    bool modified() const { return draft_ != original_; }
    DefinitionPreview preview() const;
    Validation validate() const;
    bool undo();
    bool redo();
    void rollback();
    // Store an existing draft in an active preview candidate. Reference
    // validation remains a separate step once all dependencies are present.
    void writePreview(const cache::Cache& destination) const;
    DefinitionTarget commit();

private:
    friend class PublicationPlan;
    DefinitionTarget writeDraft() const;
    DefinitionTarget writeTo(const cache::Cache& destination) const;
    cache::Cache cache_;
    DefinitionTarget target_;
    DefinitionDraft original_;
    DefinitionDraft draft_;
    History<DefinitionDraft> history_;
};

}
