#pragma once

#include <string>
#include <nlohmann/json_fwd.hpp>

namespace eld::forge { struct CaptureScene; class ModelSession; }

namespace eld::assets::animation { struct FrameSet; }
namespace eld::assets::model { struct Model; }
namespace eld::cache { class Cache; }
namespace eld::sequence { struct SequenceDefinition; }
namespace eld::graphics { struct Animation; }

namespace eld::forge::live {

// References stay under the workspace lock. A sequence may override a subset
// of its project frames with the immutable data of a draft.
struct AnimationSource {
    const cache::Cache& cache;
    const sequence::SequenceDefinition* sequence;
    const assets::animation::FrameSet* draft;
};

// Compile only on explicit request. Ordinals are provisional until a frame set is committed.
nlohmann::json inspectClip(const ModelSession& model, const nlohmann::json& arguments);
nlohmann::json sampleAnimation(const graphics::Animation& animation, const assets::model::Model* model,
                               const nlohmann::json& arguments);
nlohmann::json inspectAnimation(const AnimationSource& source, const nlohmann::json& arguments);
CaptureScene captureAnimation(const AnimationSource& source, const nlohmann::json& arguments,
                              const std::string& revision);

}
