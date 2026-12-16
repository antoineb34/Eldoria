#pragma once

#include <optional>
#include <vector>

#include "archive/Archive.h"
#include "cache/Store.h"
#include "image/IndexedImage.h"

namespace eld::assets::image {

inline constexpr auto IndexedImageIndex = "index.dat";

struct IndexedImageArchiveEdit {
    std::uint16_t memberId;
    std::vector<std::uint8_t> bytes;
};

IndexedImage readIndexedImage(const archive::Archive& source, const archive::ArchiveFile& member);

IndexedImageArchiveEdit prepareIndexedImage(const archive::Archive& source, const IndexedImage& image,
                                            std::optional<std::uint16_t> replaceId,
                                            std::uint32_t nameHash, bool compressNewMember);

archive::Archive publishIndexedImage(cache::Store& config, const cache::File& original,
                                     IndexedImageArchiveEdit edit, const IndexedImage& expected);

}
