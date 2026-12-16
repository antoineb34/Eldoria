#pragma once

#include <filesystem>
#include <string>

namespace eld::forge {

struct LiveServiceOptions {
    std::filesystem::path cache;
    std::filesystem::path state;
    std::filesystem::path socket;
    std::string worldBuilder;
    std::filesystem::path project;
};

// Run the local authoring service. Call on the thread that owns the capture contexts.
void serveLiveForge(const LiveServiceOptions& options);

}
