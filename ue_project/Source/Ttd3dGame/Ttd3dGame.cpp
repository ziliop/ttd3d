#include "Ttd3dGame.h"
#include "Modules/ModuleManager.h"

#if PLATFORM_WINDOWS && WITH_ACCESSIBILITY && UE_WINDOWS_USING_UIA && !WITH_EDITOR && !UE_SERVER

#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericApplication.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Private/TtdStableAccessibility.h"
#include "Widgets/Accessibility/SlateAccessibleMessageHandler.h"

class FTtd3dGameModule final : public FDefaultGameModuleImpl
{
public:
    virtual void StartupModule() override
    {
        if (!FParse::Param(FCommandLine::Get(), TEXT("TTD3DStableAccessibility"))
            || IsRunningCommandlet() || IsRunningDedicatedServer() || !FSlateApplication::IsInitialized())
        {
            return;
        }

        FSlateApplication& App = FSlateApplication::Get();
        const TSharedPtr<GenericApplication> Platform = App.GetPlatformApplication();
        const TSharedRef<FSlateAccessibleMessageHandler> Slate = App.GetAccessibleMessageHandler();
        // Never replace another integration, an already-live UIA session, or
        // a handler disabled by user configuration.
        if (!Platform || &Platform->GetAccessibleMessageHandler().Get() != &Slate.Get()
            || Slate->IsActive() || !Slate->ApplicationIsAccessible())
        {
            UE_LOG(LogTemp, Warning, TEXT("TTD3D stable accessibility skipped: stock inactive Slate handler unavailable."));
            return;
        }

        const TSharedRef<FTtdStableAccessibility> Handler = MakeShared<FTtdStableAccessibility>(
            Slate, [Slate]() { Slate->ProcessAccessibleTasks(); });
        Platform->SetAccessibleMessageHandler(Handler);
        FTtdStableAccessibility::Start(Handler);
        App.OnPreShutdown().AddSP(Handler, &FTtdStableAccessibility::Shutdown);
        UE_LOG(LogTemp, Display, TEXT("TTD3D stable accessibility diagnostic active."));
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FTtd3dGameModule, Ttd3dGame, "Ttd3dGame");

#else

IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultGameModuleImpl, Ttd3dGame, "Ttd3dGame");

#endif
