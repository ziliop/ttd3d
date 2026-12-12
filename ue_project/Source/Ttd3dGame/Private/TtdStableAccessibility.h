#pragma once

#include "CoreMinimal.h"

#if PLATFORM_WINDOWS && WITH_ACCESSIBILITY && UE_WINDOWS_USING_UIA

#include "GenericPlatform/Accessibility/GenericAccessibleInterfaces.h"

#include <atomic>

// Windows UIA may release its last provider off the game thread. Give Windows
// a separate activation flag so that release cannot empty Slate's widget maps
// during an accessibility tree traversal. Only installed by explicit request.
// This keeps tree updates running even between clients. It does not change
// COM reference counting or synchronization of the engine provider lists.
class FTtdStableAccessibility final : public FGenericAccessibleMessageHandler
{
public:
    FTtdStableAccessibility(TSharedRef<FGenericAccessibleMessageHandler> InSlate, TFunction<void()> InDrainTasks);

    // Called once after the platform has registered its event sink and user.
    static void Start(const TSharedRef<FTtdStableAccessibility>& Handler);
    void Shutdown();

    virtual TSharedPtr<IAccessibleWidget> GetAccessibleWindow(const TSharedRef<FGenericWindow>& Window) const override;
    virtual AccessibleWidgetId GetAccessibleWindowId(const TSharedRef<FGenericWindow>& Window) const override;
    virtual TSharedPtr<IAccessibleWidget> GetAccessibleWidgetFromId(AccessibleWidgetId Id) const override;
    virtual void RunInThread(const TFunction<void()>& Function, bool bWaitForCompletion = true,
        ENamedThreads::Type Thread = ENamedThreads::GameThread) override;
    virtual void MakeAccessibleAnnouncement(const FString& Announcement) override;

private:
    virtual void OnActivate() override { bAttached.store(true); }
    virtual void OnDeactivate() override { bAttached.store(false); }
    void ForwardEvent(const FAccessibleEventArgs& Args);

    const TSharedRef<FGenericAccessibleMessageHandler> Slate;
    const TFunction<void()> DrainTasks;
    std::atomic_bool bAttached{false};
    std::atomic_bool bClosing{false};
    FCriticalSection SubmissionLock;
};

#endif
