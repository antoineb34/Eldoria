// Standalone boundary between the pilot and the stock cache writers and decoders.
#include "assets/floor/FloorStore.h"
#include "assets/location/LocationStore.h"
#include "map/MapIndexData.h"
#include "region/RegionStore.h"
#include "assets/map/LocationSpawnDecoder.h"
#include "assets/model/ModelDecoder.h"
#include "assets/model/ModelEncoder.h"
#include "assets/model/ModelStore.h"
#include "assets/image/texture/TextureStore.h"
#include "assets/image/sprite/SpriteStore.h"
#include "assets/image/title/TitleStore.h"
#include "graphics/image/ImageBuilder.h"
#include "graphics/image/JpegReader.h"
#include "graphics/model/ModelCompiler.h"
#include "graphics/model/ModelReader.h"
#include "graphics/sprite/SpriteBuilder.h"
#include "graphics/texture/TextureBuilder.h"
#include "image/ImageSession.h"
#include "world/region/RegionLoader.h"
#include "storage/archive/ArchiveReader.h"
#include "storage/cache/Cache.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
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

std::optional<std::uint32_t> floorRgb(std::string_view input) {
    if (input == "-") {
        return std::nullopt;
    }
    std::uint32_t value{};
    const auto [end, error] = std::from_chars(input.begin(), input.end(), value, 16);
    if (input.size() != 6 || error != std::errc{} || end != input.end()) {
        throw std::invalid_argument("Expected a six-digit floor RGB or '-'");
    }
    return value;
}

void inspectFloor(const eld::cache::Cache& cache, std::uint16_t floorId) {
    const eld::floor::FloorStore floors(cache);
    const auto& floor = floors.data(floorId);
    const auto printRgb = [](std::optional<std::uint32_t> rgb) {
        if (rgb) {
            std::cout << std::hex << std::setw(6) << std::setfill('0') << *rgb << std::dec;
        } else {
            std::cout << '-';
        }
    };
    std::cout << "id=" << floorId << " rgb=";
    printRgb(floor.rgb);
    std::cout << " texture=";
    if (floor.textureId) {
        std::cout << *floor.textureId;
    } else {
        std::cout << '-';
    }
    std::cout << " secondary-rgb=";
    printRgb(floor.secondaryRgb);
    std::cout << " overlay=" << floor.overlay << " occlude=" << floor.occlude
              << " name=" << std::quoted(floor.name) << '\n';
}

std::uint16_t authorFloor(const eld::cache::Cache& cache, const fs::path& path,
                          std::optional<std::uint16_t> floorId, char** fields) {
    if (!fs::is_regular_file(path / ".asset-pipeline-copy")) {
        throw std::runtime_error("Native writes require a marked staging copy");
    }
    eld::floor::FloorData data;
    data.rgb = floorRgb(fields[0]);
    const std::string_view texture = fields[1];
    if (texture != "-") {
        data.textureId = id(texture);
        if (!eld::assets::image::TextureStore(cache).contains(*data.textureId)) {
            throw std::invalid_argument("Floor texture does not exist in the native cache");
        }
    }
    data.secondaryRgb = floorRgb(fields[2]);
    const std::string_view layer = fields[3];
    const std::string_view occlusion = fields[4];
    if (layer != "overlay" && layer != "underlay") {
        throw std::invalid_argument("Expected 'overlay' or 'underlay'");
    }
    if (occlusion != "occlude" && occlusion != "no-occlude") {
        throw std::invalid_argument("Expected 'occlude' or 'no-occlude'");
    }
    data.overlay = layer == "overlay";
    data.occlude = occlusion == "occlude";
    data.name = fields[5];

    eld::floor::FloorStore floors(cache);
    if (floorId) {
        floors.update(*floorId, data);
        return *floorId;
    }
    return floors.create(data);
}

std::vector<std::uint8_t> readBytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Could not read " + path.string());
    }
    return {std::istreambuf_iterator<char>(file), {}};
}

void extract(const eld::cache::Cache& cache, std::uint16_t archiveId, const fs::path& output) {
    const auto archive = eld::archive::ArchiveReader{}.read(cache.open(IndexId::Config), archiveId);
    for (const auto& file : archive.list()) {
        std::ofstream data(output / std::to_string(file.nameHash), std::ios::binary);
        data.write(reinterpret_cast<const char*>(file.payload.data()), file.payload.size());
        if (!data) {
            throw std::runtime_error("Could not extract archive member");
        }
    }
}

void region(const eld::cache::Cache& cache, std::uint16_t regionId) {
    const eld::region::RegionStore maps(cache);
    const auto index = eld::map::readMapIndex(cache);
    const auto* entry = index.find(regionId);
    if (!entry) {
        throw std::invalid_argument("Region is absent from the native map index");
    }
    const auto& entries = index.entries;
    const auto uses = std::ranges::count(entries, entry->locationFileId, &eld::map::MapIndexEntry::locationFileId)
                    + std::ranges::count(entries, entry->locationFileId, &eld::map::MapIndexEntry::terrainFileId);
    std::cout << "region," << entry->terrainFileId << ',' << entry->locationFileId << ',' << uses << '\n';
    for (const auto& spawn : maps.read(regionId).locations) {
        std::cout << "spawn," << spawn.definitionId << ',' << +spawn.level << ',' << spawn.position.x << ','
                  << spawn.position.y << ',' << +spawn.shape << ',' << +spawn.rotation << '\n';
    }
}

void placement(const eld::cache::Cache& cache, std::uint16_t regionId, std::uint16_t locationId) {
    const eld::region::RegionStore maps(cache);
    const eld::location::LocationStore locations(cache);
    const auto loaded = eld::world::RegionLoader(maps, locations).load(maps.read(regionId));
    const auto& origin = loaded.origin();
    std::shared_ptr<const eld::location::LocationData> definition;
    for (const auto& place : loaded.locations()) {
        if (place.id != locationId) {
            continue;
        }
        if (!definition) {
            definition = place.definition;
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
    if (!definition) {
        definition = locations.data(locationId);
    }
    for (const auto& model : definition->models) {
        std::cout << "model-id," << model.id << '\n';
    }
}

void model(const eld::cache::Cache& cache, std::uint16_t modelId) {
    const eld::assets::model::ModelStore models(cache);
    const auto loaded = models.read(modelId);
    const auto& data = *loaded;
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

void writePixels(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> bytes,
                 const fs::path& output) {
    std::ofstream file(output, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!file) {
        throw std::runtime_error("Could not write image readback");
    }
    std::cout << width << ',' << height << '\n';
}

void texture(const eld::cache::Cache& cache, std::uint16_t textureId, const fs::path& output) {
    const eld::assets::image::TextureStore store(cache);
    const auto rgba = eld::graphics::ImageBuilder{}.build(*store.read(textureId), eld::graphics::ImageBounds::Canvas);
    const auto image = eld::graphics::TextureBuilder{}.build(rgba);
    writePixels(image->width, image->height, image->rgba, output);
}

eld::forge::CommitResult publishImage(const eld::cache::Cache& cache, const fs::path& input,
                                       eld::forge::ImageDestination destination,
                                       std::optional<eld::forge::ImageTarget> replace = {}) {
    using namespace eld::forge;
    if (!replace) {
        ImageSession imported(cache, ImportedImage{input, std::move(destination)});
        return imported.commit();
    }
    ImageSession imported(cache, ImportedImage{input, {}});
    ImageSession existing(cache, *replace);
    existing.execute({ImageOperation{ReplaceRaster{imported.draft()}}});
    return existing.commit({.resizeCanvas = true});
}

eld::assets::image::SpriteArchive spriteArchive(std::string_view input) {
    using eld::assets::image::SpriteArchive;
    if (input == "title") return SpriteArchive::Title;
    if (input == "media") return SpriteArchive::Media;
    throw std::invalid_argument("Sprite archive must be title or media");
}

void installMap(eld::cache::Cache& cache, std::uint16_t mapId, const fs::path& input) {
    auto payload = readBytes(input);
    eld::map::LocationSpawnDecoder{}.decode(payload);
    cache.open(IndexId::Maps).update(
        mapId, {std::move(payload), eld::binary::CompressionType::Gzip});
}

template<class Number>
Number field(std::string_view text) {
    Number result{};
    const auto [end, error] = std::from_chars(text.begin(), text.end(), result);
    if (error != std::errc{} || end != text.data() + text.size()) {
        throw std::invalid_argument("Invalid numeric field in native model records");
    }
    return result;
}

eld::assets::model::Model readNativeRecords(const fs::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("Could not open native model records " + path.string());
    }
    eld::assets::model::Model model;
    std::string line;
    while (std::getline(input, line)) {
        std::vector<std::string_view> fields;
        std::string_view remaining(line);
        auto separator = remaining.find(',');
        while (separator != std::string_view::npos) {
            fields.push_back(remaining.substr(0, separator));
            remaining.remove_prefix(separator + 1);
            separator = remaining.find(',');
        }
        fields.push_back(remaining);
        if (fields[0] == "v" && fields.size() == 4) {
            model.vertices.push_back({field<float>(fields[1]), field<float>(fields[2]), field<float>(fields[3]), {}});
        } else if (fields[0] == "f" && fields.size() == 8) {
            eld::assets::model::Face face{
                .a = field<std::uint32_t>(fields[1]),
                .b = field<std::uint32_t>(fields[2]),
                .c = field<std::uint32_t>(fields[3]),
                .color = field<std::uint16_t>(fields[4]),
                .renderType = field<std::uint8_t>(fields[5]),
                .skin = std::nullopt, .textureId = std::nullopt, .textureMappingIndex = std::nullopt
            };
            if (fields[6] != "-1") {
                face.textureId = field<std::uint16_t>(fields[6]);
            }
            if (fields[7] != "-1") {
                face.textureMappingIndex = field<std::uint32_t>(fields[7]);
            }
            model.faces.push_back(face);
        } else if (fields[0] == "m" && fields.size() == 4) {
            model.textureMappings.push_back({field<std::uint32_t>(fields[1]), field<std::uint32_t>(fields[2]),
                                             field<std::uint32_t>(fields[3])});
        } else {
            throw std::invalid_argument("Invalid native model record in " + path.string());
        }
    }
    if (input.bad()) {
        throw std::runtime_error("Could not read native model records " + path.string());
    }
    return model;
}

void saveBytes(const fs::path& path, std::span<const std::uint8_t> bytes) {
    std::ofstream output(path, std::ios::binary);
    if (!output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("Could not write " + path.string());
    }
}

std::uint16_t authorModel(const eld::cache::Cache& cache, const fs::path& input,
                          std::optional<eld::assets::model::ModelId> current) {
    const auto document = eld::graphics::ModelReader{}.read(input);
    const eld::assets::image::TextureStore textures(cache);
    eld::graphics::ModelCompileOptions options{
        .quantizeColor = true, .quantizeAlpha = true, .dropNonNativeAttributes = true, .textures = {}
    };
    for (const auto& texture : document.textures) {
        const auto* id = std::get_if<eld::assets::image::TextureId>(&texture.source);
        if (id) {
            if (const auto resolved = textures.find(*id)) {
                const auto image = eld::graphics::ImageBuilder{}.build(*resolved, eld::graphics::ImageBounds::Canvas);
                const bool opaque = std::ranges::all_of(image.pixels, [](const auto& pixel) { return pixel.alpha == 255; });
                options.textures.emplace(texture.id, eld::graphics::NativeTextureBinding{*id, opaque});
            }
        }
    }
    auto compiled = eld::graphics::ModelCompiler{}.compile(document, options);
    eld::assets::model::ModelStore models(cache);
    if (current) {
        models.update(*current, compiled);
        return *current;
    }
    return models.create(compiled);
}

std::uint16_t installScenery(eld::cache::Cache& cache, const fs::path& input,
                             std::optional<std::uint16_t> expected) {
    if (expected && cache.open(IndexId::Models).slotCount() != *expected) {
        throw std::runtime_error("Model allocation changed between planning and registration");
    }
    const auto records = input / "model.csv";
    const auto model = fs::exists(records) ? readNativeRecords(records) :
        eld::assets::model::ModelDecoder{}.decode(readBytes(input / "model.bin"));
    const auto modelId = eld::assets::model::ModelStore(cache).create(model);
    cache.open(IndexId::Config).update(2, {readBytes(input / "config.bin"), eld::binary::CompressionType::None});
    return modelId;
}

void modelPayload(const eld::cache::Cache& cache, std::uint16_t modelId, const fs::path& output) {
    const auto bytes = cache.open(IndexId::Models).get(modelId).decodedBytes();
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
        const fs::path cachePath = argv[2];
        eld::cache::Cache cache(cachePath);
        if (command == "encode-model" && argc == 5) {
            saveBytes(argv[4], eld::assets::model::ModelEncoder{}.encode(readNativeRecords(argv[3])));
            return 0;
        }
        if (command == "model-create" && argc == 4) {
            std::cout << authorModel(cache, argv[3], std::nullopt) << '\n';
            return 0;
        }
        if (command == "model-update" && argc == 5) {
            std::cout << authorModel(cache, argv[4], id(argv[3])) << '\n';
            return 0;
        }
        if (command == "floor-create" && argc == 9) {
            std::cout << authorFloor(cache, cachePath, std::nullopt, argv + 3) << '\n';
            return 0;
        }
        if (command == "floor-update" && argc == 10) {
            std::cout << authorFloor(cache, cachePath, id(argv[3]), argv + 4) << '\n';
            return 0;
        }
        if (command == "texture-create" && argc == 4) {
            std::cout << std::get<eld::forge::TextureTarget>(publishImage(cache, argv[3], eld::forge::NewTexture{}).identity).id << '\n';
            return 0;
        }
        if (command == "texture-update" && argc == 5) {
            std::cout << std::get<eld::forge::TextureTarget>(publishImage(cache, argv[4], {}, eld::forge::TextureTarget{id(argv[3])}).identity).id << '\n';
            return 0;
        }
        if ((command == "sprite-create" || command == "sprite-update") && argc == 6) {
            using namespace eld::forge;
            const auto category = spriteArchive(argv[3]);
            const auto result = command == "sprite-create"
                ? publishImage(cache, argv[5], NewSprite{category, argv[4]})
                : publishImage(cache, argv[5], {}, SpriteTarget{category, id(argv[4]), 0});
            std::cout << std::get<SpriteTarget>(result.identity).member << '\n';
            return 0;
        }
        if (command == "sprite" && argc == 7) {
            const eld::assets::image::SpriteStore store(cache, spriteArchive(argv[3]));
            const auto frame = id(argv[5]);
            const auto group = store.find(id(argv[4]), frame);
            if (!group) {
                throw std::out_of_range("Sprite group or frame does not exist");
            }
            const auto image = eld::graphics::SpriteBuilder{}.build(*group, frame);
            writePixels(image.width, image.height, image.bytes(), argv[6]);
            return 0;
        }
        if (command == "title" && argc == 4) {
            const eld::assets::image::TitleStore store(cache);
            const auto image = eld::graphics::JpegReader{}.read(store.jpegBytes());
            writePixels(image.width, image.height, image.bytes(), argv[3]);
            return 0;
        }
        const auto arg = id(argv[3]);
        if (command == "floor" && argc == 4) {
            inspectFloor(cache, arg);
        } else if (command == "region" && argc == 4) {
            region(cache, arg);
        } else if (command == "placement" && argc == 5) {
            placement(cache, arg, id(argv[4]));
        } else if (command == "model" && argc == 4) {
            model(cache, arg);
        } else if (command == "model-payload" && argc == 5) {
            modelPayload(cache, arg, argv[4]);
        } else if (command == "texture" && argc == 5) {
            texture(cache, arg, argv[4]);
        } else if (command == "extract" && argc == 5 && (arg == 2 || arg == 5 || arg == 6)) {
            extract(cache, arg, argv[4]);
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
