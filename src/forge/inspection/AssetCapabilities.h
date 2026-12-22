#pragma once

#include <array>
#include <string_view>

namespace eld::forge {

// Authoring support in the hosted 317 project, independent of whether a
// low-level encoder exists. Inspection uses archive-specific sprite names.
struct AssetCapability {
    std::string_view family;
    std::string_view preview;
    bool edit, create, copy, importFile;
    std::string_view exportFormat;
    std::string_view limitation;
};

inline constexpr AssetCapability NativeCapabilities[] = {
    {"model","mesh",true,true,true,true,"obj|native","OBJ export can require explicit attribute loss."},
    {"texture","canvas",true,true,true,true,"png","Indexed palette and transparency limits apply."},
    {"sprite","frames",true,true,true,true,"png","Choose an archive, member and frame. Copies snapshot one frame."},
    {"title","image",false,false,true,false,"png","The title background can be copied into a sprite. JPEG publication is unavailable."},
    {"frame_set","animation",true,true,true,false,"native","A compatible model is required for posed preview."},
    {"region","world",true,true,true,true,"native","Terrain and locations travel as a pair."},
    {"floor","definition",true,true,true,false,"native",{}},
    {"identity_kit","definition",true,true,true,false,"native",{}},
    {"item","definition",true,true,true,false,"native",{}},
    {"location","definition",true,true,true,false,"native",{}},
    {"npc","definition",true,true,true,false,"native","Commit private model links before exporting the native record."},
    {"parameter","definition",true,true,true,false,"native",{}},
    {"sequence","timeline",true,true,true,false,"native",{}},
    {"spot_animation","definition",true,true,true,false,"native",{}},
    {"varbit","definition",true,true,true,false,"native",{}},
    {"varp","definition",true,true,true,false,"native",{}},
    {"message","record",false,false,false,false,"native","Only terminator records are decoded. No editable fields."},
    {"message_animation","record",false,false,false,false,"native","Only terminator records are decoded. No editable fields."},
    {"font","glyphs",false,false,false,false,{},"No verified font writer. Use binary inspection for title archive members."},
    {"widget","interface",false,false,false,false,{},"Widget encoding exists but project editing and publication are unqualified."},
    {"midi","tracks",false,false,false,false,"mid","Normalized playback data only. No track writer or project commit."},
    {"binary","hex",false,false,false,false,"native|dump","Raw byte writes bypass record validation and are unavailable."}
};

constexpr std::string_view assetActionFamily(std::string_view family) {
    if (family == "media_sprite" || family == "title_sprite") return "sprite";
    if (family == "title_background") return "title";
    return family;
}

constexpr const AssetCapability* assetCapability(std::string_view family) {
    const auto key = assetActionFamily(family);
    for (const auto& entry : NativeCapabilities)
        if (entry.family == key) return &entry;
    return nullptr;
}

}
