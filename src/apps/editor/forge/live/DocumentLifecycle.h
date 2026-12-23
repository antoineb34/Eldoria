#pragma once

namespace eld::forge::live {

// Journal durability and user-visible saved state are independent.
// The workspace owns the checkpoint recipe and decides who may mutate
// it; this small policy owns only the document's save/discard state.
enum class DocumentDiscard { Unmanaged, CollaboratorConflict, Remove, Restore, Keep };

struct DocumentLifecycle {
    bool managed=false;
    bool dirty=false;
    bool collaboratorEdited=false;

    void open(bool explicitSave) noexcept {
        managed=explicitSave;
        dirty=explicitSave;
        collaboratorEdited=false;
    }
    void edited(bool owner) noexcept {
        if (!managed) return;
        dirty=true;
        collaboratorEdited=collaboratorEdited || !owner;
    }
    void saved() noexcept {
        managed=true;
        dirty=false;
        collaboratorEdited=false;
    }
    DocumentDiscard discard(bool hasCheckpoint) const noexcept {
        if (!managed) return DocumentDiscard::Unmanaged;
        if (collaboratorEdited) return DocumentDiscard::CollaboratorConflict;
        if (!hasCheckpoint) return DocumentDiscard::Remove;
        return dirty ? DocumentDiscard::Restore : DocumentDiscard::Keep;
    }
};

}
