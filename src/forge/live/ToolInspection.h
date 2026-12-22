#pragma once

#include <nlohmann/json_fwd.hpp>

namespace eld::forge {

class ImageSession;
struct ModelDraft;

namespace live {

// Read from the editable document. No cache allocation, draft selection or history mutation.
nlohmann::json inspectGeometry(const ModelDraft& draft, const nlohmann::json& arguments);
nlohmann::json inspectPixels(const ImageSession& session, const nlohmann::json& arguments);
nlohmann::json inspectPalette(const ImageSession& session, const nlohmann::json& arguments);

}
}
