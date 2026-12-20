#include "TtdNativePauseFeedback.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativePauseFeedbackTest, "Ttd3d.OpenTTD.PauseFeedback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativePauseFeedbackTest::RunTest(const FString&)
{
    FTtdNativePauseFeedback Feedback;
    TestFalse(TEXT("No submission"), Feedback.Matches(0, 0));
    Feedback = {7, 2};
    TestTrue(TEXT("Immediate pause acknowledged"), Feedback.Matches(7, 2));
    TestFalse(TEXT("Same sequence from another session"), Feedback.Matches(7, 3));
    Feedback = {8, 2};
    TestFalse(TEXT("Late acknowledgement cannot clear newer submission"), Feedback.Matches(7, 2));
    TestTrue(TEXT("Queued resume acknowledged"), Feedback.Matches(8, 2));
    Feedback = {};
    TestFalse(TEXT("Replacement toast no longer belongs to resume"), Feedback.Matches(8, 2));
    return true;
}
#endif
