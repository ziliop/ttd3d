#pragma once

#include <cstdint>
#include <utility>

namespace ttd3d::presentation {

template <typename String>
struct FileCheckSelection {
    String name{};
    String directory{};
    std::uint8_t type = 255;
    std::int32_t index = -1;
    bool valid = false;
};

template <typename String>
struct FileLoadCheckPolicy {
    using Selection = FileCheckSelection<String>;
    Selection desired{};
    Selection dispatched{};

    void Select(const String& name, const String& directory, std::uint8_t type, std::int32_t index) {
        desired = Selection{name, directory, type, index, true};
    }
    bool ShouldDispatch(bool idle) const { return desired.valid && idle; }
    void DispatchSucceeded() { dispatched = std::move(desired); desired = {}; }
    void DispatchFailed() { desired = {}; dispatched = {}; }
    void Invalidate() { desired = {}; dispatched = {}; }
    // Drain old responses even after invalidation, but do not display them.
    bool ShouldDisplayResponse(const String& name, const String& directory, std::uint8_t type) const {
        return dispatched.valid && !desired.valid && dispatched.name == name &&
            dispatched.directory == directory && dispatched.type == type;
    }
    bool ShouldDisplayFailure() const { return dispatched.valid && !desired.valid; }
    void Finish() { dispatched = {}; }
};

} // namespace ttd3d::presentation
