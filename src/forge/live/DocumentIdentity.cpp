#include "live/DocumentIdentity.h"

#include <cstdint>
#include <variant>

#include "command/LiveDraftPolicy.h"

namespace eld::forge::live {
namespace {

using Key = std::optional<std::string>;

struct NativeKey {
    Key operator()(const DefinitionTarget& target) const {
        if (!target.id) return std::nullopt;
        return "definition/" + std::string(definitionFamilyName(target.family)) + "/" + std::to_string(*target.id);
    }

    Key operator()(animation::FrameTarget target) const {
        if (!target.fileId) return std::nullopt;
        return "frame_set/" + std::to_string(*target.fileId);
    }

    // The active region set can expand without changing the world identity.
    Key operator()(const WorldTarget&) const { return "world"; }

    Key operator()(const ModelTarget& target) const { return std::visit(*this, target); }
    Key operator()(StoredModel target) const { return "model/" + std::to_string(target.id); }
    Key operator()(const ImportedModel& target) const {
        if (!target.replace) return std::nullopt;
        return (*this)(StoredModel{*target.replace});
    }
    Key operator()(NewModel) const { return std::nullopt; }
    Key operator()(FittedModel) const { return std::nullopt; }

    Key operator()(const ImageTarget& target) const { return std::visit(*this, target); }
    Key operator()(TextureTarget target) const { return "image/texture/" + std::to_string(target.id); }
    Key operator()(SpriteTarget target) const {
        return "image/sprite/" + std::to_string(static_cast<std::uint16_t>(target.archive)) + "/" +
            std::to_string(target.member) + "/" + std::to_string(target.frame);
    }
    Key operator()(TitleBackground) const { return "image/title"; }
    Key operator()(const BlankImage&) const { return std::nullopt; }
    Key operator()(const ImportedImage&) const { return std::nullopt; }
};

}

std::optional<std::string> nativeDocumentKey(const CommandTarget& target) {
    return std::visit(NativeKey{}, target);
}

std::string documentIdentity(std::string_view profile, std::string_view snapshot,
                             const CommandTarget& target, std::string_view draftName) {
    // Length prefixes make the two caller-supplied components unambiguous
    // even for future profile or snapshot names containing separators.
    auto prefix = std::to_string(profile.size()) + ":" + std::string(profile) + "/" +
                  std::to_string(snapshot.size()) + ":" + std::string(snapshot) + "/";
    if (const auto key = nativeDocumentKey(target)) return prefix + *key;
    return prefix + "temporary/" + std::string(liveDraftPolicy(target).family) + "/" + std::string(draftName);
}

}
