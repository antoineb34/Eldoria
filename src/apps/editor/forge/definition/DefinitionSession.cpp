#include "definition/DefinitionSession.h"

#include <array>
#include <tuple>
#include <nlohmann/json.hpp>

#include "definition/DefinitionFields.h"
#include "definition/DefinitionReferences.h"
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

namespace eld::forge {
namespace {

constexpr std::array<std::string_view, std::variant_size_v<DefinitionDraft>> Names{
    "floor", "identity_kit", "item", "location", "message", "message_animation",
    "npc", "parameter", "sequence", "spot_animation", "varbit", "varp"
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
    std::tuple<varp::VarpStore, varp::VarpEncoder, varp::VarpDecoder>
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

void visitDefinitions(const cache::Cache& cache, DefinitionFamily family,
                      std::uint16_t first, std::uint16_t last,
                      const std::function<bool(std::uint16_t, const DefinitionDraft&)>& visit) {
    dispatch(family, [&]<class Family> {
        using Store = std::tuple_element_t<0, Family>;
        const Store store(cache);
        const auto count = std::min<std::size_t>(store.count(), std::size_t(last) + 1);
        for (std::size_t id = first; id < count; ++id) {
            if (!visit(id, *store.read(id))) break;
        }
    });
}

DefinitionSession::DefinitionSession(const cache::Cache& cache, DefinitionTarget target)
    : cache_(cache), target_(target), original_(emptyDefinition(target.family)) {
    if (target.id && target.copyFrom) throw ForgeError(ErrorKind::Target, "Definition target has both a destination and a duplicate source");
    const auto source = target.id ? target.id : target.copyFrom;
    if (source) {
        dispatch(target.family, [&]<class Family> {
            using Store = std::tuple_element_t<0, Family>;
            original_ = *Store(cache_).read(*source);
        });
    }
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
    applyDefinitionCommand(next, command);
    replace(std::move(next));
}

void DefinitionSession::execute(const CommandSequence& sequence) {
    if (sequence.target != CommandTarget{target_}) throw ForgeError(ErrorKind::Target, "Recipe targets a different definition");
    auto next = draft_;
    for (std::size_t index = 0; index < sequence.commands.size(); ++index) {
        try {
            const auto* command = std::get_if<DefinitionCommand>(&sequence.commands[index]);
            if (!command) throw ForgeError(ErrorKind::Recipe, "Expected a definition command");
            applyDefinitionCommand(next, *command);
        } catch (const ForgeError& error) {
            throw ForgeError(error.kind(), "Command " + std::to_string(index + 1) + ": " + error.what());
        }
    }
    replace(std::move(next));
}

std::string DefinitionSession::inspect() const {
    return definitionFields(draft_).dump(2);
}

std::string DefinitionSession::compare() const {
    return nlohmann::json::diff(definitionFields(original_), definitionFields(draft_)).dump(2);
}

CommandSequence DefinitionSession::recipe() const {
    return {target_, {DefinitionCommand{draft_, std::nullopt}}};
}

std::vector<std::uint8_t> DefinitionSession::nativeEncoding() const {
    std::vector<std::uint8_t> result;
    dispatch(target_.family, [&]<class Family> {
        using Definition = typename std::tuple_element_t<0, Family>::DefinitionType;
        using Encoder = std::tuple_element_t<1, Family>;
        using Decoder = std::tuple_element_t<2, Family>;
        const auto& value = std::get<Definition>(draft_);
        auto encoded = Encoder{}.encode(value);
        if (Decoder{}.decode(encoded) != value)
            throw std::invalid_argument("Definition cannot round-trip through its native codec");
        result.assign(encoded.begin(), encoded.end());
    });
    return result;
}

DefinitionPreview DefinitionSession::preview() const {
    DefinitionPreview result;
    try {
        result.nativeBytes = nativeEncoding().size();
    } catch (const std::exception& error) {
        result.native.errors.push_back({ErrorKind::Compilation, error.what()});
    }
    result.references = validateDefinitionReferences(cache_, draft_, original_);
    return result;
}

Validation DefinitionSession::validate() const {
    auto result = preview();
    auto validation = std::move(result.native);
    validation.errors.insert(validation.errors.end(),
                             std::make_move_iterator(result.references.errors.begin()),
                             std::make_move_iterator(result.references.errors.end()));
    return validation;
}

bool DefinitionSession::undo() { return history_.undo(draft_); }
bool DefinitionSession::redo() { return history_.redo(draft_); }

void DefinitionSession::rollback() {
    draft_ = original_;
    history_.clear();
}

DefinitionTarget DefinitionSession::writeDraft() const {
    const auto validation = validate();
    if (!validation.valid()) throw ForgeError(validation.errors.front().kind, validation.errors.front().message);

    return writeTo(cache_);
}

void DefinitionSession::writePreview(const cache::Cache& destination) const {
    destination.requireStagedWrite();
    if (!target_.id) throw ForgeError(ErrorKind::Target, "Working preview needs an existing native definition");
    writeTo(destination);
}

DefinitionTarget DefinitionSession::writeTo(const cache::Cache& destination) const {
    auto result = target_;
    try {
        dispatch(target_.family, [&]<class Family> {
            using Store = std::tuple_element_t<0, Family>;
            using Definition = typename Store::DefinitionType;
            Store store(destination);
            const auto& value = std::get<Definition>(draft_);
            if (target_.id) {
                store.update(*target_.id, value, &std::get<Definition>(original_));
            } else {
                result.id = store.create(value);
            }
        });
    } catch (const cache::WriteConflict& error) {
        throw ForgeError(ErrorKind::Conflict, error.what());
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Publication, error.what());
    }
    result.copyFrom.reset();
    return result;
}

DefinitionTarget DefinitionSession::commit() {
    if (cache_.isStagedCandidate()) {
        throw ForgeError(ErrorKind::Publication, "A staged definition must be published by its outer plan");
    }
    auto published = draft_;
    target_ = writeDraft();
    original_ = std::move(published);
    history_.clear();
    return target_;
}

}
