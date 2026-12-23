#pragma once

#include "command/CommandSequence.h"

namespace eld::cache { class Cache; }
namespace eld::forge {
class DefinitionSession;
class ImageSession;
class ModelSession;
namespace animation { class FrameSession; }
}

namespace eld::forge::live {

// Project reads materialize existing native IDs into one disposable Storage
// candidate. Never allocate IDs, advance a session or mutate its source.
void writeWorkingAsset(const cache::Cache& destination, const CommandTarget& target, const ModelSession& session);
void writeWorkingAsset(const cache::Cache& destination, const CommandTarget& target, const ImageSession& session);
void writeWorkingAsset(const cache::Cache& destination, const CommandTarget& target, const animation::FrameSession& session);
void writeWorkingAsset(const cache::Cache& destination, const CommandTarget& target, const DefinitionSession& session);

}
