#include "explorer/raw/BinarySelection.h"
#include "explorer/raw/BinaryExport.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>
#include <cstdlib>

using namespace eld::elforge;

static void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

template<class Function>
static void requireThrows(Function function) {
    try {
        function();
    } catch (const std::exception&) {
        return;
    }

    throw std::runtime_error("Expected an exception");
}

static void testSelection() {
    BinarySelection selection;

    auto range = [&](std::size_t first, std::size_t last) {
        require(
            selection.first == first &&
            selection.last == last,
            "Incorrect selected range");
    };

    range(0, 0);

    // Single byte.
    selection.click(5, false, 16);
    range(5, 6);

    // Extend forward.
    selection.click(12, true, 16);
    range(5, 13);

    // Shrink toward the original anchor.
    selection.click(8, true, 16);
    range(5, 9);

    // Cross the original anchor.
    selection.click(2, true, 16);
    range(2, 6);

    // Return across the anchor.
    selection.click(9, true, 16);
    range(5, 10);

    // New ordinary click establishes a new anchor.
    selection.click(15, false, 16);
    range(15, 16);

    selection.click(0, true, 16);
    range(0, 16);

    // Section and manual range selection.
    selection.set(3, 7, 16);
    range(3, 7);

    selection.click(1, true, 16);
    range(1, 4);

    // Reset between assets.
    selection.reset();
    range(0, 0);

    selection.click(8, true, 16);
    range(8, 9);

    // Empty payload and invalid positions.
    selection.set(0, 0, 0);
    range(0, 0);

    requireThrows([&] {
        selection.click(0, false, 0);
    });

    requireThrows([&] {
        selection.click(16, false, 16);
    });

    requireThrows([&] {
        selection.set(7, 3, 16);
    });

    requireThrows([&] {
        selection.set(0, 17, 16);
    });

    range(0, 0);

    std::cout << "Binary selection: PASS\n";
}

struct TemporaryDirectory {
    std::filesystem::path path;

    TemporaryDirectory() {
        auto pattern = (
            std::filesystem::temp_directory_path() /
            "eldoria-binary-tests-XXXXXX"
        ).string();

        const auto result = ::mkdtemp(pattern.data());

        if (!result)
            throw std::runtime_error(
                "Cannot create temporary directory");

        path = result;
    }

    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

static std::vector<std::uint8_t> readBytes(
    const std::filesystem::path& path) {

    std::ifstream input(path, std::ios::binary);

    require(
        static_cast<bool>(input),
        "Cannot read exported file");

    return {
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()
    };
}

static void testExport() {
    TemporaryDirectory directory;

    const std::array<std::uint8_t, 8> bytes{
        0x00, 0xFF, 0x41, 0x42,
        0x80, 0x0A, 0x0D, 0x00
    };

    const auto view =
        std::span<const std::uint8_t>(bytes);

    const auto output = directory.path / "range.bin";

    writeNewBinaryFile(output, view.subspan(1, 5));

    const std::vector<std::uint8_t> expected{
        0xFF, 0x41, 0x42, 0x80, 0x0A
    };

    require(
        readBytes(output) == expected,
        "Export changed selected bytes");

    // Existing files must remain untouched.
    requireThrows([&] {
        writeNewBinaryFile(output, view);
    });

    require(
        readBytes(output) == expected,
        "Existing export was overwritten");

    // Empty ranges are valid.
    const auto empty = directory.path / "empty.bin";

    writeNewBinaryFile(empty, view.first(0));

    require(
        readBytes(empty).empty(),
        "Empty export contains data");

    // Complete payload.
    const auto full = directory.path / "full.bin";

    writeNewBinaryFile(full, view);

    require(
        readBytes(full) ==
            std::vector<std::uint8_t>(
                bytes.begin(), bytes.end()),
        "Complete export differs from source");

    // Invalid destination.
    requireThrows([&] {
        writeNewBinaryFile({}, view);
    });

    requireThrows([&] {
        writeNewBinaryFile(
            directory.path / "missing" / "file.bin",
            view);
    });

    // Existing symbolic links must not be followed.
    const auto link = directory.path / "link.bin";

    std::filesystem::create_symlink(output, link);

    requireThrows([&] {
        writeNewBinaryFile(link, view);
    });

    require(
        readBytes(output) == expected,
        "Export followed an existing symbolic link");

    std::cout << "Binary export: PASS\n";
}

int main() {
    try {
        testSelection();
        testExport();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
