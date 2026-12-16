#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>

#include "archive/ArchiveReader.h"
#include "cache/Cache.h"
#include "metadata/RegionIndexDecoder.h"
#include "region/RegionDecoder.h"
#include "region/RegionEncoder.h"

namespace {

struct Totals {
    std::size_t indexed = 0;
    std::size_t terrain = 0;
    std::size_t locations = 0;
    std::size_t semantic = 0;
    std::size_t exactTerrain = 0;
    std::size_t exactLocations = 0;
    std::size_t exactBoth = 0;
    std::size_t preserving = 0;

    Totals& operator+=(const Totals& other) {
        indexed += other.indexed;
        terrain += other.terrain;
        locations += other.locations;
        semantic += other.semantic;
        exactTerrain += other.exactTerrain;
        exactLocations += other.exactLocations;
        exactBoth += other.exactBoth;
        preserving += other.preserving;
        return *this;
    }

    void print(const std::filesystem::path& name) const {
        std::cout << name << '\t' << indexed << '\t' << terrain << '\t' << locations << '\t' << semantic << '\t'
                  << exactTerrain << '\t' << exactLocations << '\t' << exactBoth << '\t' << preserving << '\n';
    }
};

}

TEST_CASE("Native fixture regions preserve source semantics and original terrain tags", "[region-corpus][native-fixtures]")
{
    namespace fs = std::filesystem;
    using namespace eld::assets::region;
    using eld::cache::IndexId;
    const auto* roots = std::getenv("ELDORIA_REVIEW_FIXTURES");
    const auto* fallback = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    std::vector<fs::path> caches;
    if (roots) {
        for (const auto& file : fs::recursive_directory_iterator(roots)) {
            if (file.is_regular_file() && file.path().filename() == "main_file_cache.idx0") {
                caches.push_back(file.path().parent_path());
            }
        }
    } else if (fallback) {
        caches.emplace_back(fallback);
    } else {
        SKIP("Set ELDORIA_REVIEW_FIXTURES to the native fixture directory");
    }
    REQUIRE_FALSE(caches.empty());
    std::ranges::sort(caches);
    Totals total;
    std::map<std::string, std::size_t> failures;
    const RegionDecoder decoder;
    const RegionEncoder encoder;
    constexpr std::array<std::uint8_t, 1> NoLocations{0};
    static constexpr std::array<std::uint8_t, Region::TileCount> ImplicitTerrain{};
    std::cout << "cache\tindexed\tterrain\tlocations\tsemantic\texact_terrain\texact_locations\texact_pair\tpreserved_terrain\n";
    for (const auto& path : caches) {
        CAPTURE(path);
        const eld::cache::Cache cache(path);
        const auto archive = eld::archive::ArchiveReader{}.read(cache.open(IndexId::Config), 5);
        const auto index = eld::assets::metadata::RegionIndexDecoder{}.decode(archive.get("map_index").payload);
        const auto maps = cache.open(IndexId::Maps);
        Totals stats;
        for (const auto& entry : index.entries) {
            CAPTURE(entry.regionId, entry.terrainFileId, entry.locationFileId);
            ++stats.indexed;
            std::vector<std::uint8_t> terrain, locations;
            auto source = std::make_unique<Region>();
            const auto decode = [&](std::uint16_t id, std::string_view kind, auto&& accept) {
                if (!maps.find(id)) {
                    ++failures[std::string("missing ") + std::string(kind)];
                    std::cout << "missing\t" << path << '\t' << entry.regionId << '\t' << id << '\t' << kind << '\n';
                    return false;
                }
                try {
                    accept(maps.get(id).decodedBytes());
                    return true;
                } catch (const std::exception& error) {
                    ++failures[std::string(kind) + ": " + error.what()];
                    std::cout << "invalid\t" << path << '\t' << entry.regionId << '\t' << id << '\t' << error.what() << '\n';
                    return false;
                }
            };
            const bool hasTerrain = decode(entry.terrainFileId, "terrain", [&](auto bytes) {
                *source = decoder.decode(entry.regionId, bytes, NoLocations);
                terrain = std::move(bytes);
                ++stats.terrain;
            });
            const bool hasLocations = decode(entry.locationFileId, "locations", [&](auto bytes) {
                source->locations = decoder.decode(entry.regionId, ImplicitTerrain, bytes).locations;
                locations = std::move(bytes);
                ++stats.locations;
            });
            if (!hasTerrain || !hasLocations) continue;
            const auto canonical = encoder.encode(*source);
            const auto rebuilt = decoder.decode(entry.regionId, canonical.terrain, canonical.locations);
            REQUIRE(rebuilt == *source);
            const auto repeated = encoder.encode(rebuilt);
            REQUIRE(canonical.terrain == repeated.terrain);
            REQUIRE(canonical.locations == repeated.locations);
            const auto preserving = encoder.encode(terrain, rebuilt);
            REQUIRE(preserving.terrain == terrain);
            REQUIRE(decoder.decode(entry.regionId, preserving.terrain, preserving.locations) == *source);
            ++stats.semantic;
            stats.exactTerrain += canonical.terrain == terrain;
            stats.exactLocations += canonical.locations == locations;
            stats.exactBoth += canonical.terrain == terrain && canonical.locations == locations;
            ++stats.preserving;
        }
        stats.print(roots ? fs::relative(path, roots) : path);
        total += stats;
    }
    total.print("TOTAL");
    for (const auto& [reason, count] : failures) std::cout << "DIAGNOSTIC\t" << count << '\t' << reason << '\n';
    REQUIRE(total.semantic > 0);
}
