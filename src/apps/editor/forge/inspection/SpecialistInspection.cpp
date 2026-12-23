#include "inspection/AssetInspection.h"

#include <algorithm>
#include <nlohmann/json.hpp>

#include "definition/NativeText.h"
#include "font/FontStore.h"
#include "inspection/WidgetDump.h"
#include "midi/MidiStore.h"
#include "session/Validation.h"
#include "widget/WidgetStore.h"

namespace eld::forge {
namespace {

using nlohmann::json;

// Every cursor refers to one flat collection. A cyclic widget graph never
// recurses, and a message or glyph cannot implicitly expand into a whole file.
template<class Collection, class Describe>
json rows(json& result, const AssetPage& page, const Collection& values, Describe describe) {
    const auto first = std::min<std::size_t>(page.offset,values.size());
    const auto last = first + std::min<std::size_t>(page.limit,values.size() - first);
    json entries = json::array();
    for (auto i = first; i < last; ++i) entries.push_back(describe(values[i],i));
    result["offset"] = page.offset;
    result["next_offset"] = last < values.size() ? json(last) : json(nullptr);
    return entries;
}

json metric(const font::Glyph& glyph) {
    return {{"character",glyph.character},{"width",glyph.width},{"height",glyph.height},
            {"offset",{glyph.offsetX,glyph.offsetY}},{"advance",glyph.advance}};
}

void inspectFont(json& result, const cache::Cache& cache, std::uint16_t id, const AssetPage& page) {
    const font::FontStore store(cache);
    const auto font = store.find(id);
    if (!font) throw ForgeError(ErrorKind::Target,"Font archive member is absent");
    result.update(json{{"name",store.name(id)},{"name_source","title_member"},
                       {"line_height",font->lineHeight},{"glyph_count",font->glyphs.size()}});
    if (page.glyph) {
        const auto& glyph = font->glyphs.at(*page.glyph);
        auto detail = metric(glyph);
        detail["alpha"] = rows(result,page,glyph.alpha,[](auto value, auto) { return value; });
        result["glyph"] = std::move(detail);
    } else {
        result["glyphs"] = rows(result,page,font->glyphs,[](const auto& glyph, auto) { return metric(glyph); });
    }
}

void inspectMidi(json& result, const cache::Cache& cache, std::uint16_t id, const AssetPage& page) {
    const auto song = midi::MidiStore(cache).find(id);
    if (!song) throw ForgeError(ErrorKind::Target,"MIDI file is absent");
    result.update(json{{"division",song->division},{"total_ticks",song->totalTicks},
                       {"normalized_bytes",song->bytes.size()},{"track_count",song->tracks.size()}});
    if (page.track) {
        if (*page.track >= song->tracks.size()) throw ForgeError(ErrorKind::Target,"MIDI track is absent");
        const auto& events = song->tracks[*page.track].events;
        result["track"] = *page.track;
        result["event_count"] = events.size();
        result["events"] = rows(result,page,events,[](const auto& event, auto i) {
            // Meta and system-exclusive events may have large arbitrary payloads.
            const auto& message = event.message;
            const auto size = std::min<std::size_t>(message.size(),256);
            return json{{"index",i},{"tick",event.tick},{"message_bytes",message.size()},
                        {"message",std::vector<std::uint8_t>(message.begin(),message.begin()+size)},
                        {"truncated",size != message.size()}};
        });
    } else {
        result["tracks"] = rows(result,page,song->tracks,[](const auto& track, auto i) {
            json summary{{"track",i},{"event_count",track.events.size()}};
            if (!track.events.empty()) {
                summary["first_tick"] = track.events.front().tick;
                summary["last_tick"] = track.events.back().tick;
            }
            return summary;
        });
    }
}

json reference(std::optional<std::uint16_t> id) {
    return id ? json(*id) : json(nullptr);
}

void inspectWidget(json& result, const cache::Cache& cache, std::uint16_t id, const AssetPage& page) {
    const interface::WidgetStore store(cache);
    const auto widget = store.find(id);
    if (!widget) throw ForgeError(ErrorKind::Target,"Widget is absent");
    const auto& w = *widget;
    bool truncated = false;
    const auto text = [&](std::string_view bytes) {
        constexpr std::size_t maxBytes = 4096;
        truncated |= bytes.size() > maxBytes;
        return nativeTextUtf8(bytes.substr(0,maxBytes));
    };
    result.update(json{{"widget_type",w.type},{"dimensions",{w.width,w.height}},
        {"parent",reference(w.parentId)},{"hover",reference(w.hoverId)},{"child_count",w.children.size()},
        {"scroll_height",w.scrollHeight},{"hidden",w.hidden},{"opacity",w.opacity},
        {"action_type",w.actionType},{"content_type",w.contentType},{"tooltip",text(w.tooltip)},
        {"text",text(w.text)},{"secondary_text",text(w.secondaryText)},
        {"sprite",text(w.sprite)},{"secondary_sprite",text(w.secondarySprite)},
        {"model",reference(w.modelId)},{"secondary_model",reference(w.secondaryModelId)},
        {"sequence",reference(w.animationId)},{"secondary_sequence",reference(w.secondaryAnimationId)},
        {"model_zoom",w.modelZoom},{"model_rotation",{w.modelRotationX,w.modelRotationY}},
        {"color",w.color},{"secondary_color",w.secondaryColor},{"hover_color",w.hoverColor},
        {"secondary_hover_color",w.secondaryHoverColor},{"filled",w.filled},
        {"condition_count",w.conditions.size()},{"script_count",w.scripts.size()}});
    result["children"] = rows(result,page,w.children,[&](const auto& child, auto i) {
        return json{{"index",i},{"id",child.id},{"x",child.x},{"y",child.y},{"present",store.contains(child.id)}};
    });
    if (w.type == 1 || w.type == 4 || w.type == 7) {
        // Widget fonts use client slots, not title archive member IDs.
        result["font_slot"] = w.fontId;
        result["centered"] = w.centeredText;
        result["shadow"] = w.textShadow;
    }
    if (w.type == 2 || w.type == 7) {
        auto sprites = json::array();
        for (const auto& slot : w.inventorySprites)
            sprites.push_back({{"slot",slot.slot},{"x",slot.x},{"y",slot.y},{"sprite",text(slot.sprite)}});
        result["inventory"] = {{"interface",w.inventoryInterface},{"swap",w.inventorySwap},
            {"usable",w.inventoryUsable},{"replace",w.inventoryReplace},{"sprites",std::move(sprites)},
            {"padding",w.type == 2 ? json::array({w.inventoryPaddingX,w.inventoryPaddingY}) :
                                      json::array({w.itemPaddingX,w.itemPaddingY})}};
        auto actions = json::array();
        for (const auto& action : w.actions) actions.push_back(text(action));
        result["actions"] = std::move(actions);
    }
    if (w.actionType == 2 || w.type == 2)
        result["spell"] = {{"name",text(w.spellName)},{"action",text(w.selectedAction)},{"targets",w.spellTargets}};
    result["text_truncated"] = truncated;
    if (page.dump) result["dump"] = nativeTextUtf8(widgetDump(w,store));
}

} // namespace

json AssetInspection::inspect(std::string_view family, std::uint16_t id, const AssetPage& page) const {
    if (!page.limit || page.limit > 250)
        throw ForgeError(ErrorKind::Recipe,"Use a detail page limit from 1 through 250");
    if ((page.track && family != "midi") || (page.glyph && family != "font"))
        throw ForgeError(ErrorKind::Recipe,"Track requires MIDI and glyph requires a font");
    if (page.dump && family != "widget")
        throw ForgeError(ErrorKind::Recipe,"Dump requires a widget");
    auto result = identity(family,id);
    if (family == "midi") inspectMidi(result,cache_,id,page);
    else if (family == "font") inspectFont(result,cache_,id,page);
    else if (family == "widget") inspectWidget(result,cache_,id,page);
    else throw ForgeError(ErrorKind::Recipe,"Only widgets, fonts and MIDI accept detail pages");
    return result;
}

} // namespace eld::forge
