#pragma once

#include <initializer_list>

#include "explorer/CacheSelection.h"
#include "explorer/raw/BinarySelection.h"
#include "explorer/raw/NativePropertyLink.h"
#include "explorer/raw/BinaryLayoutDiff.h"
#include <map>
#include <memory>
#include "explorer/raw/BinaryExport.h"
#include <limits>
#include <charconv>
#include "cache/Cache.h"
#include "cache/FileProvenance.h"
#include "archive/ArchiveFormat.h"
#include <optional>
#include "archive/ArchiveReader.h"
#include "assets/definition/DefinitionIndex.h"
#include "binary/BinaryLayout.h"
#include "binary/ByteText.h"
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
#include "image/IndexedImageDecoder.h"

#include <iomanip>
#include <sstream>


#include <imgui.h>
#include "ui/IconButton.h"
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
        std::optional<eld::binary::ByteRange> focus;
        std::string focusLabel;
        std::string storageNote;
        std::optional<eld::cache::FileProvenance> physical;

    };

    std::vector<Payload> payloads_;
    std::shared_ptr<const eld::cache::Cache> projectCache_;
    std::optional<std::uint64_t> projectRevision_;
    std::string key_;
    std::string status_;
    std::optional<std::uint64_t> draftRevision_;
    BinaryLayoutDiff definitionDiff_;
    struct SavedSelection { std::string payload; int first, last; std::optional<std::uint64_t> revision; };
    std::map<std::string,SavedSelection> savedSelections_;

    int active_ = 0;
    int first_ = 0;
    int last_ = 0;
    int jumpTo_ = -1;
    BinarySelection byteSelection_;
    bool invalidated_ = true;
    bool dragging_ = false;
    bool contextRequested_ = false;
    bool showStructure_ = true;
    bool showRange_ = true;

    int syncedFirst_ = -1;
    int syncedLast_ = -1;

    std::array<char,16> rangeStartHex_{};
    std::array<char,16> rangeEndHex_{};

    int cursor_ = 0;


    float structureHeight_ = 160.f;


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

        add(prefix + "Stored",file.storedBytes());

        const auto storedIndex = payloads_.size()-1;

        payloads_[storedIndex].physical =
            eld::cache::describeFile(
                static_cast<eld::cache::IndexId>(index),
                file);

        const bool isArchive =
            selection.archiveId >= 0 && index == 0;

        const auto compression = isArchive
            ? eld::archive::ArchiveReader{}.wrapperCompression(file)
            : file.compression();

        payloads_[storedIndex].storageNote =
            compression == eld::binary::CompressionType::None
                ? "Original stored file"
                : "Compressed file: decoded offsets are not directly mapped";

        // ArchiveReader owns native archive wrapper detection.
        // Do not decode the same archive independently here.
        if (!isArchive)
            add(prefix + "Asset",file.decodedBytes());

        if (!isArchive) {
            if (compression == eld::binary::CompressionType::None) {
                payloads_[storedIndex].focus =
                    eld::binary::ByteRange{
                        0,payloads_[storedIndex].bytes.size()
                    };

                payloads_[storedIndex].focusLabel =
                    "Complete native asset";
            }
        }

        if (!isArchive)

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

        if (compression == eld::binary::CompressionType::None) {
            auto& stored = payloads_[storedIndex];

            stored.layout.add(
                "Archive header",0,
                eld::archive::format::HeaderSize);

            stored.layout.add(
                archive.header().compressed()
                    ? "Compressed archive body"
                    : "Archive body",
                eld::archive::format::HeaderSize,
                archive.header().compressedSize);

            stored.focus = eld::binary::ByteRange{
                eld::archive::format::HeaderSize,
                archive.header().compressedSize
            };

            stored.focusLabel =
                archive.header().compressed()
                    ? "Compressed archive body"
                    : "Archive body";
        }

        // Archive structure belongs to one native buffer.
        add("Archive body",archive.payload());

        const auto archiveIndex = payloads_.size()-1;

        payloads_[archiveIndex].storageNote =
            archive.header().compressed()
                ? "Decoded archive body"
                : "Native archive body";

        auto& container = payloads_.back();
        const auto& sections = archive.sections();

        auto section = [&](const char* name,const auto& range) {
            if (range.offset <= container.bytes.size() &&
                range.size <= container.bytes.size()-range.offset) {
                container.layout.add(
                    name,range.offset,range.size);
            }
        };

        section("File count",sections.fileCount);
        section("File table",sections.fileTable);
        section("File data",sections.fileData);

        if (selection.fileId >= 0 &&
            selection.fileId <= 65535) {

            // Texture keys are name-based. Sprite keys are member ordinals.
            // Both depend on a second stream for palette and frame metadata.
            const auto& member = selection.type == CacheTreeNodeType::Texture
                ? archive.get(std::to_string(selection.fileId) + ".dat")
                : archive.get(static_cast<std::uint16_t>(selection.fileId));

            const auto mapping = member.storageMapping();

            if (!mapping.valid(archive.payload().size()))
                throw std::logic_error("Invalid archive member mapping");

            payloads_[archiveIndex].focus =
                mapping.parentRange;

            payloads_[archiveIndex].focusLabel =
                member.compressed()
                    ? "Selected member (compressed)"
                    : "Selected member";

            add("Asset",member.payload);
            if (selection.type == CacheTreeNodeType::Texture ||
                selection.type == CacheTreeNodeType::Sprite ||
                selection.type == CacheTreeNodeType::SpriteFrame) {
                const auto dataIndex = payloads_.size()-1;
                add("Image index",archive.get("index.dat").payload);
                auto& data = payloads_[dataIndex];
                auto& index = payloads_.back();
                try {
                    eld::assets::image::IndexedImageDecoder{}.decode(
                        data.bytes,index.bytes,&data.layout,&index.layout);
                } catch (const std::exception& error) {
                    data.layout.clear();
                    index.layout.clear();
                    status_ = error.what();
                }
            }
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

            const auto& dataMember =
                archive.get(base+".dat");

            const auto mapping =
                dataMember.storageMapping();

            if (!mapping.valid(archive.payload().size()))
                throw std::logic_error("Invalid definition member mapping");

            const auto recordRange =
                definitions.recordRange(
                    static_cast<std::uint16_t>(
                        selection.definitionId));

            payloads_[archiveIndex].focus =
                mapping.parentRange;

            payloads_[archiveIndex].focusLabel =
                base+".dat" +
                (dataMember.compressed() ? " (compressed)" : "");

            if (!dataMember.compressed() &&
                compression == eld::binary::CompressionType::None &&
                !archive.header().compressed()) {

                const auto mapped = mapping.map(recordRange);

                if (mapped) {
                    payloads_[storedIndex].focus =
                        eld::binary::ByteRange{
                            eld::archive::format::HeaderSize +
                                mapped->offset,
                            mapped->size
                        };

                    payloads_[storedIndex].focusLabel =
                        "Exact definition record";
                }
            }

            // If the member is compressed, locate its stored
            // extent, not the entire archive body.
            if (compression == eld::binary::CompressionType::None &&
                !archive.header().compressed() &&
                dataMember.compressed()) {

                payloads_[storedIndex].focus =
                    eld::binary::ByteRange{
                        eld::archive::format::HeaderSize +
                            mapping.parentRange.offset,
                        mapping.parentRange.size
                    };

                payloads_[storedIndex].focusLabel =
                    base+".dat (compressed member)";
            }

            if (const auto mapped = mapping.map(recordRange)) {
                payloads_[archiveIndex].focus = *mapped;

                payloads_[archiveIndex].focusLabel =
                    "Exact definition record";
            }

            if (!payloads_.empty() &&
                payloads_.back().name == "Asset")
                payloads_.pop_back();

            add(base+".dat",data);

            payloads_.back().focus = recordRange;
            payloads_.back().focusLabel =
                "Selected definition record";

            payloads_.back().layout.add(
                "Definition count",0,2);

            payloads_.back().layout.add(
                "Selected definition record",
                recordRange.offset,
                recordRange.size);

            const auto& indexMember =
                archive.get(base+".idx");

            add(base+".idx",indexMember.payload);

            const auto indexRange =
                definitions.indexRange(
                    static_cast<std::uint16_t>(
                        selection.definitionId));

            payloads_.back().focus = indexRange;
            payloads_.back().focusLabel =
                "Selected record length entry";

            payloads_.back().layout.add(
                "Definition count",0,2);

            payloads_.back().layout.add(
                "Selected record length",
                indexRange.offset,indexRange.size);

            add("Asset", {
                record.begin(), record.end()
            });

            auto& definition = payloads_.back();

            try {
                decodeDefinitionLayout(selection.type,definition);
            } catch (const std::exception& error) {
                definition.layout.clear();
                status_ = error.what();
            }

        }
    }

    static void decodeDefinitionLayout(CacheTreeNodeType type, Payload& definition) {
        switch (type) {
            case CacheTreeNodeType::Animation:
                eld::assets::animation::FrameDecoder{}.decode(definition.bytes,&definition.layout);
                break;
            case CacheTreeNodeType::Model:
                eld::assets::model::ModelDecoder{}.decode(definition.bytes,&definition.layout);
                break;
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
        if (!definition.layout.covers(definition.bytes.size()))
            throw std::runtime_error("Native definition layout does not cover the record");
    }

    void load(
        const eld::cache::Cache& cache,
        const CacheSelection& selection) {

        if (!key_.empty() && !payloads_.empty() && active_ >= 0 &&
            active_ < static_cast<int>(payloads_.size()))
            savedSelections_[key_] = {payloads_[active_].name,first_,last_,draftRevision_};
        key_ = selection.key;
        draftRevision_.reset();
        definitionDiff_ = {};
        payloads_.clear();
        status_.clear();
        active_ = first_ = last_ = 0;
        cursor_ = 0;
        dragging_ = false;
        byteSelection_.reset();
        invalidated_ = false;
        exportPath_.fill(0);
        jumpTo_ = 0;

        const auto readSelection = [&](const eld::cache::Cache& input) {
            if (selection.type == CacheTreeNodeType::MapRegion) {
                readFile(input, selection, 4, selection.terrainFileId, "Terrain / ");
                readFile(input, selection, 4, selection.locationFileId, "Locations / ");
            } else if (selection.indexId >= 0) {
                readFile(input, selection, selection.indexId,
                    selection.archiveId >= 0 ? selection.archiveId : selection.fileId);
            }
        };

        try {
            try {
                readSelection(projectCache_ ? *projectCache_ : cache);
            } catch (const std::exception& error) {
                status_ = error.what();
            }
            if (!payloads_.empty())
                active_ = static_cast<int>(payloads_.size()) - 1;

            for (int i=0;i<static_cast<int>(payloads_.size());++i) {
                if (payloads_[i].name == "Asset" ||
                    payloads_[i].name == "Terrain / Asset") {
                    active_=i;
                    break;
                }
            }
            // Keep immutable source bytes addressable in the existing
            // representation picker, even for assets with a working encoding.
            // A new project ID may have no corresponding file in the source.
            if (projectCache_) {
                const auto firstSource = payloads_.size();
                const auto projectStatus = status_;
                try {
                    readSelection(cache);
                    for (auto i = firstSource; i < payloads_.size(); ++i)
                        payloads_[i].name.insert(0, "Source / ");
                } catch (const std::exception&) {
                    payloads_.resize(firstSource);
                }
                status_ = projectStatus;
            }
            if (const auto found = savedSelections_.find(key_); found != savedSelections_.end()) {
                for (int i=0; i<static_cast<int>(payloads_.size()); ++i) {
                    if (payloads_[i].name != found->second.payload) continue;
                    activatePayload(i);
                    const auto size = payloads_[i].bytes.size();
                    if (found->second.first >= 0 && found->second.last >= found->second.first &&
                        static_cast<std::size_t>(found->second.last) <= size) {
                        first_=found->second.first; last_=found->second.last;
                        cursor_=first_; jumpTo_=first_;
                        byteSelection_.set(first_,last_,size);
                    }
                    break;
                }
            }

        } catch (const std::exception& error) {
            status_ = error.what();
        }
    }

    void activatePayload(int index) {
        active_ = index;
        first_ = last_ = cursor_ = 0;
        jumpTo_ = 0;
        dragging_ = false;
        byteSelection_.reset();

        const auto& payload = payloads_.at(index);

        if (payload.bytes.size() >
            static_cast<std::size_t>(
                std::numeric_limits<int>::max()-16))
            return;

        if (payload.focus &&
            payload.focus->fits(payload.bytes.size())) {

            first_ = static_cast<int>(payload.focus->offset);

            last_ = first_ +
                static_cast<int>(payload.focus->size);

            cursor_ = first_;
            jumpTo_ = first_;

            byteSelection_.set(
                first_,last_,payload.bytes.size());
        }
    }

    static std::string hex(
        const std::vector<std::uint8_t>& bytes,
        int first, int last) {

        return binary::hexText(std::span<const std::uint8_t>(bytes).subspan(first, last - first));
    }

private:
    std::string structureFocusKey_;
    int structureFocusPayload_ = -1;
    int structureFocusFirst_ = -1;
    int structureFocusLast_ = -1;

public:
    std::optional<unsigned> requestedInspectorOpcode;

    bool needsDefinitionDraft(const eld::cache::Cache& cache,
                       const CacheSelection& selection, std::uint64_t revision) {
        if (invalidated_ || key_ != selection.key) load(cache,selection);
        return draftRevision_ != revision;
    }

    void setDefinitionDraft(CacheTreeNodeType type, std::uint64_t revision, std::vector<std::uint8_t> encoded) {
        const auto original = std::find_if(payloads_.begin(),payloads_.end(),
            [&](const Payload& p) { return p.name == (projectCache_ ? "Source / Asset" : "Asset"); });
        Payload next;
        next.name = "Draft encoding";
        next.bytes = std::move(encoded);
        decodeDefinitionLayout(type,next);
        definitionDiff_ = original==payloads_.end() ? BinaryLayoutDiff{} :
            compareBinaryLayouts(original->bytes,original->layout,next.bytes,next.layout);
        const auto old = std::find_if(payloads_.begin(),payloads_.end(),
            [](const Payload& p) { return p.name == "Draft encoding"; });
        if (old != payloads_.end()) {
            const int index = static_cast<int>(old-payloads_.begin());
            // A replacement may have shifted offsets. Clear a draft range
            // rather than silently selecting an unrelated field.
            *old = std::move(next);
            if (active_ == index) activatePayload(index);
        } else {
            payloads_.push_back(std::move(next));
            if (payloads_.size()==1) activatePayload(0);
            const auto saved = savedSelections_.find(key_);
            if (saved != savedSelections_.end() && saved->second.payload == "Draft encoding") {
                activatePayload(static_cast<int>(payloads_.size()-1));
                const auto size = payloads_.back().bytes.size();
                if (saved->second.revision == revision && saved->second.first >= 0 &&
                    saved->second.last >= saved->second.first && static_cast<std::size_t>(saved->second.last) <= size) {
                    first_=saved->second.first; last_=saved->second.last;
                    cursor_=first_; jumpTo_=first_;
                    byteSelection_.set(first_,last_,size);
                }
            }
        }
        draftRevision_ = revision;
    }

    // Indexed assets consist of two real native streams. The standalone
    // encode uses index offset zero; publication relocates it in the archive.
    void setIndexedImageDraft(std::uint64_t revision,std::vector<std::uint8_t> data,
                              std::vector<std::uint8_t> index) {
        const auto oldName=payloads_.empty()?std::string{}:payloads_.at(active_).name;
        Payload pixels; pixels.name="Draft image data"; pixels.bytes=std::move(data);
        pixels.storageNote="Standalone native encoding; index pointer is relocated at commit.";
        Payload meta; meta.name="Draft image index"; meta.bytes=std::move(index);
        meta.storageNote="Standalone native canvas, palette and frame metadata.";
        eld::assets::image::IndexedImageDecoder{}.decode(pixels.bytes,meta.bytes,&pixels.layout,&meta.layout);
        if (!pixels.layout.covers(pixels.bytes.size()) || !meta.layout.covers(meta.bytes.size()))
            throw std::runtime_error("Native image layouts do not cover the two encoded streams");
        std::erase_if(payloads_,[](const Payload& p) {
            return p.name=="Draft image data" || p.name=="Draft image index";
        });
        payloads_.push_back(std::move(pixels));
        payloads_.push_back(std::move(meta));
        auto selected=std::find_if(payloads_.begin(),payloads_.end(),[&](const Payload& p){return p.name==oldName;});
        activatePayload(selected==payloads_.end()?static_cast<int>(payloads_.size()-2):static_cast<int>(selected-payloads_.begin()));
        draftRevision_=revision;
        definitionDiff_={};
    }

    void clearDefinitionDraft() {
        const auto activeName=payloads_.empty()?std::string{}:payloads_.at(active_).name;
        const auto count=std::erase_if(payloads_,[](const Payload& p){
            return p.name=="Draft image data" || p.name=="Draft image index";
        });
        if (count) {
            if (payloads_.empty()) { active_=first_=last_=cursor_=0; byteSelection_.reset(); jumpTo_=-1; }
            else {
                const auto selected=std::find_if(payloads_.begin(),payloads_.end(),[&](const Payload& p){return p.name==activeName;});
                activatePayload(selected==payloads_.end()?0:static_cast<int>(selected-payloads_.begin()));
            }
        }
        const auto old = std::find_if(payloads_.begin(),payloads_.end(),
            [](const Payload& p) { return p.name == "Draft encoding"; });
        if (old != payloads_.end()) {
            const int index = static_cast<int>(old-payloads_.begin());
            if (active_ == index) {
                const auto original = std::find_if(payloads_.begin(),payloads_.end(),
                    [](const Payload& p) { return p.name == "Asset"; });
                activatePayload(original == payloads_.end() ? 0 :
                    static_cast<int>(original-payloads_.begin()));
            }
            payloads_.erase(old);
            if (payloads_.empty()) {
                active_=first_=last_=cursor_=0;
                jumpTo_=-1;
                byteSelection_.reset();
            } else if (active_>=static_cast<int>(payloads_.size())) activatePayload(0);
        }
        draftRevision_.reset();
        definitionDiff_={};
    }

    std::vector<NativePropertyLink> propertyLinks(
        const eld::cache::Cache& cache, const CacheSelection& selection,
        std::string_view field, std::initializer_list<unsigned> codes) {
        if (invalidated_ || key_ != selection.key) load(cache,selection);
        const auto current = std::find_if(payloads_.begin(),payloads_.end(),
            [](const Payload& p){return p.name=="Draft encoding";});
        const auto source = current!=payloads_.end() ? current :
            std::find_if(payloads_.begin(),payloads_.end(),
                [](const Payload& p){return p.name=="Asset";});
        if (source==payloads_.end()) return {};
        std::vector<NativePropertyLink> links;
        for (const auto& fieldRange:definitionFieldRanges(source->layout,field,codes,source->bytes.size()))
            links.push_back({key_,source->name,
                source->name=="Draft encoding"?draftRevision_:projectRevision_,
                fieldRange.name,{fieldRange.offset,fieldRange.size}});
        return links;
    }

    std::vector<NativePropertyLink> draftFieldLinks(std::string_view field,std::uint64_t revision) const {
        std::vector<NativePropertyLink> links;
        if (draftRevision_!=revision) return links;
        for (const auto& payload:payloads_) if (payload.name.starts_with("Draft ")) {
            for (const auto& f:payload.layout.fields()) if (f.name==field)
                links.push_back({key_,payload.name,revision,f.name,{f.offset,f.size}});
            for (const auto& section:payload.layout.sections()) if (section.name==field)
                links.push_back({key_,payload.name,revision,section.name,{section.offset,section.size}});
        }
        return links;
    }

    bool locateProperty(const eld::cache::Cache& cache, const CacheSelection& selection,
                        const NativePropertyLink& link) {
        if (invalidated_ || key_ != selection.key) load(cache,selection);
        if (link.assetKey==key_ &&
            link.revision == (link.payload.starts_with("Draft ") ? draftRevision_ : projectRevision_)) {
            for (std::size_t i=0;i<payloads_.size();++i) {
                const auto& payload=payloads_[i];
                if (payload.name!=link.payload || !link.range.fits(payload.bytes.size()) ||
                    !link.range.size || payload.bytes.size()>static_cast<std::size_t>(std::numeric_limits<int>::max()-16))
                    continue;
                activatePayload(static_cast<int>(i));
                first_=static_cast<int>(link.range.offset);
                last_=first_+static_cast<int>(link.range.size);
                cursor_=jumpTo_=first_;
                byteSelection_.set(first_,last_,payload.bytes.size());
                status_.clear();
                return true;
            }
        }
        first_=last_=cursor_=0;
        jumpTo_=-1;
        byteSelection_.reset();
        status_="Byte range changed; select the property again.";
        return false;
    }

    unsigned propertyOpcode(const eld::cache::Cache& cache, const CacheSelection& selection,
                            std::initializer_list<unsigned> codes) {
        if (invalidated_ || key_ != selection.key) load(cache,selection);
        const auto contains = [&](const Payload& payload,unsigned code) {
            const auto prefix = std::to_string(code)+" - ";
            return std::any_of(payload.layout.sections().begin(),payload.layout.sections().end(),
                [&](const auto& section){return section.name.starts_with(prefix);});
        };
        if (!payloads_.empty() && (payloads_[active_].name=="Asset" || payloads_[active_].name=="Draft encoding"))
            for (auto code:codes) if (contains(payloads_[active_],code)) return code;
        for (const auto& payload:payloads_)
            if (payload.name=="Asset" || payload.name=="Draft encoding")
                for (auto code:codes) if (contains(payload,code)) return code;
        return codes.size() ? *codes.begin() : 0;
    }

    bool locateOpcode(
        const eld::cache::Cache& cache,
        const CacheSelection& selection,
        unsigned opcode) {

        if (invalidated_ || key_ != selection.key)
            load(cache,selection);

        const bool draft = !payloads_.empty() && payloads_[active_].name == "Draft encoding";
        const auto prefix =
            std::to_string(opcode)+" - ";

        for (bool useDraft : {draft,!draft}) {
        for (int i=0;
             i<static_cast<int>(payloads_.size());++i) {

            const auto& payload = payloads_[i];

            if (payload.name != (useDraft ? "Draft encoding" : "Asset"))
                continue;

            for (const auto& section :
                    payload.layout.sections()) {

                if (!section.name.starts_with(prefix))
                    continue;

                if (section.offset > payload.bytes.size() ||
                    section.size >
                        payload.bytes.size()-section.offset ||
                    payload.bytes.size() >
                        static_cast<std::size_t>(
                            std::numeric_limits<int>::max()-16))
                    return false;

                activatePayload(i);

                first_ = static_cast<int>(section.offset);
                last_ = first_ +
                    static_cast<int>(section.size);

                cursor_ = first_;
                jumpTo_ = first_;

                byteSelection_.set(
                    first_,last_,payload.bytes.size());
                status_.clear();

                return true;
            }
        }

        }
        // A default or newly authored field can have no original opcode.
        // Do not leave the previous property's bytes highlighted.
        first_ = last_ = cursor_ = 0;
        jumpTo_ = -1;
        byteSelection_.reset();
        status_ = "Opcode " + std::to_string(opcode) +
            (draft ? " has no corresponding bytes in the draft encoding."
                   : " has no corresponding bytes in the original asset.");
        return false;
    }

    void setProjectCache(std::shared_ptr<const eld::cache::Cache> cache,
                         std::optional<std::uint64_t> revision) {
        projectCache_ = std::move(cache);
        projectRevision_ = revision;
        // A new generation can move offsets even if the asset key is stable.
        savedSelections_.clear();
        invalidate();
    }

    void invalidate() {
        requestedInspectorOpcode.reset();
        invalidated_ = true;
        draftRevision_.reset();
        definitionDiff_ = {};
        payloads_.clear();
        byteSelection_.reset();
    }

    void render(
        const eld::cache::Cache& cache,
        const CacheSelection& selection) {

        if (invalidated_ || key_ != selection.key)
            load(cache, selection);

        if (!status_.empty())
            ImGui::TextWrapped("%s", status_.c_str());

        if (payloads_.empty()) {
            ImGui::TextWrapped(
                "Select a native file or archive member.");
            return;
        }

        ImGui::BeginChild(
            "##BinaryContent",ImVec2(-42.f,0),false,
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse);

        ImGui::SetNextItemWidth(-1.f);

        if (ImGui::BeginCombo(
                "##Representation",
                payloads_[active_].name.c_str())) {

            for (int i = 0;
                 i < static_cast<int>(payloads_.size()); ++i) {

                if (ImGui::Selectable(
                        payloads_[i].name.c_str(),
                        active_ == i)) {

                    activatePayload(i);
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
            ImGui::EndChild();
            return;
        }

        const int size = static_cast<int>(bytes.size());

        const auto& sections =
            payloads_[active_].layout.sections();

        const auto& current = payloads_[active_];

        ImGui::TextDisabled("%zu bytes",bytes.size());
        if (projectCache_ && !current.name.starts_with("Source / ") && !current.name.starts_with("Draft ")) {
            ImGui::SameLine();
            ImGui::TextDisabled("Project");
        }
        const bool definitionBytes = current.name == (projectCache_ ? "Source / Asset" : "Asset") ||
                                     current.name == "Draft encoding";
        const auto& modified = current.name == "Draft encoding" ? definitionDiff_.draft : definitionDiff_.original;
        if (definitionBytes && definitionDiff_.comparable) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(.95f,.72f,.35f,1.f),"Changed bytes");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip(
                "Compared by native record, including inserted or resized records.");
        }

        if (current.physical) {
            ImGui::SameLine();

            ImGui::TextDisabled(
                "IDX %u / %u",
                static_cast<unsigned>(
                    current.physical->indexId),
                static_cast<unsigned>(
                    current.physical->fileId));
        }

        if (current.focus) {
            ImGui::TextColored(
                ImVec4(.9f,.72f,.4f,1.f),
                "%s",current.focusLabel.c_str());

            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(
                    "Offset 0x%zX | %zu bytes",
                    current.focus->offset,
                    current.focus->size);
        }

        // Inline hexadecimal range editor.
        if (showRange_) {
            if (syncedFirst_ != first_ ||
                syncedLast_ != last_) {

                std::snprintf(
                    rangeStartHex_.data(),
                    rangeStartHex_.size(),
                    "%X",first_);

                std::snprintf(
                    rangeEndHex_.data(),
                    rangeEndHex_.size(),
                    "%X",last_);

                syncedFirst_ = first_;
                syncedLast_ = last_;
            }

            const float fieldWidth = std::max(
                40.f,
                (ImGui::GetContentRegionAvail().x-75.f)*.5f);

            ImGui::TextDisabled("Start / End (hex)");

            ImGui::SetNextItemWidth(fieldWidth);

            ImGui::InputText(
                "##RangeStart",
                rangeStartHex_.data(),
                rangeStartHex_.size(),
                ImGuiInputTextFlags_CharsHexadecimal |
                ImGuiInputTextFlags_CharsUppercase);

            ImGui::SameLine();

            ImGui::SetNextItemWidth(fieldWidth);

            ImGui::InputText(
                "##RangeEnd",
                rangeEndHex_.data(),
                rangeEndHex_.size(),
                ImGuiInputTextFlags_CharsHexadecimal |
                ImGuiInputTextFlags_CharsUppercase);

            const auto parse = [](const auto& text)
                -> std::optional<unsigned> {

                unsigned value = 0;

                const std::string_view input(text.data());

                const auto result = std::from_chars(
                    input.data(),
                    input.data()+input.size(),
                    value,16);

                if (input.empty() ||
                    result.ec != std::errc{} ||
                    result.ptr != input.data()+input.size())
                    return std::nullopt;

                return value;
            };

            const auto begin = parse(rangeStartHex_);
            const auto end = parse(rangeEndHex_);

            const bool valid =
                begin && end &&
                *begin <= *end &&
                *end <= static_cast<unsigned>(size);

            ImGui::SameLine();

            ImGui::BeginDisabled(!valid);

            if (ImGui::SmallButton("Select") && valid) {
                first_ = static_cast<int>(*begin);
                last_ = static_cast<int>(*end);
                cursor_ = first_;
                jumpTo_ = first_;

                byteSelection_.set(
                    first_,last_,bytes.size());
            }

            ImGui::EndDisabled();

            ImGui::Separator();
        }

        const float availableHeight =
            ImGui::GetContentRegionAvail().y;

        const float structureHeight =
            showStructure_ && !sections.empty()
                ? std::min(structureHeight_,
                    std::max(60.f,availableHeight*.45f))
                : 0.f;

        const float hexHeight = std::max(
            40.f,availableHeight-structureHeight-
                (structureHeight > 0.f ? 62.f : 45.f));

        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            dragging_ = false;

        ImGui::PushStyleColor(
            ImGuiCol_Header,ImVec4(.22f,.39f,.61f,1.f));

        ImGui::PushStyleColor(
            ImGuiCol_HeaderHovered,ImVec4(.29f,.43f,.57f,1.f));

        ImGui::BeginChild(
            "HexBytes", ImVec2(0, hexHeight), true,
            ImGuiWindowFlags_HorizontalScrollbar);


        // Choose the largest row width that fits both
        // hexadecimal and ASCII columns.
        const float digitWidth =
            ImGui::CalcTextSize("F").x;

        const float cellWidth =
            ImGui::CalcTextSize("FF").x +
            ImGui::GetStyle().ItemSpacing.x;

        const float rowWidth =
            ImGui::GetContentRegionAvail().x;

        const float offsetWidth =
            ImGui::CalcTextSize("00000000").x + 12.f;

        int bytesPerRow = 4;

        for (int candidate : {32,16,8,4}) {
            const float required =
                offsetWidth +
                candidate*(cellWidth+digitWidth) +
                12.f;

            if (required <= rowWidth) {
                bytesPerRow = candidate;
                break;
            }
        }

        if (jumpTo_ >= 0) {
            ImGui::SetScrollY(
                (jumpTo_ / bytesPerRow) *
                    ImGui::GetTextLineHeightWithSpacing());

            jumpTo_ = -1;
        }

        const auto selectByte = [&](int position,bool extend) {
            if (position < 0 || position >= size)
                return;

            cursor_ = position;

            byteSelection_.click(
                static_cast<std::size_t>(position),
                extend,bytes.size());

            first_ = static_cast<int>(byteSelection_.first);
            last_ = static_cast<int>(byteSelection_.last);
        };

        const auto& io = ImGui::GetIO();

        if (ImGui::IsWindowFocused() && !io.WantTextInput) {
            int delta = 0;

            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
                delta = -1;

            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow))
                delta = 1;

            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
                delta = -bytesPerRow;

            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
                delta = bytesPerRow;

            if (delta && size > 0) {
                selectByte(
                    std::clamp(cursor_+delta,0,size-1),
                    io.KeyShift);

                jumpTo_ = cursor_;
            }

            if (io.KeyCtrl &&
                ImGui::IsKeyPressed(ImGuiKey_A,false)) {
                first_ = 0;
                last_ = size;
                cursor_ = 0;

                byteSelection_.set(0,bytes.size(),bytes.size());
            }

            if (io.KeyCtrl &&
                ImGui::IsKeyPressed(ImGuiKey_C,false)) {
                const auto text = hex(bytes,first_,last_);
                ImGui::SetClipboardText(text.c_str());
            }
        }

        ImGuiListClipper clipper;
        clipper.Begin(
            size/bytesPerRow +
            (size%bytesPerRow != 0));

        while (clipper.Step()) {
            for (int row = clipper.DisplayStart;
                 row < clipper.DisplayEnd; ++row) {

                const int offset = row * bytesPerRow;

                ImGui::PushID(row);
                ImGui::TextDisabled("%08X", offset);

                std::string ascii;

                for (int column = 0; column < bytesPerRow; ++column) {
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

                    const bool selected =
                        position >= first_ && position < last_;

                    const bool provenance =
                        current.focus &&
                        current.focus->contains(
                            static_cast<std::size_t>(position));

                    const bool changed = definitionBytes && definitionDiff_.comparable &&
                        static_cast<std::size_t>(position)<modified.size() && modified[position];
                    if (selected || provenance || changed)
                        ImGui::PushStyleColor(ImGuiCol_Text,
                            changed && !selected ? ImVec4(.95f,.72f,.35f,1.f) : ImVec4(1,1,1,1));

                    if (provenance && !selected)
                        ImGui::PushStyleColor(
                            ImGuiCol_Header,
                            ImVec4(.48f,.35f,.15f,1.f));

                    ImGui::Selectable(
                        label,selected || provenance,0,
                        ImVec2(
                            ImGui::CalcTextSize("FF").x,
                            ImGui::GetTextLineHeight()));

                    if (provenance && !selected)
                        ImGui::PopStyleColor();

                    if (selected || provenance || changed)
                        ImGui::PopStyleColor();

                    const bool hovered =
                        ImGui::IsItemHovered(
                            ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

                    if (hovered &&
                        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        dragging_ = true;
                        selectByte(position,io.KeyShift);
                    } else if (hovered && dragging_ &&
                               ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                        selectByte(position,true);
                    }

                    if (hovered &&
                        ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                        if (!selected)
                            selectByte(position,false);

                        contextRequested_ = true;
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
        ImGui::PopStyleColor(2);

        if (contextRequested_) {
            ImGui::OpenPopup("ByteContext");
            contextRequested_ = false;
        }

        if (ImGui::BeginPopup("ByteContext")) {
            if (ImGui::MenuItem("Copy hex")) {
                const auto text = hex(bytes,first_,last_);
                ImGui::SetClipboardText(text.c_str());
            }

            if (ImGui::MenuItem("Copy ASCII")) {
                const auto text = binary::asciiText(
                    std::span<const std::uint8_t>(bytes).subspan(first_, last_ - first_));

                ImGui::SetClipboardText(text.c_str());
            }

            ImGui::EndPopup();
        }

        ImGui::Text(
            "0x%X - 0x%X | %d bytes",
            first_,last_,last_-first_);

        const int count = last_-first_;

        if (count > 0 && count <= 8) {
            std::uint64_t big = 0;
            std::uint64_t little = 0;

            for (int i=0;i<count;++i) {
                big = (big<<8) | bytes[first_+i];

                little |= std::uint64_t(bytes[first_+i])
                    << (i*8);
            }

            ImGui::TextDisabled(
                "BE: %llu | LE: %llu",
                static_cast<unsigned long long>(big),
                static_cast<unsigned long long>(little));
        }

        if (showStructure_ && !sections.empty()) {

            ImGui::InvisibleButton(
                "##StructureResize",
                ImVec2(ImGui::GetContentRegionAvail().x,5.f));

            if (ImGui::IsItemHovered() || ImGui::IsItemActive())
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);

            if (ImGui::IsItemActive())
                structureHeight_ = std::clamp(
                    structureHeight_-ImGui::GetIO().MouseDelta.y,
                    60.f,600.f);




            bool recognized = false;

            for (const auto& section : sections) {
                if (first_ < 0 || last_ <= first_)
                    break;

                if (section.offset > bytes.size() ||
                    section.size > bytes.size()-section.offset)
                    continue;

                const auto begin =
                    static_cast<std::size_t>(first_);

                const auto end =
                    static_cast<std::size_t>(last_);

                if (begin < section.offset ||
                    end > section.offset+section.size)
                    continue;

                recognized = true;



                const auto separator =
                    section.name.find(" - ");

                const auto field =
                    separator == std::string::npos
                        ? std::string{}
                        : section.name.substr(separator+3);

                const bool textField =
                    field == "Name" ||
                    field == "Description" ||
                    field.starts_with("Interaction ");

                if (current.name == "Asset" &&
                    textField &&
                    section.size >= 2 &&
                    bytes[section.offset+section.size-1] == 10) {

                    std::string decoded;

                    for (std::size_t i = section.offset+1;
                         i < section.offset+section.size-1;
                         ++i) {

                        const auto ch = bytes[i];

                        decoded += ch >= 32 && ch < 127
                            ? static_cast<char>(ch)
                            : '?';
                    }

                    ImGui::TextColored(
                        ImVec4(.55f,.82f,.88f,1.f),
                        "%s",decoded.c_str());

                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("%s",decoded.c_str());

                } else {

                }

                if (begin != section.offset ||
                    end != section.offset+section.size)
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Partial native section selected");

                break;
            }





            ImGui::TextUnformatted("Native structure");

            ImGui::BeginChild(
                "BinarySections",
                ImVec2(0,std::max(40.f,structureHeight-25.f)),
                true);

            for (std::size_t i = 0;
                 i < sections.size(); ++i) {

                const auto& section = sections[i];

                if (section.offset > bytes.size() ||
                    section.size >
                        bytes.size() - section.offset)
                    continue;

                ImGui::PushID(static_cast<int>(i));

                const bool selected =
                    last_ > first_ &&
                    first_ >= static_cast<int>(section.offset) &&
                    last_ <= static_cast<int>(
                        section.offset+section.size);

                const bool intersects =
                    first_ < last_ &&
                    static_cast<std::size_t>(first_) <
                        section.offset+section.size &&
                    static_cast<std::size_t>(last_) >
                        section.offset;

                if (intersects)
                    ImGui::PushStyleColor(
                        ImGuiCol_Header,
                        ImVec4(.23f,.42f,.32f,1.f));

                const bool clicked = ImGui::Selectable(
                    section.name.c_str(),
                    selected || intersects,
                    ImGuiSelectableFlags_AllowDoubleClick);

                if (clicked &&
                    current.name == "Asset" &&
                    ImGui::IsMouseDoubleClicked(
                        ImGuiMouseButton_Left) &&
                    (selection.type == CacheTreeNodeType::Npc ||
                     selection.type == CacheTreeNodeType::Location ||
                     selection.type == CacheTreeNodeType::Item)) {

                    const auto separator =
                        section.name.find(" - ");

                    if (separator != std::string::npos) {
                        unsigned opcode = 0;

                        const auto* begin =
                            section.name.data();

                        const auto* end =
                            begin + separator;

                        const auto parsed =
                            std::from_chars(begin,end,opcode);

                        if (parsed.ec == std::errc{} &&
                            parsed.ptr == end &&
                            opcode != 0)
                            requestedInspectorOpcode = opcode;
                    }
                }

                if (intersects)
                    ImGui::PopStyleColor();

                if (selected &&
                    (structureFocusKey_ != key_ ||
                     structureFocusPayload_ != active_ ||
                     structureFocusFirst_ != first_ ||
                     structureFocusLast_ != last_)) {

                    ImGui::SetScrollHereY(0.5f);

                    structureFocusKey_ = key_;
                    structureFocusPayload_ = active_;
                    structureFocusFirst_ = first_;
                    structureFocusLast_ = last_;
                }

                if (clicked) {

                    first_ = static_cast<int>(section.offset);
                    last_ = first_ +
                        static_cast<int>(section.size);

                    byteSelection_.set(
                        first_, last_, bytes.size());

                    cursor_ = first_;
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





        ImGui::EndChild();
        ImGui::SameLine();

        ImGui::BeginChild(
            "##BinaryTools",ImVec2(34.f,0),false,
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse);

        if (current.physical) {
            const auto& physical = *current.physical;

            if (ui::iconButton(
                    "PhysicalStorage",ui::Icon::Storage,
                    "Physical storage",ImVec2(26,24)))
                ImGui::OpenPopup("PhysicalProvenance");

            if (ImGui::BeginPopup("PhysicalProvenance")) {
                ImGui::Text(
                    "IDX entry: 0x%zX",
                    physical.indexEntry.offset);

                ImGui::BeginChild(
                    "##SectorExtents",
                    ImVec2(330,240),true);

                for (const auto& sector : physical.sectors) {
                    ImGui::PushID(
                        static_cast<int>(sector.sectorId));

                    char label[160];

                    std::snprintf(
                        label,sizeof(label),
                        "Sector %u | DAT 0x%llX | %zu bytes",
                        sector.sectorId,
                        static_cast<unsigned long long>(
                            sector.physicalOffset),
                        sector.storedRange.size);

                    if (ImGui::Selectable(label)) {
                        first_ = static_cast<int>(
                            sector.storedRange.offset);

                        last_ = first_ + static_cast<int>(
                            sector.storedRange.size);

                        cursor_ = first_;
                        jumpTo_ = first_;

                        byteSelection_.set(
                            first_,last_,bytes.size());
                    }

                    ImGui::PopID();
                }

                ImGui::EndChild();
                ImGui::EndPopup();
            }
        }


        if (current.focus &&
            current.focus->size > 0 &&
            current.focus->fits(bytes.size()) &&
            current.focus->size < bytes.size()) {

            if (ui::iconButton(
                    "Locate",ui::Icon::Focus,
                    current.focusLabel.c_str(),
                    ImVec2(26,24))) {

                activatePayload(active_);
            }
        }

        ImGui::Separator();

        if (ui::iconButton(
                "Structure",ui::Icon::Structure,
                "Toggle native structure",ImVec2(26,24),
                showStructure_))
            showStructure_ = !showStructure_;


        if (ui::iconButton(
                "Range",ui::Icon::ByteRange,
                "Toggle hexadecimal range controls",
                ImVec2(26,24),showRange_)) {

            showRange_ = !showRange_;
            syncedFirst_ = syncedLast_ = -1;
        }

        if (ui::iconButton("AllBytes",ui::Icon::SelectAll,"Select all bytes",ImVec2(26,24))) {
            first_ = 0;
            last_ = size;
            byteSelection_.set(0, bytes.size(), bytes.size());
        }


        if (ui::iconButton("CopyHex",ui::Icon::Copy,"Copy selected hex",ImVec2(26,24))) {
            const auto text = hex(bytes, first_, last_);
            ImGui::SetClipboardText(text.c_str());
        }


        ImGui::PushID(key_.c_str());
        ImGui::PushID(active_);

        if (ui::iconButton("ExportBytes",ui::Icon::Download,"Export selected bytes",ImVec2(26,24)))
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

                    binary::writeHexRows(out,
                        std::span<const std::uint8_t>(bytes).subspan(first_, last_ - first_), first_);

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
        ImGui::EndChild();


    }
};

}
