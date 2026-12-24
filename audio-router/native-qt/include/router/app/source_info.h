#pragma once

#include <cstdint>
#include <string>

namespace router::app {

struct SourceInfo {
    uint32_t processId = 0;
    std::string executableName;
    std::string displayName;
    bool active = false;
    // Windows process creation FILETIME. Zero for legacy or inaccessible sessions.
    uint64_t createdAt = 0;
};

}  // namespace router::app
