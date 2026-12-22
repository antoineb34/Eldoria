#include <fstream>

#include <catch2/catch_test_macros.hpp>

#include "../support/TemporaryDirectory.h"
#include "image/WebpReader.h"

namespace {

using namespace eld::graphics;
using Bytes = std::vector<std::uint8_t>;

// Synthetic 2x2 VP8L with opaque, translucent and transparent pixels.
// Keep the encoded fixture here so tests require only the decoder.
const Bytes lossless{
    0x52,0x49,0x46,0x46,0x3e,0x00,0x00,0x00,0x57,0x45,0x42,0x50,0x56,0x50,0x38,0x4c,
    0x31,0x00,0x00,0x00,0x2f,0x01,0x40,0x00,0x10,0x1f,0x20,0x10,0x20,0x44,0xf9,0x1f,
    0x10,0x65,0x43,0x20,0x40,0x68,0x90,0xe0,0xff,0x91,0x90,0x80,0xf0,0x3f,0x3a,0x6a,
    0x02,0x01,0x41,0xd1,0x79,0xbb,0x05,0xe0,0x5f,0x53,0x06,0xb2,0x01,0xca,0x54,0x61,
    0x16,0xd1,0xff,0xf8,0x00,0x00
};

void expectError(const Bytes& bytes, WebpReadErrorKind kind) {
    try {
        (void)WebpReader{}.read(bytes);
        FAIL("WebP reader accepted invalid image");
    } catch (const WebpReadError& error) {
        CHECK(error.kind() == kind);
    }
}

TEST_CASE("WebP stills decode to row-major unassociated RGBA", "[forge][asset-actions][staged-input][webp]") {
    const RgbaImage expected{2,2,{{17,51,238,255},{51,254,128,132},{0,0,0,0},{255,255,255,255}}};
    const WebpReader reader;
    CHECK(reader.read(lossless) == expected);

    eld::test::TemporaryDirectory scratch;
    const auto path = scratch.path() / "tiny.webp";
    CHECK_THROWS_AS(reader.read(path), WebpReadError);
    {
        std::ofstream output(path,std::ios::binary);
        REQUIRE(output.write(reinterpret_cast<const char*>(lossless.data()),lossless.size()));
    }
    CHECK(reader.read(path) == expected);

    const Bytes lossyWhite{
        0x52,0x49,0x46,0x46,0x24,0x00,0x00,0x00,0x57,0x45,0x42,0x50,0x56,0x50,0x38,0x20,
        0x18,0x00,0x00,0x00,0x30,0x01,0x00,0x9d,0x01,0x2a,0x01,0x00,0x01,0x00,0x02,0x00,
        0x34,0x25,0xa4,0x00,0x03,0x70,0x00,0xfe,0xfb,0x94,0x00,0x00
    };
    CHECK(reader.read(lossyWhite) == RgbaImage{1,1,{{255,255,255,255}}});
}

TEST_CASE("WebP rejects oversized images, animation and malformed containers",
          "[forge][asset-actions][staged-input][webp]") {
    using enum WebpReadErrorKind;
    const WebpReader reader;
    for (std::size_t count = 0; count < lossless.size(); ++count) {
        CHECK_THROWS_AS(reader.read(std::span(lossless).first(count)), WebpReadError);
    }
    auto bytes = lossless;
    bytes[8] = 'X';
    expectError(bytes, Signature);
    bytes = lossless;
    bytes.push_back(0);
    expectError(bytes, Data);
    bytes[4]++;
    expectError(bytes, Data);
    bytes = lossless;
    bytes.back() = 42;
    expectError(bytes, Data);
    bytes = lossless;
    bytes[19] = 0xff;
    expectError(bytes, Data);
    bytes = lossless;
    bytes[20] = 0;
    expectError(bytes, Data);

    // Preserve a plausible header but remove the bulk of the pixel stream.
    bytes = lossless;
    bytes.resize(30);
    bytes[4] = 22;
    bytes[16] = 10;
    expectError(bytes, Data);

    // VP8L encodes both dimensions minus one in the low 28 bits.
    bytes = lossless;
    bytes[21] = bytes[22] = bytes[23] = 0xff;
    bytes[24] = 0x0f;
    expectError(bytes, Dimensions);

    bytes = lossless;
    bytes.insert(bytes.end(),lossless.begin() + 12,lossless.end());
    bytes[4] = static_cast<std::uint8_t>(bytes.size() - 8);
    expectError(bytes, Data);

    bytes = lossless;
    bytes.insert(bytes.begin() + 12,{'V','P','8','X',10,0,0,0, 0x10,0,0,0, 1,0,0, 1,0,0});
    bytes[4] += 18;
    CHECK(reader.read(bytes) == reader.read(lossless));
    bytes[20] |= 2;
    expectError(bytes, Animation);
    bytes[12] = 'A';
    bytes[13] = 'N';
    bytes[14] = 'M';
    bytes[15] = 'F';
    expectError(bytes, Animation);
}

}
