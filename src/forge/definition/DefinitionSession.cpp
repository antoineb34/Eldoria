#include "definition/DefinitionSession.h"

#include <array>
#include <tuple>
#include <nlohmann/json.hpp>

#include "definition/DefinitionFields.h"
#include "definition/floor/FloorStore.h"
#include "definition/identity_kit/IdentityKitStore.h"
#include "definition/item/ItemStore.h"
#include "definition/location/LocationStore.h"
#include "definition/message/MessageStore.h"
#include "definition/message_animation/MessageAnimationStore.h"
#include "definition/npc/NpcStore.h"
#include "definition/parameter/ParameterStore.h"
#include "definition/sequence/SequenceStore.h"
#include "definition/spot_animation/SpotAnimationStore.h"
#include "definition/varbit/VarbitStore.h"
#include "definition/varp/VarpStore.h"
#include "definition/widget/WidgetStore.h"
#include "definition/widget/WidgetEncoder.h"
#include "definition/widget/WidgetDecoder.h"

namespace eld::forge {
namespace {

constexpr std::array<std::string_view, std::variant_size_v<DefinitionDraft>> Names{
    "floor", "identity_kit", "item", "location", "message", "message_animation",
    "npc", "parameter", "sequence", "spot_animation", "varbit", "varp", "widget"
};

using Families = std::tuple<
    std::tuple<floor::FloorStore, floor::FloorEncoder, floor::FloorDecoder>,
    std::tuple<identity_kit::IdentityKitStore, identity_kit::IdentityKitEncoder, identity_kit::IdentityKitDecoder>,
    std::tuple<item::ItemStore, item::ItemEncoder, item::ItemDecoder>,
    std::tuple<location::LocationStore, location::LocationEncoder, location::LocationDecoder>,
    std::tuple<message::MessageStore, message::MessageEncoder, message::MessageDecoder>,
    std::tuple<message_animation::MessageAnimationStore, message_animation::MessageAnimationEncoder, message_animation::MessageAnimationDecoder>,
    std::tuple<npc::NpcStore, npc::NpcEncoder, npc::NpcDecoder>,
    std::tuple<parameter::ParameterStore, parameter::ParameterEncoder, parameter::ParameterDecoder>,
    std::tuple<sequence::SequenceStore, sequence::SequenceEncoder, sequence::SequenceDecoder>,
    std::tuple<spot_animation::SpotAnimationStore, spot_animation::SpotAnimationEncoder, spot_animation::SpotAnimationDecoder>,
    std::tuple<varbit::VarbitStore, varbit::VarbitEncoder, varbit::VarbitDecoder>,
    std::tuple<varp::VarpStore, varp::VarpEncoder, varp::VarpDecoder>,
    std::tuple<interface::WidgetStore, interface::WidgetEncoder, interface::WidgetDecoder>
>;

template<class Action, std::size_t... Indices>
void dispatch(DefinitionFamily family, Action action, std::index_sequence<Indices...>) {
    const auto index = static_cast<std::size_t>(family);
    const bool found = ((index == Indices && (action.template operator()<std::tuple_element_t<Indices, Families>>(), true)) || ...);
    if (!found) throw ForgeError(ErrorKind::Target, "Unknown definition family");
}

template<class Action>
void dispatch(DefinitionFamily family, Action action) {
    dispatch(family, std::move(action), std::make_index_sequence<std::tuple_size_v<Families>>{});
}

}

std::string_view definitionFamilyName(DefinitionFamily family) {
    return Names.at(static_cast<std::size_t>(family));
}

DefinitionFamily definitionFamily(std::string_view name) {
    const auto found = std::ranges::find(Names, name);
    if (found == Names.end()) throw ForgeError(ErrorKind::Target, "Unknown definition family " + std::string(name));
    return static_cast<DefinitionFamily>(found - Names.begin());
}

DefinitionSession::DefinitionSession(const cache::Cache& cache, DefinitionTarget target)
    : DefinitionSession(std::make_shared<definition::DefinitionArchive>(cache, target.family == DefinitionFamily::Widget ? 3 : 2), target) {}

DefinitionSession::DefinitionSession(std::shared_ptr<definition::DefinitionArchive> archive, DefinitionTarget target)
    : archive_(std::move(archive)), target_(target) {
    if (!archive_) throw ForgeError(ErrorKind::Target, "Definition authoring requires a configuration archive");
    dispatch(target.family, [&]<class Family> {
        using Store = std::tuple_element_t<0, Family>;
        if (target.id) {
            original_ = *Store(archive_).read(*target.id);
        } else {
            original_ = typename Store::DefinitionType{};
        }
    });
    draft_ = original_;
}

void DefinitionSession::replace(DefinitionDraft draft) {
    if (draft.index() != original_.index()) throw ForgeError(ErrorKind::Target, "Definition has the wrong family");
    if (draft == draft_) return;
    history_.record(draft_);
    draft_ = std::move(draft);
}

void DefinitionSession::execute(const DefinitionCommand& command) {
    auto next = draft_;
    applyDefinitionFields(next, readDefinitionFields(command.fields));
    replace(std::move(next));
}

void DefinitionSession::execute(const CommandSequence& sequence) {
    if (sequence.target != CommandTarget{target_}) throw ForgeError(ErrorKind::Target, "Recipe targets a different definition");
    for (std::size_t index = 0; index < sequence.commands.size(); ++index) {
        try {
            const auto* command = std::get_if<DefinitionCommand>(&sequence.commands[index]);
            if (!command) throw ForgeError(ErrorKind::Recipe, "Expected a definition command");
            execute(*command);
        } catch (const ForgeError& error) {
            throw ForgeError(error.kind(), "Command " + std::to_string(index + 1) + ": " + error.what());
        }
    }
}

std::string DefinitionSession::inspect() const {
    return definitionFields(draft_).dump(2);
}

std::string DefinitionSession::compare() const {
    return nlohmann::json::diff(definitionFields(original_), definitionFields(draft_)).dump(2);
}

CommandSequence DefinitionSession::recipe() const {
    return {target_, {DefinitionCommand{inspect()}}};
}

Validation DefinitionSession::validate() const {
    try {
        dispatch(target_.family, [&]<class Family> {
            using Definition = typename std::tuple_element_t<0, Family>::DefinitionType;
            using Encoder = std::tuple_element_t<1, Family>;
            using Decoder = std::tuple_element_t<2, Family>;
            const auto& value = std::get<Definition>(draft_);
            if constexpr (std::is_same_v<Definition, interface::WidgetDefinition>) {
                if (target_.id && std::get<Definition>(original_).parentId != value.parentId) {
                    throw std::invalid_argument("Updating a widget cannot change its native parent group");
                }
            }
            const auto encoded = Encoder{}.encode(value);
            if constexpr (!std::is_same_v<Definition, interface::WidgetDefinition>) {
                if (Decoder{}.decode(encoded) != value) {
                    throw std::invalid_argument("Definition cannot round-trip through its native codec");
                }
            }
        });
        return {};
    } catch (const std::exception& error) {
        return {{{ErrorKind::Compilation, error.what()}}};
    }
}

bool DefinitionSession::undo() { return history_.undo(draft_); }
bool DefinitionSession::redo() { return history_.redo(draft_); }

void DefinitionSession::rollback() {
    draft_ = original_;
    history_.clear();
}

DefinitionTarget DefinitionSession::commit() {
    const auto validation = validate();
    if (!validation.valid()) throw ForgeError(ErrorKind::Compilation, validation.errors.front().message);

    // Allocate the post-commit draft copy before doing any I/O.
    auto published = draft_;
    try {
        dispatch(target_.family, [&]<class Family> {
            using Store = std::tuple_element_t<0, Family>;
            using Definition = typename Store::DefinitionType;
            Store store(archive_);
            const auto& value = std::get<Definition>(published);
            if (target_.id) {
                store.update(*target_.id, value, &std::get<Definition>(original_));
            } else {
                target_.id = store.create(value);
            }
            if constexpr (std::is_same_v<Definition, interface::WidgetDefinition>) {
                published = *store.read(*target_.id);
                draft_ = published;
            }
        });
    } catch (const cache::WriteConflict& error) {
        throw ForgeError(ErrorKind::Conflict, error.what());
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Publication, error.what());
    }
    original_ = std::move(published);
    history_.clear();
    return target_;
}

}
