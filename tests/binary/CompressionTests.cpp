#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

#include "binary/Compression.h"

namespace {

using eld::binary::CompressionHeaderSize;
using eld::binary::CompressionType;
using eld::binary::compress;
using eld::binary::decompress;
using Bytes = std::vector<std::uint8_t>;

}

TEST_CASE("Compression round-trips byte views with explicit output limits") {
    const auto type = GENERATE(CompressionType::None, CompressionType::Gzip, CompressionType::Bzip2);
    const Bytes input(8194, 37);
    const auto body = std::span(input).subspan(1, 8192);
    const auto compressed = compress(body, type);
    const Bytes expected(body.begin(), body.end());

    CHECK(decompress(compressed, type) == expected);
    CHECK(decompress(compressed, type, expected.size()) == expected);
    CHECK_THROWS_AS(decompress(compressed, type, expected.size() - 1), std::length_error);
    CHECK_THROWS_AS(decompress(compressed, type, 0), std::length_error);
    CHECK(decompress(compress({}, type), type, 0).empty());
}

TEST_CASE("Truncated and malformed compressed streams throw") {
    const auto type = GENERATE(CompressionType::Gzip, CompressionType::Bzip2);
    const Bytes input(8192, 128);
    auto compressed = compress(input, type);

    CHECK_THROWS_AS(decompress({}, type), std::runtime_error);
    CHECK_THROWS_AS(decompress(Bytes{1, 2, 3, 4, 5, 6}, type), std::runtime_error);
    CHECK_THROWS_AS(decompress(std::span(compressed).first(compressed.size() / 2), type),
                    std::runtime_error);
    CHECK_THROWS_AS(decompress(std::span(compressed).first(compressed.size() - 1), type),
                    std::runtime_error);

    compressed[compressed.size() / 2] ^= 0x80;
    CHECK_THROWS_AS(decompress(compressed, type), std::runtime_error);
}

TEST_CASE("Native version trailers and headerless Bzip2 bodies remain readable") {
    const Bytes input(6000, 17);
    auto gzip = compress(input, CompressionType::Gzip);
    gzip.insert(gzip.end(), {0, 1});
    CHECK(decompress(gzip, CompressionType::Gzip, input.size()) == input);

    const auto bzip = compress(input, CompressionType::Bzip2);
    const auto body = std::span(bzip).subspan(CompressionHeaderSize);
    CHECK(decompress(body, CompressionType::Bzip2, input.size()) == input);
    CHECK_THROWS_AS(decompress(body, CompressionType::Bzip2, input.size() - 1), std::length_error);
    CHECK_THROWS_AS(decompress(body.first(body.size() - 1), CompressionType::Bzip2), std::runtime_error);
}
