#pragma once

#include <cstdint>
#include <string>

namespace ttd3d::presentation {

struct FileCheckSelection {
    std::string name;
    std::string directory;
    uint8_t type = 255;
    int32_t index = -1;
    bool valid = false;
};

/** Pure policy for the latest-desired file check.
 *  - record_desired always replaces the previous desired selection.
 *  - should_dispatch is true only when desired is valid and the client is idle.
 *  - on terminal RequestFileLoadCheck failure, desired must be cleared so
 *    the actor does not auto-retry; a fresh user selection is required.
 *  - a response authorizes a selection only when name/directory/type match
 *    the dispatched request.
 */
inline FileCheckSelection RecordDesired(const FileCheckSelection& /*prev*/,
    const std::string& name, const std::string& directory, uint8_t type, int32_t index)
{
    return FileCheckSelection{name, directory, type, index, true};
}

inline bool ShouldDispatch(const FileCheckSelection& desired, bool client_idle)
{
    return desired.valid && client_idle;
}

inline FileCheckSelection OnDispatchFailed(const FileCheckSelection& /*desired*/)
{
    return FileCheckSelection{}; // clear; user must retry
}

inline bool ResponseAuthorizes(const FileCheckSelection& dispatched,
    const std::string& response_name, const std::string& response_dir, uint8_t response_type)
{
    return dispatched.valid &&
        dispatched.name == response_name &&
        dispatched.directory == response_dir &&
        dispatched.type == response_type;
}

} // namespace ttd3d::presentation
