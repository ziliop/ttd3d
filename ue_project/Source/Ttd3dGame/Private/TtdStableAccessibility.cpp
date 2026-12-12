#include "TtdStableAccessibility.h"

#if PLATFORM_WINDOWS && WITH_ACCESSIBILITY && UE_WINDOWS_USING_UIA

#include "HAL/Event.h"
#include "Misc/ScopeLock.h"

FTtdStableAccessibility::FTtdStableAccessibility(
    TSharedRef<FGenericAccessibleMessageHandler> InSlate, TFunction<void()> InDrainTasks)
    : Slate(MoveTemp(InSlate)), DrainTasks(MoveTemp(InDrainTasks))
{
    bApplicationIsAccessible = true;
}

void FTtdStableAccessibility::Start(const TSharedRef<FTtdStableAccessibility>& Handler)
{
    check(IsInGameThread());

    // Windows registers a fresh keyboard user when the platform handler changes.
    // Slate focus belongs to the original user objects. Keep their identities
    // on both sides, without replacing Slate's registry or losing focus.
    FGenericAccessibleUserRegistry& PlatformUsers = Handler->GetAccessibleUserRegistry();
    PlatformUsers.UnregisterAllUsers();
    for (const TSharedRef<FGenericAccessibleUser>& User : Handler->Slate->GetAccessibleUserRegistry().GetAllUsers())
    {
        PlatformUsers.RegisterUser(User);
    }

    // UIAManager owns the platform event sink. Leave only a weak forwarding
    // delegate on Slate, never a second raw binding to the Windows manager.
    Handler->Slate->SetAccessibleEventDelegate(FAccessibleEvent::CreateSP(Handler, &FTtdStableAccessibility::ForwardEvent));
    Handler->Slate->SetActive(true);
}

void FTtdStableAccessibility::ForwardEvent(const FAccessibleEventArgs& Args)
{
    if (!bClosing.load() && bAttached.load())
    {
        RaiseEvent(Args);
    }
}

TSharedPtr<IAccessibleWidget> FTtdStableAccessibility::GetAccessibleWindow(const TSharedRef<FGenericWindow>& Window) const
{
    return bClosing.load() ? nullptr : Slate->GetAccessibleWindow(Window);
}

AccessibleWidgetId FTtdStableAccessibility::GetAccessibleWindowId(const TSharedRef<FGenericWindow>& Window) const
{
    return bClosing.load() ? IAccessibleWidget::InvalidAccessibleWidgetId : Slate->GetAccessibleWindowId(Window);
}

TSharedPtr<IAccessibleWidget> FTtdStableAccessibility::GetAccessibleWidgetFromId(AccessibleWidgetId Id) const
{
    return bClosing.load() ? nullptr : Slate->GetAccessibleWidgetFromId(Id);
}

void FTtdStableAccessibility::MakeAccessibleAnnouncement(const FString& Announcement)
{
    if (!bClosing.load() && bAttached.load())
    {
        Slate->MakeAccessibleAnnouncement(Announcement);
    }
}

void FTtdStableAccessibility::RunInThread(
    const TFunction<void()>& Function, bool bWaitForCompletion, ENamedThreads::Type Thread)
{
    if (IsInGameThread())
    {
        if (!bClosing.load())
        {
            Slate->RunInThread(Function, bWaitForCompletion, Thread);
        }
        return;
    }

    // Preserve Slate's own task queue. Serialize enqueue with the final drain
    // so a blocking UIA query cannot land after Slate stops processing tasks.
    // Never wait under the lock or rely on a timeout for stack-bound arguments.
    TOptional<FSharedEventRef> Done;
    {
        FScopeLock Guard(&SubmissionLock);
        if (bClosing.load() || !Slate->IsActive())
        {
            return;
        }
        if (!bWaitForCompletion)
        {
            Slate->RunInThread(Function, false, Thread);
            return;
        }
        Done.Emplace();
        Slate->RunInThread([Function, Completion = Done.GetValue()]()
        {
            Function();
            Completion->Trigger();
        }, false, Thread);
    }
    Done.GetValue()->Wait();
}

void FTtdStableAccessibility::Shutdown()
{
    check(IsInGameThread());
    {
        FScopeLock Guard(&SubmissionLock);
        if (bClosing.exchange(true))
        {
            return;
        }
        // OnPreShutdown runs just before Slate closes the native windows.
        bApplicationIsAccessible = false;
    }
    DrainTasks();
    Slate->UnbindAccessibleEventDelegate();
    UnbindAccessibleEventDelegate();
    Slate->SetActive(false);
}

#endif
