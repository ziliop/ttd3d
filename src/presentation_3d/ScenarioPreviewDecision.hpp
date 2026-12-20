#pragma once

#include <cstdint>

namespace ttd3d::presentation {

enum class ScenarioPreviewDecision : uint8_t {
    StillWaiting = 0,
    TerminalTimeout = 1,
    TerminalInvalid = 2,
    TerminalMalformed = 3,
    Ready = 4,
};

/** Pure decision for the dedicated scenario-preview consumer.
 *  elapsed_seconds is time since the request was issued.
 *  response_matches is true when response_sequence == outstanding.
 *  status_ok is true when status == ScenarioPreviewReady.
 *  string_ok is true when the error string is NUL-terminated.
 */
inline ScenarioPreviewDecision DecideScenarioPreview(
    double elapsed_seconds, bool response_matches, bool status_ok, bool string_ok) noexcept
{
    if (!response_matches) {
        return elapsed_seconds > 10.0
            ? ScenarioPreviewDecision::TerminalTimeout
            : ScenarioPreviewDecision::StillWaiting;
    }
    if (!status_ok) return ScenarioPreviewDecision::TerminalInvalid;
    if (!string_ok) return ScenarioPreviewDecision::TerminalMalformed;
    return ScenarioPreviewDecision::Ready;
}

} // namespace ttd3d::presentation
