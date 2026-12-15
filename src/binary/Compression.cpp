#include "Compression.h"

#include <array>
#include <memory>
#include <stdexcept>
#include <string>

#include <bzlib.h>
#include <zlib.h>

namespace eld::binary {

namespace {

constexpr std::size_t CompressionBufferSize = 4096;
constexpr std::array<std::uint8_t, CompressionHeaderSize> LegacyBzip2Header{
    'B', 'Z', 'h', '1'
};

bool hasGzipHeader(
    std::span<const std::uint8_t> bytes
) {
    return
        bytes.size() >= 2 &&
        bytes[0] == 0x1F &&
        bytes[1] == 0x8B;
}

bool hasBzip2Header(
    std::span<const std::uint8_t> bytes
) {
    return
        bytes.size() >= CompressionHeaderSize &&
        bytes[0] == 'B' &&
        bytes[1] == 'Z' &&
        bytes[2] == 'h' &&
        bytes[3] >= '1' &&
        bytes[3] <= '9';
}

void appendDecodedBytes(
    std::vector<std::uint8_t>& output,
    std::span<const std::uint8_t> bytes,
    std::size_t outputLimit
) {
    if (bytes.size() > outputLimit - output.size()) {
        throw std::length_error(
            "Compressed stream expands beyond its output limit of " + std::to_string(outputLimit)
        );
    }

    output.insert(output.end(), bytes.begin(), bytes.end());
}

void validateTrailingData(
    TrailingDataPolicy policy,
    bool hasTrailingData
) {
    if (policy == TrailingDataPolicy::Reject && hasTrailingData) {
        throw std::length_error("Compressed input has bytes after the end of its stream");
    }
}

std::vector<std::uint8_t> compressGzip(
    std::span<const std::uint8_t> bytes
) {
    if (bytes.size() > std::numeric_limits<uInt>::max()) {
        throw std::runtime_error("Gzip input is too large");
    }

    z_stream stream{};
    if (deflateInit2(
        &stream,
        Z_DEFAULT_COMPRESSION,
        Z_DEFLATED,
        16 + MAX_WBITS,
        8,
        Z_DEFAULT_STRATEGY
    ) != Z_OK) {
        throw std::runtime_error("Failed to initialize Gzip compression");
    }
    const std::unique_ptr<z_stream, decltype(&deflateEnd)> cleanup(&stream, &deflateEnd);

    stream.next_in = const_cast<Bytef*>(bytes.data());
    stream.avail_in = static_cast<uInt>(bytes.size());
    std::vector<std::uint8_t> output;
    std::array<std::uint8_t, CompressionBufferSize> buffer;

    for (;;) {
        stream.next_out = buffer.data();
        stream.avail_out = static_cast<uInt>(buffer.size());

        const int result = deflate(&stream, Z_FINISH);
        if (result != Z_OK && result != Z_STREAM_END) {
            throw std::runtime_error("Gzip compression failed");
        }

        const auto written = buffer.size() - stream.avail_out;
        output.insert(output.end(), buffer.data(), buffer.data() + written);
        if (result == Z_STREAM_END) {
            return output;
        }
    }
}

std::vector<std::uint8_t> decompressGzip(
    std::span<const std::uint8_t> bytes,
    std::size_t outputLimit,
    TrailingDataPolicy trailingData
) {
    if (bytes.empty() || bytes.size() > std::numeric_limits<uInt>::max()) {
        throw std::runtime_error("Invalid Gzip input size");
    }

    z_stream stream{};
    if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) {
        throw std::runtime_error("Failed to initialize Gzip decompression");
    }
    const std::unique_ptr<z_stream, decltype(&inflateEnd)> cleanup(&stream, &inflateEnd);

    stream.next_in = const_cast<Bytef*>(bytes.data());
    stream.avail_in = static_cast<uInt>(bytes.size());
    std::vector<std::uint8_t> output;
    std::array<std::uint8_t, CompressionBufferSize> buffer;

    for (;;) {
        const auto available = stream.avail_in;
        stream.next_out = buffer.data();
        stream.avail_out = static_cast<uInt>(buffer.size());

        const int result = inflate(&stream, Z_NO_FLUSH);
        if (result != Z_OK && result != Z_STREAM_END) {
            throw std::runtime_error("Invalid or truncated Gzip stream");
        }

        const auto written = buffer.size() - stream.avail_out;
        appendDecodedBytes(output, std::span(buffer).first(written), outputLimit);
        if (result == Z_STREAM_END) {
            // Native Gzip cache files can carry a version trailer after the member.
            validateTrailingData(trailingData, stream.avail_in != 0);
            return output;
        }

        if (stream.avail_in == available && written == 0) {
            throw std::runtime_error("Gzip decompression made no progress");
        }
    }
}

std::vector<std::uint8_t> compressBzip2(
    std::span<const std::uint8_t> bytes
) {
    constexpr std::size_t maximumSize = std::numeric_limits<unsigned int>::max();
    if (bytes.size() > maximumSize) {
        throw std::runtime_error("Bzip2 input is too large");
    }

    const auto overhead = bytes.size() / 100 + 601;
    if (overhead > maximumSize - bytes.size()) {
        throw std::runtime_error("Bzip2 output would be too large");
    }

    auto outputSize = static_cast<unsigned int>(bytes.size() + overhead);
    std::vector<std::uint8_t> output(outputSize);
    char emptyInput = 0;
    auto* input = bytes.empty()
        ? &emptyInput
        : const_cast<char*>(reinterpret_cast<const char*>(bytes.data()));

    const int result = BZ2_bzBuffToBuffCompress(
        reinterpret_cast<char*>(output.data()),
        &outputSize,
        input,
        static_cast<unsigned int>(bytes.size()),
        1,
        0,
        30
    );

    if (result != BZ_OK) {
        throw std::runtime_error("Bzip2 compression failed");
    }

    output.resize(outputSize);
    return output;
}

std::vector<std::uint8_t> decompressBzip2(
    std::span<const std::uint8_t> bytes,
    std::size_t outputLimit,
    TrailingDataPolicy trailingData
) {
    if (bytes.empty() || bytes.size() > std::numeric_limits<unsigned int>::max()) {
        throw std::runtime_error("Invalid Bzip2 input size");
    }

    bz_stream stream{};
    if (BZ2_bzDecompressInit(&stream, 0, 0) != BZ_OK) {
        throw std::runtime_error("Failed to initialize Bzip2 decompression");
    }
    const std::unique_ptr<bz_stream, decltype(&BZ2_bzDecompressEnd)> cleanup(
        &stream,
        &BZ2_bzDecompressEnd
    );

    // Legacy archives omit the BZh1 header. Feed it and the body separately.
    if (!hasBzip2Header(bytes)) {
        stream.next_in = const_cast<char*>(reinterpret_cast<const char*>(LegacyBzip2Header.data()));
        stream.avail_in = static_cast<unsigned int>(LegacyBzip2Header.size());
    }

    std::vector<std::uint8_t> output;
    std::array<std::uint8_t, CompressionBufferSize> buffer;
    for (;;) {
        if (stream.avail_in == 0 && !bytes.empty()) {
            stream.next_in = const_cast<char*>(reinterpret_cast<const char*>(bytes.data()));
            stream.avail_in = static_cast<unsigned int>(bytes.size());
            bytes = {};
        }

        const auto available = stream.avail_in;
        stream.next_out = reinterpret_cast<char*>(buffer.data());
        stream.avail_out = static_cast<unsigned int>(buffer.size());

        const int result = BZ2_bzDecompress(&stream);
        if (result != BZ_OK && result != BZ_STREAM_END) {
            throw std::runtime_error("Invalid Bzip2 stream");
        }

        const auto written = buffer.size() - stream.avail_out;
        appendDecodedBytes(output, std::span(buffer).first(written), outputLimit);
        if (result == BZ_STREAM_END) {
            validateTrailingData(trailingData, stream.avail_in != 0 || !bytes.empty());
            return output;
        }

        if (stream.avail_in == available && written == 0) {
            throw std::runtime_error("Invalid or truncated Bzip2 stream: decompression made no progress");
        }
    }
}

}

CompressionType getCompressionType(
    std::span<const std::uint8_t> bytes
) {
    if (hasGzipHeader(bytes)) {
        return CompressionType::Gzip;
    }

    if (hasBzip2Header(bytes)) {
        return CompressionType::Bzip2;
    }

    return CompressionType::None;
}

std::vector<std::uint8_t> compress(
    std::span<const std::uint8_t> bytes,
    CompressionType type
) {
    switch (type) {
        case CompressionType::None:
            return {bytes.begin(), bytes.end()};

        case CompressionType::Gzip:
            return compressGzip(bytes);

        case CompressionType::Bzip2:
            return compressBzip2(bytes);
    }

    throw std::invalid_argument("Unsupported compression type");
}

std::vector<std::uint8_t> decompress(
    std::span<const std::uint8_t> bytes,
    CompressionType type,
    std::size_t outputLimit,
    TrailingDataPolicy trailingData
) {
    switch (type) {
        case CompressionType::None:
            if (bytes.size() > outputLimit) {
                throw std::length_error("Uncompressed data exceeds the output limit");
            }
            return {bytes.begin(), bytes.end()};

        case CompressionType::Gzip:
            return decompressGzip(bytes, outputLimit, trailingData);

        case CompressionType::Bzip2:
            return decompressBzip2(bytes, outputLimit, trailingData);
    }

    throw std::invalid_argument("Unsupported compression type");
}

}
