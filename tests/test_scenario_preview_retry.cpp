#include <catch2/catch_test_macros.hpp>
#include "presentation_3d/FileLoadCheckPolicy.hpp"
#include "presentation_3d/ScenarioPreviewDecision.hpp"

using ttd3d::presentation::FileCheckSelection;
using ttd3d::presentation::RecordDesired;
using ttd3d::presentation::ShouldDispatch;
using ttd3d::presentation::OnDispatchFailed;
using ttd3d::presentation::ResponseAuthorizes;
using ttd3d::presentation::DecideScenarioPreview;
using ttd3d::presentation::ScenarioPreviewDecision;

TEST_CASE("scenario preview decision", "[preview][retry]")
{
    CHECK(DecideScenarioPreview(0.0, false, false, false) == ScenarioPreviewDecision::StillWaiting);
    CHECK(DecideScenarioPreview(9.9, false, false, false) == ScenarioPreviewDecision::StillWaiting);
    CHECK(DecideScenarioPreview(10.1, false, false, false) == ScenarioPreviewDecision::TerminalTimeout);
    CHECK(DecideScenarioPreview(1.0, true, false, true) == ScenarioPreviewDecision::TerminalInvalid);
    CHECK(DecideScenarioPreview(1.0, true, true, false) == ScenarioPreviewDecision::TerminalMalformed);
    CHECK(DecideScenarioPreview(1.0, true, true, true) == ScenarioPreviewDecision::Ready);
}

TEST_CASE("file check latest desired policy", "[preview][retry][loadcheck]")
{
    FileCheckSelection none;
    // A then B while busy: B replaces A as desired
    auto a = RecordDesired(none, "a.scn", "scenarios", 1, 0);
    CHECK(a.valid);
    CHECK(a.name == "a.scn");
    auto b = RecordDesired(a, "b.scn", "scenarios", 1, 1);
    CHECK(b.valid);
    CHECK(b.name == "b.scn");
    CHECK(b.index == 1);
    // Not idle: do not dispatch
    CHECK_FALSE(ShouldDispatch(b, false));
    // Idle: dispatch B (not A)
    CHECK(ShouldDispatch(b, true));

    // Unrelated busy: desired stays, not dispatched
    CHECK(b.valid);
    CHECK_FALSE(ShouldDispatch(b, false));

    // Stale A does not authorize B
    FileCheckSelection dispatched_a{"a.scn", "scenarios", 1, 0, true};
    CHECK_FALSE(ResponseAuthorizes(dispatched_a, "b.scn", "scenarios", 1));
    CHECK(ResponseAuthorizes(dispatched_a, "a.scn", "scenarios", 1));

    // Close before idle: invalidate clears desired
    FileCheckSelection closed{};
    CHECK_FALSE(closed.valid);
    CHECK_FALSE(ShouldDispatch(closed, true));

    // Rejection then retry: failure clears desired; fresh user selection works
    auto failed = OnDispatchFailed(b);
    CHECK_FALSE(failed.valid);
    CHECK_FALSE(ShouldDispatch(failed, true));
    auto retry = RecordDesired(failed, "b.scn", "scenarios", 1, 1);
    CHECK(retry.valid);
    CHECK(ShouldDispatch(retry, true));
}
