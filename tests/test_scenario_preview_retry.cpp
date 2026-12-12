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

    // Delayed but still under timeout is waiting
    CHECK(DecideScenarioPreview(5.0, false, true, true) == ScenarioPreviewDecision::StillWaiting);
}
