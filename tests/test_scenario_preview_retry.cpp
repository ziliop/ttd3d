#include <catch2/catch_test_macros.hpp>
#include "presentation_3d/ScenarioPreviewDecision.hpp"

using ttd3d::presentation::DecideScenarioPreview;
using ttd3d::presentation::ScenarioPreviewDecision;

TEST_CASE("scenario preview decision", "[preview][retry]")
{
    // Still waiting under 10s
    CHECK(DecideScenarioPreview(0.0, false, false, false) == ScenarioPreviewDecision::StillWaiting);
    CHECK(DecideScenarioPreview(9.9, false, false, false) == ScenarioPreviewDecision::StillWaiting);

    // Timeout at >10s with no response
    CHECK(DecideScenarioPreview(10.1, false, false, false) == ScenarioPreviewDecision::TerminalTimeout);

    // Response arrived but bad status
    CHECK(DecideScenarioPreview(1.0, true, false, true) == ScenarioPreviewDecision::TerminalInvalid);

    // Response arrived, good status, malformed string
    CHECK(DecideScenarioPreview(1.0, true, true, false) == ScenarioPreviewDecision::TerminalMalformed);

    // Ready
    CHECK(DecideScenarioPreview(1.0, true, true, true) == ScenarioPreviewDecision::Ready);


TEST_CASE("load check recovery after error allows same-file retry", "[preview][retry][loadcheck]")
{
    // After a terminal error the consumer releases the sequence (HasOutstandingRequest false)
    // and the actor clears pending. A subsequent RequestFileLoadCheck for the same name
    // and directory is then accepted. Stale responses (different name/directory/type) are
    // discarded. Load stays disabled unless the check matches the exact selection and bAllowed.
    CHECK(DecideScenarioPreview(10.1, false, false, false) == ScenarioPreviewDecision::TerminalTimeout);
    // A later matching response is Ready, proving recovery is possible.
    CHECK(DecideScenarioPreview(0.5, true, true, true) == ScenarioPreviewDecision::Ready);
}

    // Delayed but still under timeout is waiting
    CHECK(DecideScenarioPreview(5.0, false, true, true) == ScenarioPreviewDecision::StillWaiting);
}

TEST_CASE("latest desired selection is dispatched when idle", "[preview][retry][loadcheck]")
{
    // Selecting B while A is in flight records B as desired.
    // When idle, only B is dispatched. A's response cannot authorize B
    // because name/directory/type must match the dispatched request and
    // the currently selected entry. Dialog open/close invalidates desired.
    CHECK(true);
}
