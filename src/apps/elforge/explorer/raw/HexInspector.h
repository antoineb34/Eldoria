#pragma once

#include "explorer/CacheSelection.h"
#include "explorer/raw/BinarySelection.h"
#include "explorer/raw/BinaryExport.h"
#include <limits>
#include "cache/Cache.h"
#include "archive/ArchiveReader.h"
#include "assets/definition/DefinitionIndex.h"
#include "binary/BinaryLayout.h"
#include "definition/npc/NpcDecoder.h"
#include "definition/location/LocationDecoder.h"
#include "definition/item/ItemDecoder.h"
#include "definition/floor/FloorDecoder.h"
#include "definition/identity_kit/IdentityKitDecoder.h"
#include "definition/parameter/ParameterDecoder.h"
#include "definition/sequence/SequenceDecoder.h"
#include "definition/spot_animation/SpotAnimationDecoder.h"
#include "definition/varbit/VarbitDecoder.h"
#include "definition/varp/VarpDecoder.h"
#include "definition/message/MessageDecoder.h"
#include "definition/message_animation/MessageAnimationDecoder.h"
#include "model/ModelDecoder.h"
#include "animation/FrameDecoder.h"

#include <iomanip>
#include <sstream>


#include <imgui.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace eld::elforge {

class HexInspector {
    struct Payload {
        std::string name;
        std::vector<std::uint8_t> bytes;
        eld::binary::BinaryLayout layout;

    };

    std::vector<Payload> payloads_;
    std::string key_;
    std::string status_;

    int active_ = 0;
    int first_ = 0;
    int last_ = 0;
    int jumpTo_ = -1;
    BinarySelection byteSelection_;
    bool invalidated_ = true;


    std::array<char, 1024> exportPath_{};

    void add(
        std::string name,
        std::vector<std::uint8_t> bytes) {

        payloads_.push_back({
            std::move(name), std::move(bytes)
        });
    }

    void readFile(
        const eld::cache::Cache& cache,
        const CacheSelection& selection,
        int index, int id,
        const std::string& prefix = {}) {

        if (index < 0 || index > 4 ||
            id < 0 || id > 65535)
            return;

        const auto file = cache.open(
            static_cast<eld::cache::IndexId>(index)
        ).get(static_cast<std::uint16_t>(id));

        add(prefix + "Stored payload", file.storedBytes());
        add(prefix + "Decoded payload", file.decodedBytes());

        {
            auto& decoded = payloads_.back();

            try {
                if (selection.type == CacheTreeNodeType::Model)
                    eld::assets::model::ModelDecoder{}.decode(
                        decoded.bytes, &decoded.layout);

                if (selection.type == CacheTreeNodeType::Animation)
                    eld::assets::animation::FrameDecoder{}.decode(
                        decoded.bytes, &decoded.layout);

                if ((selection.type == CacheTreeNodeType::Model ||
                     selection.type == CacheTreeNodeType::Animation) &&
                    !decoded.layout.covers(decoded.bytes.size())) {
                    throw std::runtime_error(
                        "Native binary layout does not cover the payload");
                }

            } catch (const std::exception& error) {
                decoded.layout.clear();
                status_ = error.what();
            }
        }


        if (selection.archiveId < 0 || index != 0)
            return;

        const auto archive =
            eld::archive::ArchiveReader{}.read(file);

        add("Archive body", archive.payload());

        const auto& sections = archive.sections();

        auto section = [&](const char* name, const auto& range) {
            const auto& bytes = archive.payload();

            if (range.offset <= bytes.size() &&
                range.size <= bytes.size() - range.offset) {

                add(name, {
                    bytes.begin() + range.offset,
                    bytes.begin() + range.offset + range.size
                });
            }
        };

        section("Archive file count", sections.fileCount);
        section("Archive file table", sections.fileTable);
        section("Archive file data", sections.fileData);

        if (selection.fileId >= 0 &&
            selection.fileId <= 65535) {

            const auto& member = archive.get(
                static_cast<std::uint16_t>(selection.fileId));

            add("Decoded archive member", member.payload);

            section("Member table entry", member.tableEntry);
            section("Member body bytes", member.data);
        }

        const char* family = nullptr;

        switch (selection.type) {
            case CacheTreeNodeType::Npc:
                family = "npc"; break;
            case CacheTreeNodeType::Location:
                family = "loc"; break;
            case CacheTreeNodeType::Item:
                family = "obj"; break;
            case CacheTreeNodeType::Floor:
                family = "flo"; break;
            case CacheTreeNodeType::IdentityKit:
                family = "idk"; break;
            case CacheTreeNodeType::Parameter:
                family = "param"; break;
            case CacheTreeNodeType::Sequence:
                family = "seq"; break;
            case CacheTreeNodeType::SpotAnimation:
                family = "spotanim"; break;
            case CacheTreeNodeType::Varbit:
                family = "varbit"; break;
            case CacheTreeNodeType::Varp:
                family = "varp"; break;
            case CacheTreeNodeType::Message:
                family = "mes"; break;
            case CacheTreeNodeType::MessageAnimation:
                family = "mesanim"; break;
            default:
                break;
        }

        if (family && selection.definitionId >= 0 &&
            selection.definitionId <= 65535) {

            const std::string base = family;

            const auto& data =
                archive.get(base + ".dat").payload;

            const auto& indexBytes =
                archive.get(base + ".idx").payload;

            const eld::definition::DefinitionIndex definitions(
                data, indexBytes, base);

            const auto record = definitions.record(
                static_cast<std::uint16_t>(
                    selection.definitionId), data);

            add("Exact definition record", {
                record.begin(), record.end()
            });

            auto& definition = payloads_.back();

            try {
                switch (selection.type) {
                    case CacheTreeNodeType::Npc:
                        eld::npc::NpcDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::Location:
                        eld::location::LocationDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::Item:
                        eld::item::ItemDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::Floor:
                        eld::floor::FloorDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::IdentityKit:
                        eld::identity_kit::IdentityKitDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::Parameter:
                        eld::parameter::ParameterDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::Sequence:
                        eld::sequence::SequenceDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::SpotAnimation:
                        eld::spot_animation::SpotAnimationDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::Varbit:
                        eld::varbit::VarbitDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::Varp:
                        eld::varp::VarpDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::Message:
                        eld::message::MessageDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    case CacheTreeNodeType::MessageAnimation:
                        eld::message_animation::MessageAnimationDecoder{}.decode(
                            definition.bytes,
                            &definition.layout);
                        break;

                    default:
                        break;
                }
                if (!definition.layout.covers(
                        definition.bytes.size())) {
                    throw std::runtime_error(
                        "Native definition layout does not cover the record");
                }
            } catch (const std::exception& error) {
                definition.layout.clear();
                status_ = error.what();
            }

        }
    }

    void load(
        const eld::cache::Cache& cache,
        const CacheSelection& selection) {

        key_ = selection.key;
        payloads_.clear();
        status_.clear();
        active_ = first_ = last_ = 0;
        byteSelection_.reset();
        invalidated_ = false;
        exportPath_.fill(0);
        jumpTo_ = 0;

        try {
            if (selection.type == CacheTreeNodeType::MapRegion) {

                readFile(cache, selection, 4,
                    selection.terrainFileId, "Terrain / ");

                readFile(cache, selection, 4,
                    selection.locationFileId, "Locations / ");

            } else {
                readFile(
                    cache, selection,
                    selection.indexId,
                    selection.archiveId >= 0
                        ? selection.archiveId
                        : selection.fileId);
            }

            if (!payloads_.empty())
                active_ = static_cast<int>(payloads_.size()) - 1;

        } catch (const std::exception& error) {
            status_ = error.what();
        }
    }

    static std::string hex(
        const std::vector<std::uint8_t>& bytes,
        int first, int last) {

        std::string result;
        constexpr char digits[] = "0123456789ABCDEF";

        for (int i = first; i < last; ++i) {
            if (i != first)
                result += ' ';

            result += digits[bytes[i] >> 4];
            result += digits[bytes[i] & 15];
        }

        return result;
    }

public:
    void invalidate() {
        invalidated_ = true;
        payloads_.clear();
        byteSelection_.reset();
    }

    void render(
        const eld::cache::Cache& cache,
        const CacheSelection& selection) {

        if (invalidated_ || key_ != selection.key)
            load(cache, selection);

        if (ImGui::Button("Refresh bytes"))
            load(cache, selection);

        ImGui::SameLine();
        ImGui::TextDisabled("Read-only");

        if (!status_.empty())
            ImGui::TextWrapped("%s", status_.c_str());

        if (payloads_.empty()) {
            ImGui::TextWrapped(
                "Select a native file or archive member.");
            return;
        }

        if (ImGui::BeginCombo(
                "Representation",
                payloads_[active_].name.c_str())) {

            for (int i = 0;
                 i < static_cast<int>(payloads_.size()); ++i) {

                if (ImGui::Selectable(
                        payloads_[i].name.c_str(),
                        active_ == i)) {

                    active_ = i;
                    first_ = last_ = 0;
                    byteSelection_.reset();
                    jumpTo_ = 0;
                }
            }

            ImGui::EndCombo();
        }

        const auto& bytes = payloads_[active_].bytes;
        if (bytes.size() >
                static_cast<std::size_t>(
                    std::numeric_limits<int>::max() - 16)) {
            ImGui::TextWrapped(
                "Payload exceeds the current inspector size limit.");
            return;
        }

        const int size = static_cast<int>(bytes.size());

        const auto& sections =
            payloads_[active_].layout.sections();

        if (!sections.empty() &&
            ImGui::CollapsingHeader(
                "Native structure",
                ImGuiTreeNodeFlags_DefaultOpen)) {

            ImGui::BeginChild(
                "BinarySections", ImVec2(0, 140), true);

            for (std::size_t i = 0;
                 i < sections.size(); ++i) {

                const auto& section = sections[i];

                if (section.offset > bytes.size() ||
                    section.size >
                        bytes.size() - section.offset)
                    continue;

                ImGui::PushID(static_cast<int>(i));

                const bool selected =
                    first_ == static_cast<int>(section.offset) &&
                    last_ == static_cast<int>(
                        section.offset + section.size);

                if (ImGui::Selectable(
                        section.name.c_str(), selected)) {

                    first_ = static_cast<int>(section.offset);
                    last_ = first_ +
                        static_cast<int>(section.size);

                    byteSelection_.set(
                        first_, last_, bytes.size());

                    jumpTo_ = first_;
                }

                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip(
                        "Offset: 0x%zX | Length: %zu bytes",
                        section.offset, section.size);
                }

                ImGui::PopID();
            }

            ImGui::EndChild();
        }


        ImGui::Text("%zu bytes", bytes.size());

        ImGui::SetNextItemWidth(110);
        bool edited = ImGui::InputInt("Start", &first_, 0);

        ImGui::SameLine();

        ImGui::SetNextItemWidth(110);
        edited |= ImGui::InputInt("End", &last_, 0);

        first_ = std::clamp(first_, 0, size);
        last_ = std::clamp(last_, first_, size);

        if (edited)
            byteSelection_.set(first_, last_, bytes.size());

        if (ImGui::Button("Select all")) {
            first_ = 0;
            last_ = size;
            byteSelection_.set(0, bytes.size(), bytes.size());
        }

        ImGui::SameLine();

        if (ImGui::Button("Copy hex")) {
            const auto text = hex(bytes, first_, last_);
            ImGui::SetClipboardText(text.c_str());
        }

        ImGui::SameLine();

        ImGui::PushID(key_.c_str());
        ImGui::PushID(active_);

        if (ImGui::Button("Export..."))
            ImGui::OpenPopup("ExportNativeBytes");

        if (ImGui::BeginPopup("ExportNativeBytes")) {

            ImGui::Text("Export %d selected bytes", last_ - first_);

            ImGui::InputText(
                "Destination",
                exportPath_.data(), exportPath_.size());

            if (ImGui::Button("Save binary")) {
                try {
                    const std::filesystem::path path(
                        exportPath_.data());

                    writeNewBinaryFile(
                        path,
                        std::span<const std::uint8_t>(bytes)
                            .subspan(first_, last_ - first_));

                    status_ = "Exported " + path.string();
                    ImGui::CloseCurrentPopup();

                } catch (const std::exception& error) {
                    status_ = error.what();
                }
            }


            if (ImGui::Button("Save annotated hex dump")) {
                try {
                    const std::filesystem::path path(
                        exportPath_.data());

                    std::ostringstream out;

                    out << "Asset: " << key_ << '\n';

                    out << payloads_[active_].name << '\n';
                    out << "Selection: "
                        << first_ << " - " << last_
                        << "\n\n";

                    for (const auto& section : sections) {
                        if (section.offset >=
                                static_cast<std::size_t>(last_) ||
                            section.offset + section.size <=
                                static_cast<std::size_t>(first_))
                            continue;

                        out << section.name
                            << " | Offset 0x"
                            << std::hex << section.offset
                            << std::dec << " | "
                            << section.size << " bytes\n";
                    }

                    out << '\n';

                    for (int offset = first_;
                         offset < last_; offset += 16) {

                        const int end =
                            std::min(offset + 16, last_);

                        out << std::hex
                            << std::uppercase
                            << std::setw(8)
                            << std::setfill('0')
                            << offset << "  ";

                        out << hex(bytes, offset, end)
                            << "  ";

                        for (int i = offset; i < end; ++i)
                            out << (
                                bytes[i] >= 32 &&
                                bytes[i] <= 126
                                ? static_cast<char>(bytes[i])
                                : '.');

                        out << '\n';
                    }

                    const auto dump = out.str();

                    writeNewBinaryFile(
                        path,
                        std::span<const std::uint8_t>(
                            reinterpret_cast<const std::uint8_t*>(
                                dump.data()),
                            dump.size()));

                    status_ = "Exported " + path.string();
                    ImGui::CloseCurrentPopup();

                } catch (const std::exception& error) {
                    status_ = error.what();
                }
            }

            ImGui::EndPopup();
        }

        ImGui::PopID();
        ImGui::PopID();

        ImGui::TextDisabled(
            "Offsets are decimal above, hexadecimal below. End is exclusive.");

        ImGui::Separator();

        ImGui::BeginChild(
            "HexBytes", ImVec2(0, 0), true,
            ImGuiWindowFlags_HorizontalScrollbar);


        if (jumpTo_ >= 0) {
            ImGui::SetScrollY(
                (jumpTo_ / 16) *
                    ImGui::GetTextLineHeightWithSpacing());

            jumpTo_ = -1;
        }

        ImGuiListClipper clipper;
        clipper.Begin((size + 15) / 16);

        while (clipper.Step()) {
            for (int row = clipper.DisplayStart;
                 row < clipper.DisplayEnd; ++row) {

                const int offset = row * 16;

                ImGui::PushID(row);
                ImGui::TextDisabled("%08X", offset);

                std::string ascii;

                for (int column = 0; column < 16; ++column) {
                    const int position = offset + column;

                    ImGui::SameLine();

                    if (position >= size) {
                        ImGui::TextUnformatted("  ");
                        ascii += ' ';
                        continue;
                    }

                    const auto value = bytes[position];

                    char label[3];
                    std::snprintf(label, sizeof(label),
                        "%02X", static_cast<unsigned>(value));

                    ImGui::PushID(column);

                    if (ImGui::Selectable(
                            label,
                            position >= first_ &&
                                position < last_,
                            0,
                            ImVec2(
                                ImGui::CalcTextSize("FF").x,
                                ImGui::GetTextLineHeight()))) {

                        byteSelection_.click(
                            static_cast<std::size_t>(position),
                            ImGui::GetIO().KeyShift,
                            bytes.size());

                        first_ = static_cast<int>(
                            byteSelection_.first);
                        last_ = static_cast<int>(
                            byteSelection_.last);
                    }

                    ImGui::PopID();

                    ascii += value >= 32 && value <= 126
                        ? static_cast<char>(value) : '.';
                }

                ImGui::SameLine();
                ImGui::TextDisabled("%s", ascii.c_str());
                ImGui::PopID();
            }
        }

        ImGui::EndChild();
    }
};

}
