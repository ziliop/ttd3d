#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS && WITH_ACCESSIBILITY && UE_WINDOWS_USING_UIA

#include "TtdStableAccessibility.h"
#include "Async/Async.h"
#include "Widgets/Accessibility/SlateAccessibleMessageHandler.h"
#include "GenericPlatform/GenericWindow.h"
#include "HAL/Event.h"
#include "Widgets/Accessibility/SlateCoreAccessibleWidgets.h"
#include "Widgets/SWidget.h"

namespace
{
// Use the actual Slate task queue, but never tick or clear the editor widget cache.
class FTtdFakeSlateHandler final : public FSlateAccessibleMessageHandler
{
public:
    const TSharedRef<IAccessibleWidget> Widget = MakeShared<FSlateAccessibleWidget>(TWeakPtr<SWidget>());
    FEventRef Queued;
    int32 Activations = 0;
    int32 Deactivations = 0;
    bool bOnlyGameThread = true;
    FString LastAnnouncement;

    virtual void OnActivate() override
    {
        ++Activations;
        bOnlyGameThread &= IsInGameThread();
    }

    virtual void OnDeactivate() override
    {
        ++Deactivations;
        bOnlyGameThread &= IsInGameThread();
    }

    virtual TSharedPtr<IAccessibleWidget> GetAccessibleWindow(const TSharedRef<FGenericWindow>&) const override
    {
        return Widget;
    }

    virtual AccessibleWidgetId GetAccessibleWindowId(const TSharedRef<FGenericWindow>&) const override
    {
        return Widget->GetId();
    }

    virtual TSharedPtr<IAccessibleWidget> GetAccessibleWidgetFromId(AccessibleWidgetId Id) const override
    {
        return Id == Widget->GetId() ? TSharedPtr<IAccessibleWidget>(Widget) : nullptr;
    }

    virtual void MakeAccessibleAnnouncement(const FString& Announcement) override
    {
        LastAnnouncement = Announcement;
    }

    virtual void RunInThread(const TFunction<void()>& Function, bool bWaitForCompletion, ENamedThreads::Type Thread) override
    {
        FSlateAccessibleMessageHandler::RunInThread(Function, bWaitForCompletion, Thread);
        if (!IsInGameThread())
        {
            Queued->Trigger();
        }
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdStableAccessibilityTest,
    "Ttd3d.Accessibility.StableProviderLifetime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdStableAccessibilityTest::RunTest(const FString& Parameters)
{
    const TSharedRef<FTtdFakeSlateHandler> Slate = MakeShared<FTtdFakeSlateHandler>();
    const TSharedRef<FGenericAccessibleUser> User = MakeShared<FGenericAccessibleUser>(0);
    Slate->GetAccessibleUserRegistry().RegisterUser(User);
    User->SetFocusedAccessibleWidget(Slate->Widget);
    const TSharedRef<FTtdStableAccessibility> Handler = MakeShared<FTtdStableAccessibility>(
        Slate, [Slate]() { Slate->ProcessAccessibleTasks(); });
    Handler->GetAccessibleUserRegistry().RegisterUser(MakeShared<FGenericAccessibleUser>(0));
    int32 FocusEvents = 0;
    Handler->SetAccessibleEventDelegate(FGenericAccessibleMessageHandler::FAccessibleEvent::CreateLambda(
        [&FocusEvents, Slate](const FAccessibleEventArgs& Args)
        {
            if (Args.Widget == Slate->Widget && Args.Event == EAccessibleEvent::FocusChange && Args.UserIndex == 0)
            {
                ++FocusEvents;
            }
        }));

    FTtdStableAccessibility::Start(Handler);
    if (!TestTrue(TEXT("Project Accessibility.Enable is on"), Slate->IsActive()))
    {
        Handler->Shutdown();
        return false;
    }
    const FAccessibleEventArgs Focus(Slate->Widget, EAccessibleEvent::FocusChange, false, true, 0);
    Slate->RaiseEvent(Focus);
    TestEqual(TEXT("No unsolicited event before first provider"), FocusEvents, 0);

    const auto ProviderTransition = [Handler](bool bActive)
    {
        return Async(EAsyncExecution::Thread, [Handler, bActive]()
        {
            Handler->SetActive(bActive);
            return !IsInGameThread();
        }).Get();
    };
    TestTrue(TEXT("First provider arrives off thread"), ProviderTransition(true));
    const TSharedRef<FGenericWindow> Window = MakeShared<FGenericWindow>();
    TestTrue(TEXT("Window lookup forwarded"), Handler->GetAccessibleWindow(Window) == Slate->Widget);
    TestEqual(TEXT("Window id forwarded"), Handler->GetAccessibleWindowId(Window), Slate->Widget->GetId());
    TestTrue(TEXT("Widget lookup forwarded"), Handler->GetAccessibleWidgetFromId(Slate->Widget->GetId()) == Slate->Widget);
    Handler->MakeAccessibleAnnouncement(TEXT("Ready"));
    TestEqual(TEXT("Announcement forwarded"), Slate->LastAnnouncement, FString(TEXT("Ready")));
    Slate->RaiseEvent(Focus);
    TestEqual(TEXT("Single focus event delivered"), FocusEvents, 1);

    TestTrue(TEXT("Final provider releases off thread"), ProviderTransition(false));
    TestTrue(TEXT("Traversal retains the real handler"), Slate->IsActive());
    TestEqual(TEXT("Detach did not clear the cache"), Slate->Deactivations, 0);
    Slate->RaiseEvent(Focus);
    TestEqual(TEXT("No events to detached client"), FocusEvents, 1);
    Handler->SetActive(true);
    Slate->RaiseEvent(Focus);
    TestEqual(TEXT("Reattach preserves event routing"), FocusEvents, 2);
    TestEqual(TEXT("No extra activation on reattach"), Slate->Activations, 1);
    TestTrue(TEXT("Original keyboard user retained"), Handler->GetAccessibleUserRegistry().GetUser(0) == User);
    TestTrue(TEXT("Focus retained"), User->GetFocusedAccessibleWidget() == Slate->Widget);

    bool bInline = false;
    Handler->RunInThread([&bInline]() { bInline = IsInGameThread(); });
    TestTrue(TEXT("Game thread dispatch remains synchronous"), bInline);

    const TSharedRef<std::atomic_bool> bAsyncRan = MakeShared<std::atomic_bool>(false);
    TFuture<void> Posted = Async(EAsyncExecution::Thread, [Handler, bAsyncRan]()
    {
        Handler->RunInThread([bAsyncRan]() { bAsyncRan->store(IsInGameThread()); }, false);
    });
    TestTrue(TEXT("Posting worker returns before drain"), Posted.WaitFor(FTimespan::FromSeconds(3)));
    TestTrue(TEXT("Nonblocking worker task queued"), Slate->Queued->Wait(3000));
    TestFalse(TEXT("Worker cannot touch Slate directly"), bAsyncRan->load());
    Slate->ProcessAccessibleTasks();
    TestTrue(TEXT("Regular Slate drain runs queued work"), bAsyncRan->load());

    const TSharedRef<std::atomic_bool> bExecuted = MakeShared<std::atomic_bool>(false);
    TFuture<void> Query = Async(EAsyncExecution::Thread, [Handler, bExecuted]()
    {
        Handler->RunInThread([bExecuted]() { bExecuted->store(IsInGameThread()); });
    });
    TestTrue(TEXT("Blocking request queued before close"), Slate->Queued->Wait(3000));
    TestFalse(TEXT("Worker waits for Slate"), Query.IsReady());
    Handler->Shutdown();
    Handler->Shutdown();
    TestTrue(TEXT("Shutdown releases blocked worker"), Query.WaitFor(FTimespan::FromSeconds(3)));
    TestTrue(TEXT("Pending request executes on game thread"), bExecuted->load());
    TestTrue(TEXT("Last detach after shutdown is harmless"), ProviderTransition(false));
    TestEqual(TEXT("Exactly one real teardown"), Slate->Deactivations, 1);
    TestTrue(TEXT("Slate activation and teardown only on game thread"), Slate->bOnlyGameThread);
    Slate->RaiseEvent(Focus);
    TestEqual(TEXT("No retained event sink"), FocusEvents, 2);
    TestFalse(TEXT("No window lookup after shutdown"), Handler->GetAccessibleWindow(Window).IsValid());
    return true;
}

#endif
