// Standalone boundary between the pilot and the stock cache writers and decoders.
#include "assets/location/LocationLoader.h"
#include "assets/map/MapLoader.h"
#include "assets/map/LocationSpawnDecoder.h"
#include "assets/model/ModelDecoder.h"
#include "assets/model/ModelLoader.h"
#include "assets/texture/TextureLoader.h"
#include "runtime/map/RegionBuilder.h"
#include "storage/archive/Archive.h"
#include "storage/cache/Cache.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace {
namespace fs = std::filesystem;
using eld::cache::IndexId;

std::uint16_t id(std::string_view input) {
    std::uint16_t value{};
    const auto [end, error] = std::from_chars(input.begin(), input.end(), value);
    if (error != std::errc{} || end != input.end()) {
        throw std::invalid_argument("Expected a 16-bit unsigned ID");
    }
    return value;
}

std::vector<std::uint8_t> readBytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Could not read " + path.string());
    }
    return {std::istreambuf_iterator<char>(file), {}};
}

void extract(const eld::cache::Cache& cache, std::uint16_t archiveId, const fs::path& output) {
    const auto archive = eld::archive::load(cache.open(IndexId::Config), archiveId);
    for (const auto& file : archive.list()) {
        std::ofstream data(output / std::to_string(file.nameHash), std::ios::binary);
        data.write(reinterpret_cast<const char*>(file.payload.data()), file.payload.size());
        if (!data) {
            throw std::runtime_error("Could not extract archive member");
        }
    }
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

void stage(eld::cache::Cache& cache, std::uint16_t mapId, const fs::path& input) {
    auto mesh = readBytes(input / "model.bin");
    eld::model::ModelDecoder{}.decode(mesh);
    const auto modelId = cache.open(IndexId::Models).create(
        {std::move(mesh), eld::binary::CompressionType::Gzip});
    cache.open(IndexId::Config).update(
        2, {readBytes(input / "config.bin"), eld::binary::CompressionType::None});
    if (fs::exists(input / "textures.bin")) {
        cache.open(IndexId::Config).update(
            6, {readBytes(input / "textures.bin"), eld::binary::CompressionType::None});
    }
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
        const fs::path cachePath = argv[2];
        eld::cache::Cache cache(cachePath);
        const auto arg = id(argv[3]);
        if (command == "region" && argc == 4) {
            region(cache, arg);
        } else if (command == "placement" && argc == 5) {
            placement(cache, arg, id(argv[4]));
        } else if (command == "model" && argc == 4) {
            model(cache, arg);
        } else if (command == "texture" && argc == 5) {
            texture(cache, arg, argv[4]);
        } else if (command == "extract" && argc == 5 && (arg == 2 || arg == 6)) {
            extract(cache, arg, argv[4]);
        } else if ((command == "stage" || command == "stage-map") && argc == 5) {
            if (!fs::is_regular_file(cachePath / ".asset-pipeline-copy")) {
                throw std::runtime_error("Native writes require a marked staging copy");
            }
            if (command == "stage-map") {
                installMap(cache, arg, argv[4]);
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
