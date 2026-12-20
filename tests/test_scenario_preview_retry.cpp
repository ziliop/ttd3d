#include <catch2/catch_test_macros.hpp>
#include "presentation_3d/FileLoadCheckPolicy.hpp"
#include "presentation_3d/ScenarioPreviewDecision.hpp"

#include <string>

using ttd3d::presentation::FileLoadCheckPolicy;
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

TEST_CASE("file check selection lifecycle", "[preview][retry][loadcheck]")
{
    FileLoadCheckPolicy<std::string> policy;
    policy.Select("a.scn", "scenarios", 1, 0);
    CHECK(policy.ShouldDispatch(true));
    policy.DispatchSucceeded();
    policy.Select("b.scn", "scenarios", 1, 1);
    CHECK_FALSE(policy.ShouldDispatch(false));
    CHECK_FALSE(policy.ShouldDisplayResponse("a.scn", "scenarios", 1));
    CHECK_FALSE(policy.ShouldDisplayFailure());
    policy.Finish();
    CHECK(policy.ShouldDispatch(true));
    CHECK(policy.desired.index == 1);
    policy.DispatchSucceeded();
    CHECK_FALSE(policy.ShouldDisplayResponse("a.scn", "scenarios", 1));
    CHECK_FALSE(policy.ShouldDisplayResponse("b.scn", "other", 1));
    CHECK(policy.ShouldDisplayResponse("b.scn", "scenarios", 1));
    policy.Invalidate();
    CHECK_FALSE(policy.ShouldDisplayResponse("b.scn", "scenarios", 1));
    CHECK_FALSE(policy.ShouldDisplayFailure());
    CHECK_FALSE(policy.ShouldDispatch(true));
    policy.Select("b.scn", "scenarios", 1, 1);
    policy.DispatchFailed();
    CHECK_FALSE(policy.ShouldDispatch(true));
    policy.Select("b.scn", "scenarios", 1, 1);
    CHECK(policy.ShouldDispatch(true));
}
