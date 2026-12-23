#include "inspection/BinaryInspection.h"

#include <algorithm>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <utility>

#include "archive/ArchiveFormat.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "binary/BinaryLayout.h"
#include "binary/ByteText.h"
#include "cache/Cache.h"
#include "cache/FileProvenance.h"
#include "command/RecipeJson.h"

namespace eld::forge {
namespace {

using Json = nlohmann::json;
using Bytes = std::vector<std::uint8_t>;
using binary::CompressionType;
using cache::IndexId;
using recipe::bad;
using recipe::number;

constexpr std::size_t MaxSlice = 4096;
constexpr std::size_t MaxExport = 6 * 1024 * 1024;
constexpr std::size_t MaxDecoded = 32 * 1024 * 1024;

IndexId indexId(const Json& args) {
    if (!args.contains("index")) bad("Binary inspection requires index");
    const auto index = number<std::uint8_t>(args.at("index"));
    if (index > static_cast<unsigned>(IndexId::Maps)) bad("Expected a native index from 0 to 4");
    return static_cast<IndexId>(index);
}

struct Page {
    std::uint16_t first, limit;
    explicit Page(const Json& args)
        : first(number<std::uint16_t>(args.value("first", Json(0)))),
          limit(number<std::uint16_t>(args.value("limit", Json(50)))) {
        if (!limit || limit > 250) bad("Binary listing limit must be in 1..250");
    }
};

Json listFiles(const cache::Store& store, IndexId index, const Page& page) {
    Json files = Json::array(), next;
    for (const auto& entry : store.list()) {
        if (entry.fileId < page.first) continue;
        if (files.size() == page.limit) {
            next = entry.fileId;
            break;
        }
        files.push_back({{"id",entry.fileId},{"stored_size",entry.indexEntry.size},
                         {"first_sector",entry.indexEntry.firstSector}});
    }
    return {{"index",index},{"files",std::move(files)},{"next_first",next}};
}

Json memberInfo(const archive::ArchiveFile& file) {
    const auto name = archive::findName(file.nameHash);
    return {{"id",file.id},{"name_hash",file.nameHash},{"name_hint",name ? Json(*name) : Json(nullptr)},
            {"table_offset",file.tableEntry.offset},{"data_offset",file.data.offset},
            {"stored_size",file.compressedSize},{"size",file.uncompressedSize},{"compressed",file.compressed()}};
}

struct Payload {
    std::string name;
    Bytes bytes;
    Json details = Json::object();
    binary::BinaryLayout layout;
    // No direct DAT offset survives a compressed wrapper, body or member.
    std::optional<std::size_t> storedBase = 0;
};

Payload load(const cache::File& file, IndexId index, const Json& args) {
    const bool member = args.contains("member");
    if (args.contains("payload") && !args.at("payload").is_string()) bad("Expected a binary payload name");
    const auto name = args.value("payload", member ? "member" : "stored");
    if (member != (name == "member")) bad("A member ID selects its own decoded payload");
    if (name != "archive" && (args.contains("first") || args.contains("limit")))
        bad("Use first and limit only for a file or archive member listing");
    if (name != "stored" && name != "decoded" && name != "archive" && !member)
        bad("Expected stored, decoded or archive payload, or a member ID");
    if ((member || name == "archive") && index != IndexId::Config)
        bad("Only native index 0 supports archive payloads and members");

    Payload result{name,file.storedBytes()};
    const archive::ArchiveReader reader;
    const auto compression = index == IndexId::Config ? reader.wrapperCompression(file) : file.compression();
    result.details["compression"] = compression == CompressionType::None ? "none" :
                                    compression == CompressionType::Gzip ? "gzip" : "bzip2";
    if (name == "stored") return result;
    if (compression != CompressionType::None) {
        result.bytes = binary::decompress(result.bytes,compression,MaxDecoded);
        result.storedBase.reset();
    }
    if (name == "decoded") return result;

    const auto archive = reader.read(result.bytes,MaxDecoded);
    result.details["archive_compressed"] = archive.header().compressed();
    result.details["member_count"] = archive.count();
    if (archive.header().compressed()) result.storedBase.reset();
    else if (result.storedBase) *result.storedBase += archive::format::HeaderSize;
    if (member) {
        const auto id = number<std::uint16_t>(args.at("member"));
        const auto* selected = archive.find(id);
        if (!selected) throw ForgeError(ErrorKind::Target,"Archive member " + std::to_string(id) + " is absent");
        result.details["member"] = id;
        result.details["member_info"] = memberInfo(*selected);
        const auto mapped = selected->storageMapping().map({0,selected->payload.size()});
        if (!mapped) result.storedBase.reset();
        else if (result.storedBase) *result.storedBase += mapped->offset;
        result.bytes = selected->payload;
    } else {
        const Page page(args);
        Json members = Json::array();
        std::size_t i = page.first;
        for (; i < archive.count() && members.size() < page.limit; ++i)
            members.push_back(memberInfo(archive.list()[i]));
        result.details["members"] = std::move(members);
        result.details["next_first"] = i < archive.count() ? Json(i) : Json(nullptr);
        const auto& sections = archive.sections();
        result.layout.add("File count",sections.fileCount.offset,sections.fileCount.size);
        result.layout.add("File table",sections.fileTable.offset,sections.fileTable.size);
        result.layout.add("File data",sections.fileData.offset,sections.fileData.size);
        result.bytes = archive.payload();
    }
    return result;
}

binary::ByteRange selection(const Json& args, std::size_t size, bool exporting) {
    const auto offset = number<std::size_t>(args.value("offset", Json(0)));
    if (offset > size || (size && offset == size))
        throw ForgeError(ErrorKind::Selection,"Byte offset is outside the selected payload");
    const auto remaining = size - offset;
    const auto length = args.contains("length") ? number<std::size_t>(args.at("length")) :
        exporting ? remaining : std::min<std::size_t>(256,remaining);
    if ((args.contains("length") && !length) || length > remaining)
        throw ForgeError(ErrorKind::Selection,"Byte range exceeds the selected payload or is empty");
    if (length > (exporting ? MaxExport : MaxSlice))
        throw ForgeError(ErrorKind::Selection,exporting ? "Binary exports are limited to 6 MiB" :
                                                         "Binary inspection is limited to 4096 bytes per request");
    return {offset,length};
}

Json provenance(const cache::FileProvenance& file, const Payload& payload, binary::ByteRange range,
                std::size_t first) {
    if (first >= file.sectors.size()) bad("sector_first must be an existing sector ordinal");
    Json sectors = Json::array(), segments = Json::array();
    const auto end = std::min(first + 32,file.sectors.size());
    for (std::size_t i = first; i < end; ++i) {
        const auto& sector = file.sectors[i];
        sectors.push_back({{"sector",sector.sectorId},{"chunk",sector.chunkId},
                           {"stored_offset",sector.storedRange.offset},{"length",sector.storedRange.size},
                           {"physical_offset",sector.physicalOffset}});
    }
    if (payload.storedBase) {
        const auto start = *payload.storedBase + range.offset;
        for (const auto& sector : file.sectors) {
            const auto& stored = sector.storedRange;
            const auto lo = std::max(stored.offset,start);
            const auto hi = std::min(stored.offset + stored.size,start + range.size);
            if (lo >= hi) continue;
            segments.push_back({{"sector",sector.sectorId},{"stored_offset",lo},{"length",hi-lo},
                                {"physical_offset",sector.physicalOffset + (lo-stored.offset)}});
        }
    }
    return {{"index_entry",{{"offset",file.indexEntry.offset},{"length",file.indexEntry.size}}},
            {"stored_size",file.storedSize},{"first_sector",file.sectors.front().sectorId},
            {"sector_count",file.sectors.size()},{"sectors",std::move(sectors)},
            {"next_sector",end < file.sectors.size() ? Json(end) : Json(nullptr)},
            {"mapping",payload.storedBase ? "exact" : "compressed"},{"segments",std::move(segments)}};
}

} // namespace

Json inspectBinary(const cache::Cache& cache, const Json& args) try {
    if (args.contains("project_revision")) number<std::uint64_t>(args.at("project_revision"));
    const auto index = indexId(args);
    const auto store = cache.open(index);
    if (!args.contains("file")) {
        recipe::keys(args,{"index","first","limit","view","project_revision"});
        return listFiles(store,index,Page(args));
    }
    recipe::keys(args,{"index","file","payload","member","offset","length","first","limit",
                       "sector_first","view","project_revision"});
    const auto file = store.get(number<std::uint16_t>(args.at("file")));
    auto payload = load(file,index,args);
    const auto range = selection(args,payload.bytes.size(),false);
    const auto bytes = std::span<const std::uint8_t>(payload.bytes).subspan(range.offset,range.size);
    const auto next = range.offset + range.size;
    const auto first = number<std::uint16_t>(args.value("sector_first", Json(0)));
    std::ostringstream dump;
    binary::writeHexRows(dump,bytes,range.offset);
    auto& result = payload.details;
    for (const auto& section : payload.layout.sections())
        result["sections"].push_back({{"name",section.name},{"offset",section.offset},{"length",section.size}});
    result.update({{"index",index},{"file",file.id()},{"payload",payload.name},{"size",payload.bytes.size()},
                   {"offset",range.offset},{"length",range.size},{"bytes",Bytes(bytes.begin(),bytes.end())},
                   {"hex",binary::hexText(bytes)},{"ascii",binary::asciiText(bytes)},{"dump",dump.str()},
                   {"next_offset",next < payload.bytes.size() ? Json(next) : Json(nullptr)},
                   {"provenance",provenance(cache::describeFile(index,file),payload,range,first)}});
    return std::move(result);
} catch (const ForgeError&) {
    throw;
} catch (const std::exception& error) {
    throw ForgeError(ErrorKind::Target,"Cannot inspect native binary: " + std::string(error.what()));
}

Bytes exportBinary(const cache::Cache& cache, const Json& args) try {
    recipe::keys(args,{"index","file","payload","member","offset","length","format"});
    if (!args.contains("file")) bad("Binary export requires file");
    const auto index = indexId(args);
    const auto format = args.value("format",Json("native"));
    if (format != "native" && format != "dump") bad("Binary output format must be native or dump");
    const auto file = cache.open(index).get(number<std::uint16_t>(args.at("file")));
    const auto payload = load(file,index,args);
    const auto range = selection(args,payload.bytes.size(),true);
    const auto bytes = std::span<const std::uint8_t>(payload.bytes).subspan(range.offset,range.size);
    if (format == "native") return Bytes(bytes.begin(),bytes.end());

    std::ostringstream out;
    out << "Index " << static_cast<unsigned>(index) << " / file " << file.id();
    if (args.contains("member")) out << " / member " << args.at("member");
    out << '\n' << payload.name << "\nSelection: " << range.offset << " - " << range.offset + range.size << "\n\n";
    for (const auto& section : payload.layout.sections()) {
        if (section.offset >= range.offset + range.size || section.offset + section.size <= range.offset) continue;
        out << section.name << " | Offset 0x" << std::hex << section.offset << std::dec
            << " | " << section.size << " bytes\n";
    }
    if (!payload.layout.sections().empty()) out << '\n';
    // Every row has an 8-digit offset, four spaces, spaced hex and ASCII.
    if (out.str().size() + bytes.size() * 4 + 12 * ((bytes.size()+15)/16) > MaxExport)
        throw ForgeError(ErrorKind::Selection,"Hex dump exceeds 6 MiB. Select a smaller range");
    binary::writeHexRows(out,bytes,range.offset);
    const auto text = std::move(out).str();
    return Bytes(text.begin(),text.end());
} catch (const ForgeError&) {
    throw;
} catch (const std::exception& error) {
    throw ForgeError(ErrorKind::Target,"Cannot export native binary: " + std::string(error.what()));
}

}
