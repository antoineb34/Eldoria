// Standalone boundary between the pilot and the stock cache writers and decoders.
#include "assets/content/definition/DefinitionWriter.h"
#include "assets/location/LocationEncoder.h"
#include "assets/location/LocationLoader.h"
#include "assets/map/MapLoader.h"
#include "assets/map/LocationSpawnDecoder.h"
#include "assets/map/LocationSpawnEncoder.h"
#include "assets/map/TerrainDecoder.h"
#include "assets/model/ModelDecoder.h"
#include "assets/model/ModelLoader.h"
#include "assets/texture/TextureLoader.h"
#include "runtime/map/PlacementRevisions.h"
#include "runtime/map/RegionBuilder.h"
#include "storage/archive/Archive.h"
#include "storage/archive/ArchiveParser.h"
#include "storage/archive/ArchiveWriter.h"
#include "storage/cache/Cache.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#include <zlib.h>

#include "binary/ByteWriter.h"

namespace {
namespace fs = std::filesystem;
using eld::cache::FileIdAllocationPolicy;
using eld::cache::IndexId;

template<typename Integer>
Integer number(std::string_view input, std::string_view field) {
    Integer value{};
    const auto [end, error] = std::from_chars(input.begin(), input.end(), value);
    if (error != std::errc{} || end != input.end()) {
        throw std::invalid_argument("Invalid " + std::string(field));
    }
    return value;
}

std::uint16_t id(std::string_view input) {
    return number<std::uint16_t>(input, "16-bit unsigned ID");
}

std::vector<std::uint8_t> readBytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Could not read " + path.string());
    }
    return {std::istreambuf_iterator<char>(file), {}};
}

void writeBytes(const fs::path& path, std::span<const std::uint8_t> bytes) {
    std::ofstream file(path, std::ios::binary);
    file.exceptions(std::ios::failbit | std::ios::badbit);
    if (!bytes.empty()) {
        file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }
    file.close();
}

void extract(const eld::archive::Archive& archive, const fs::path& output, bool ordered) {
    std::ofstream manifest;
    if (ordered) {
        manifest.exceptions(std::ios::failbit | std::ios::badbit);
        manifest.open(output / "members.txt");
    }
    for (const auto& file : archive.list()) {
        if (ordered) {
            manifest << file.nameHash << '\n';
            writeBytes(output / (std::to_string(file.id) + ".bin"), file.payload);
        } else {
            // The pinned independent readback uses the hash-named layout.
            const auto path = output / std::to_string(file.nameHash);
            if (fs::exists(path)) {
                throw std::runtime_error("Hash-named extraction cannot represent duplicate archive members");
            }
            writeBytes(path, file.payload);
        }
    }
    if (ordered) {
        manifest.close();
    }
}

void packArchive(const fs::path& input, const fs::path& output) {
    std::ifstream manifest(input / "members.txt");
    if (!manifest) {
        throw std::runtime_error("Could not read the ordered archive manifest");
    }
    eld::archive::ArchiveWriter writer;
    std::size_t position = 0;
    for (std::string line; std::getline(manifest, line); ++position) {
        const auto hash = number<std::uint32_t>(line, "32-bit archive member hash");
        writer.add({hash, readBytes(input / (std::to_string(position) + ".bin"))});
    }
    if (!manifest.eof()) {
        throw std::runtime_error("Could not read the complete archive manifest");
    }
    writeBytes(output, writer.serialize());
}

std::uint16_t appendLocation(const eld::cache::Cache& cache, const fs::path& output,
                             const eld::location::LocationData& location) {
    const auto config = eld::archive::load(cache.open(IndexId::Config), 2);
    const auto& data = config.get("loc.dat");
    const auto& index = config.get("loc.idx");
    const auto record = eld::location::LocationEncoder{}.encode(location);
    auto appended = eld::definition::DefinitionWriter{}.append(data.payload, index.payload, record);
    eld::archive::ArchiveWriter writer(config);
    writer.replace(data.id, std::move(appended.data));
    writer.replace(index.id, std::move(appended.index));
    writeBytes(output, writer.serialize());
    return appended.id;
}

void encodeSpawns(const fs::path& input, const fs::path& output) {
    std::ifstream source(input);
    if (!source) {
        throw std::runtime_error("Could not read location placements");
    }

    eld::map::MapLocationData spawns;
    for (std::string line; std::getline(source, line);) {
        std::istringstream row(line);
        std::array<std::string, 6> fields;
        for (auto& field : fields) {
            row >> field;
        }
        std::string extra;
        if (!row || row >> extra) {
            throw std::invalid_argument("Expected six fields per location placement");
        }
        spawns.push_back({
            id(fields[0]),
            number<std::uint8_t>(fields[1], "placement plane"),
            number<std::uint8_t>(fields[2], "placement local X"),
            number<std::uint8_t>(fields[3], "placement local Y"),
            number<std::uint8_t>(fields[4], "placement shape"),
            number<std::uint8_t>(fields[5], "placement rotation")
        });
    }
    if (!source.eof()) {
        throw std::runtime_error("Could not read the complete location placement file");
    }

    const auto nativeOrder = [](const eld::map::MapLocationSpawn& spawn) {
        return std::tie(spawn.id, spawn.plane, spawn.x, spawn.y);
    };
    std::ranges::stable_sort(spawns, {}, nativeOrder);
    writeBytes(output, eld::map::LocationSpawnEncoder{}.encode(spawns));
}

void registerRegions(const fs::path& cache, const fs::path& workspace, std::span<char* const> args) {
    std::optional<eld::world::TilePosition> spawn;
    if (args.size() >= 4 && std::string_view(args.front()) == "--spawn") {
        spawn = eld::world::TilePosition{number<int>(args[1], "spawn X"),
                                        number<int>(args[2], "spawn Y"),
                                        number<int>(args[3], "spawn plane")};
        args = args.subspan(4);
    }
    if (args.empty() || args.size() % 4) {
        throw std::invalid_argument(
            "Expected register-regions CACHE WORKSPACE [--spawn X Y PLANE] (REGION_X REGION_Y TERRAIN LOCATIONS)...");
    }

    std::vector<eld::runtime::map::RegionRegistration> regions;
    regions.reserve(args.size() / 4);
    for (std::size_t i = 0; i < args.size(); i += 4) {
        const int x = number<int>(args[i], "region X");
        const int y = number<int>(args[i + 1], "region Y");
        const auto region = eld::map::MapIndexEntry::fromCoordinates(x, y, 0, 0).regionId;
        regions.push_back({
            .regionX = x,
            .regionY = y,
            .terrain = eld::map::TerrainDecoder{}.decode(readBytes(args[i + 2]), region),
            .locations = eld::map::LocationSpawnDecoder{}.decode(readBytes(args[i + 3]))
        });
    }
    eld::runtime::map::PlacementRevisions revisions(workspace, cache);
    std::cout << revisions.registerRegions(regions, spawn) << '\n';
}

void region(const eld::cache::Cache& cache, std::uint16_t regionId) {
    const eld::map::MapLoader maps(cache);
    const auto* entry = maps.findEntry(regionId);
    if (!entry) {
        throw std::invalid_argument("Region is absent from the native map index");
    }
    const auto& entries = maps.entries();
    const auto uses = std::ranges::count(entries, entry->locationFileId, &eld::map::MapIndexEntry::locationFileId)
                    + std::ranges::count(entries, entry->locationFileId, &eld::map::MapIndexEntry::terrainFileId);
    std::cout << "region," << entry->terrainFileId << ',' << entry->locationFileId << ',' << uses << '\n';
    for (const auto& spawn : maps.locations(regionId)) {
        std::cout << "spawn," << spawn.id << ',' << +spawn.plane << ',' << +spawn.x << ','
                  << +spawn.y << ',' << +spawn.type << ',' << +spawn.rotation << '\n';
    }
}

void placement(const eld::cache::Cache& cache, std::uint16_t regionId, std::uint16_t locationId) {
    const eld::map::MapLoader maps(cache);
    const eld::location::LocationLoader locations(cache);
    const auto loaded = eld::runtime::map::RegionBuilder{}.build(regionId, maps, locations);
    const auto& origin = loaded.terrain.origin();
    for (const auto& place : loaded.locations) {
        if (place.id != locationId) {
            continue;
        }
        int blockedTiles = 0;
        for (int dx = 0; dx < place.footprintWidth; ++dx) {
            for (int dy = 0; dy < place.footprintLength; ++dy) {
                auto tile = place.tile;
                tile.x += dx;
                tile.y += dy;
                blockedTiles += loaded.collision.blocked(tile);
            }
        }
        std::cout << "location," << place.id << ',' << place.tile.plane << ','
                  << place.tile.x - origin.x << ',' << place.tile.y - origin.y << ','
                  << +eld::world::quarterTurns(place.rotation) << ',' << place.footprintWidth << ','
                  << place.footprintLength << ',' << place.solid << ','
                  << loaded.collision.blocked(place.tile) << ',' << blockedTiles << '\n';
    }
    const auto& definition = locations.data(locationId);
    for (const auto& model : definition.models) {
        std::cout << "model-id," << model.id << '\n';
    }
}

void model(const eld::cache::Cache& cache, std::uint16_t modelId) {
    const eld::model::ModelLoader models(cache);
    const auto& data = models.get(modelId);
    for (const auto& vertex : data.vertices) {
        std::cout << "v," << vertex.x << ',' << vertex.y << ',' << vertex.z << '\n';
    }
    for (const auto& face : data.faces) {
        std::cout << "f," << face.a << ',' << face.b << ',' << face.c << ',' << face.color << ','
                  << +(face.renderType & 1) << ','
                  << (face.textureId ? static_cast<int>(*face.textureId) : -1) << ','
                  << (face.textureMappingIndex ? static_cast<int>(*face.textureMappingIndex) : -1) << '\n';
    }
    for (const auto& basis : data.textureMappings) {
        std::cout << "m," << basis.originVertex << ',' << basis.uVertex << ',' << basis.vVertex << '\n';
    }
}

void texture(const eld::cache::Cache& cache, std::uint16_t textureId, const fs::path& output) {
    const eld::texture::TextureLoader loader(cache);
    const auto& image = loader.get(textureId);
    std::ofstream file(output, std::ios::binary);
    for (const auto& pixel : image.pixels) {
        file.put(pixel.red).put(pixel.green).put(pixel.blue).put(pixel.alpha);
    }
    if (!file) {
        throw std::runtime_error("Could not write native texture readback");
    }
    std::cout << image.width << ',' << image.height << '\n';
}

void installMap(eld::cache::Cache& cache, std::uint16_t mapId, const fs::path& input) {
    auto payload = readBytes(input);
    eld::map::LocationSpawnDecoder{}.decode(payload);
    cache.open(IndexId::Maps).update(
        mapId, {std::move(payload), eld::binary::CompressionType::Gzip});
}

// Registration and the original review staging use the same native model and archive writers.
std::uint16_t installScenery(eld::cache::Cache& cache, const fs::path& input,
                             std::optional<std::uint16_t> expected)
{
    auto mesh = readBytes(input / "model.bin");
    eld::model::ModelDecoder{}.decode(mesh);
    auto models = cache.open(IndexId::Models);
    std::uint16_t modelId;
    if (!expected) {
        modelId = models.create({std::move(mesh), eld::binary::CompressionType::Gzip},
                                FileIdAllocationPolicy::Append);
    } else {
        // The native version trailer is outside the gzip stream. Keep on-demand metadata in sync.
        using eld::binary::ByteWriter;
        auto configs = cache.open(IndexId::Config);
        auto update = eld::archive::load(configs, 5);
        const auto& modelVersion = update.get("model_version");
        const auto& modelCrc = update.get("model_crc");
        const auto& modelIndex = update.get("model_index");
        ByteWriter versions(modelVersion.payload), checksums(modelCrc.payload), flags(modelIndex.payload);
        const auto versionOffset = std::size_t{*expected} * 2;
        const auto crcOffset = std::size_t{*expected} * 4;
        if (versions.size() % 2 || checksums.size() % 4 ||
            (versionOffset + 2 <= versions.size() &&
             (versions.data()[versionOffset] || versions.data()[versionOffset + 1]))) {
            throw std::runtime_error("Model update tables are malformed or the new model ID is reserved");
        }
        auto body = eld::binary::compress(mesh, eld::binary::CompressionType::Gzip);
        const auto crc = crc32_z(0, body.data(), body.size());
        body.push_back(0);
        body.push_back(1);
        modelId = models.create({std::move(body), eld::binary::CompressionType::None},
                                FileIdAllocationPolicy::Append);
        if (modelId != *expected) {
            throw std::runtime_error("Model allocation changed between planning and registration");
        }
        versions.resize(std::max(versions.size(), versionOffset + 2));
        checksums.resize(std::max(checksums.size(), crcOffset + 4));
        flags.resize(std::max(flags.size(), std::size_t{modelId} + 1));
        versions.setU16(versionOffset, 1);
        checksums.setU32(crcOffset, static_cast<std::uint32_t>(crc));

        eld::archive::ArchiveWriter writer(update);
        writer.replace(modelVersion.id, versions.takeData());
        writer.replace(modelCrc.id, checksums.takeData());
        writer.replace(modelIndex.id, flags.takeData());
        configs.update(5, {writer.serialize(), eld::binary::CompressionType::None});
    }
    auto configs = cache.open(IndexId::Config);
    configs.update(2, {readBytes(input / "config.bin"), eld::binary::CompressionType::None});
    if (fs::exists(input / "textures.bin")) {
        configs.update(6, {readBytes(input / "textures.bin"), eld::binary::CompressionType::None});
    }
    return modelId;
}

void modelPayload(const eld::cache::Cache& cache, std::uint16_t modelId, const fs::path& output) {
    const auto bytes = cache.open(IndexId::Models).get(modelId).getBytes();
    std::ofstream file(output, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!file) {
        throw std::runtime_error("Could not write native model readback");
    }
}

void stage(eld::cache::Cache& cache, std::uint16_t mapId, const fs::path& input) {
    const auto modelId = installScenery(cache, input, std::nullopt);
    installMap(cache, mapId, input / "map.bin");
    std::cout << modelId << '\n';
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 4) {
            throw std::invalid_argument("Expected a command, cache root and ID");
        }
        const std::string_view command = argv[1];
        if (command == "pack-archive" && argc == 4) {
            packArchive(argv[2], argv[3]);
            return 0;
        }
        if (command == "extract-archive" && argc == 4) {
            extract(eld::archive::ArchiveParser{}.parseOrThrow(readBytes(argv[2])), argv[3], true);
            return 0;
        }
        if (command == "encode-spawns" && argc == 4) {
            encodeSpawns(argv[2], argv[3]);
            return 0;
        }
        if (command == "register-regions") {
            registerRegions(argv[2], argv[3], {argv + 4, static_cast<std::size_t>(argc - 4)});
            return 0;
        }
        const fs::path cachePath = argv[2];
        eld::cache::Cache cache(cachePath);
        const auto arg = id(argv[3]);
        if (command == "region" && argc == 4) {
            region(cache, arg);
        } else if (command == "placement" && argc == 5) {
            placement(cache, arg, id(argv[4]));
        } else if (command == "append-location" && argc == 12) {
            const std::string_view name = argv[5];
            const auto width = number<std::uint8_t>(argv[6], "location width");
            const auto depth = number<std::uint8_t>(argv[7], "location depth");
            const auto solid = number<std::uint8_t>(argv[8], "location collision flag");
            if (name.empty() || name.size() > 80 || std::ranges::any_of(name, [](char c) {
                    return c < 32 || c > 126;
                }) || width < 1 || width > 64 || depth < 1 || depth > 64 || solid > 1) {
                throw std::invalid_argument("Invalid static location name, footprint or collision flag");
            }
            eld::location::LocationData location;
            location.name = name;
            location.models.push_back({arg, std::nullopt});
            location.width = width;
            location.length = depth;
            location.solid = solid != 0;
            location.impenetrable = location.solid;
            location.interactionType = 0;
            location.offsetX = number<std::int16_t>(argv[9], "native location X offset");
            location.offsetY = number<std::int16_t>(argv[10], "native location Y offset");
            location.offsetZ = number<std::int16_t>(argv[11], "native location Z offset");
            std::cout << appendLocation(cache, argv[4], location) << '\n';
        } else if (command == "model" && argc == 4) {
            model(cache, arg);
        } else if (command == "model-payload" && argc == 5) {
            modelPayload(cache, arg, argv[4]);
        } else if (command == "texture" && argc == 5) {
            texture(cache, arg, argv[4]);
        } else if ((command == "extract" || command == "extract-members") && argc == 5) {
            extract(eld::archive::load(cache.open(IndexId::Config), arg), argv[4],
                    command == "extract-members");
        } else if ((command == "stage" || command == "stage-map" || command == "register") && argc == 5) {
            if (!fs::is_regular_file(cachePath / ".asset-pipeline-copy")) {
                throw std::runtime_error("Native writes require a marked staging copy");
            }
            if (command == "stage-map") {
                installMap(cache, arg, argv[4]);
            } else if (command == "register") {
                std::cout << installScenery(cache, argv[4], arg) << '\n';
            } else {
                stage(cache, arg, argv[4]);
            }
        } else {
            throw std::invalid_argument("Invalid command or arguments");
        }
    } catch (const std::exception& error) {
        std::cerr << "asset cache bridge: " << error.what() << '\n';
        return 1;
    }
}
