#pragma once

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "cache/Cache.h"

namespace eld::forge::test {

struct DefinitionFixture {
    std::filesystem::path root;

    DefinitionFixture() {
        auto pattern = (std::filesystem::temp_directory_path() / "eldoria-definition-forge-XXXXXX").string();
        const char* path = ::mkdtemp(pattern.data());
        REQUIRE(path);
        root = path;
        REQUIRE(std::ofstream(root / "main_file_cache.dat", std::ios::binary));
        for (int index = 0; index < 5; ++index) {
            REQUIRE(std::ofstream(root / ("main_file_cache.idx" + std::to_string(index)), std::ios::binary));
        }
        auto config = cache().open(cache::IndexId::Config);
        constexpr auto Raw = binary::CompressionType::None;
        REQUIRE(config.create({{0}, Raw}) == 0);
        REQUIRE(config.create({{0}, Raw}) == 1);
        archive::ArchiveWriter writer;
        for (const auto family : {"flo", "idk", "obj", "loc", "mes", "mesanim", "npc", "param",
                                  "seq", "spotanim", "varbit", "varp"}) {
            const bool item = std::string_view(family) == "obj";
            auto record = item ? std::vector<std::uint8_t>{0, 1, 1, 0, 42, 0} : std::vector<std::uint8_t>{0, 1, 0};
            writer.add({archive::hashName(std::string(family) + ".dat"), record});
            writer.add({archive::hashName(std::string(family) + ".idx"),
                        {0, 1, 0, static_cast<std::uint8_t>(record.size() - 2)}});
        }
        REQUIRE(config.create({writer.serialize(), Raw}) == 2);
        for (int id = 3; id < 6; ++id) REQUIRE(config.create({{0}, Raw}) == id);
        archive::ArchiveWriter textures;
        textures.add({archive::hashName("0.dat"), {0, 0}});
        REQUIRE(config.create({textures.serialize(), Raw}) == 6);
        // Contextual checks identify occupied cache entries independently of payload decoding.
        auto models = cache().open(cache::IndexId::Models);
        REQUIRE(models.create({{0}, Raw}) == 0);
        REQUIRE(models.create({{0}, Raw}) == 1);
    }

    ~DefinitionFixture() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    eld::cache::Cache cache() const { return eld::cache::Cache(root); }

    auto nativeConfiguration() const { return cache().open(cache::IndexId::Config).get(2).storedBytes(); }
};

} // namespace eld::forge::test
