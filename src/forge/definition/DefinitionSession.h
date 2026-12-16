#pragma once

#include <string>
#include <variant>

#include "command/CommandSequence.h"
#include "definition/DefinitionArchive.h"
#include "definition/floor/FloorDefinition.h"
#include "definition/identity_kit/IdentityKitDefinition.h"
#include "definition/item/ItemDefinition.h"
#include "definition/location/LocationDefinition.h"
#include "definition/message/MessageDefinition.h"
#include "definition/message_animation/MessageAnimationDefinition.h"
#include "definition/npc/NpcDefinition.h"
#include "definition/parameter/ParameterDefinition.h"
#include "definition/sequence/SequenceDefinition.h"
#include "definition/spot_animation/SpotAnimationDefinition.h"
#include "definition/varbit/VarbitDefinition.h"
#include "definition/varp/VarpDefinition.h"
#include "definition/widget/WidgetDefinition.h"
#include "session/History.h"
#include "session/Validation.h"

namespace eld::forge {

using DefinitionDraft = std::variant<floor::FloorDefinition, identity_kit::IdentityKitDefinition,
    item::ItemDefinition, location::LocationDefinition, message::MessageDefinition,
    message_animation::MessageAnimationDefinition, npc::NpcDefinition, parameter::ParameterDefinition,
    sequence::SequenceDefinition, spot_animation::SpotAnimationDefinition, varbit::VarbitDefinition,
    varp::VarpDefinition, interface::WidgetDefinition>;

class DefinitionSession {
public:
    DefinitionSession(const cache::Cache& cache, DefinitionTarget target);
    DefinitionSession(std::shared_ptr<definition::DefinitionArchive> archive, DefinitionTarget target);

    DefinitionTarget target() const { return target_; }
    const DefinitionDraft& draft() const { return draft_; }

    void replace(DefinitionDraft draft);
    void execute(const DefinitionCommand& command);
    void execute(const CommandSequence& sequence);
    std::string inspect() const;
    std::string compare() const;
    CommandSequence recipe() const;
    Validation validate() const;
    bool undo();
    bool redo();
    void rollback();
    DefinitionTarget commit();

private:
    std::shared_ptr<definition::DefinitionArchive> archive_;
    DefinitionTarget target_;
    DefinitionDraft original_;
    DefinitionDraft draft_;
    History<DefinitionDraft> history_;
};

}
