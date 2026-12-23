#pragma once

#include <string>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace eld::forge {

class CommandCatalogue {
public:
    nlohmann::json document() const;
    std::string json() const;

    // The reader uses the catalogue's command property lists before decoding values.
    static void validateProperties(std::string_view family, std::string_view name, const nlohmann::json& command);
};

}
