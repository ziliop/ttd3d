#include "TtdPlayerController.h"

#include "Algo/Find.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "presentation_3d/NativeDiagDirection.hpp"
#include "presentation_3d/PresentationTypes.hpp"
#include "TtdCameraPawn.h"
#include "TtdGameWorldActor.h"
#include "TtdGameHud.h"
#include "TtdNativeRailStationJoinPickerRows.h"
#include "TtdNativeBridgeChooser.h"
#include "TtdHudWidget.h"
#include "Widgets/SWeakWidget.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsApplication.h"

// Windows includes Shift in each pointer message. Preserve that bit even
// when a rapid key release has already reached the platform key-state poll.
// Observe only the game window and never consume or inject input.
class FTtdPlacementPointerState final : public IWindowsMessageHandler
{
public:
    FTtdPlacementPointerState(const TSharedPtr<FWindowsApplication>& InApp, const TSharedPtr<SWindow>& InWindow)
        : App(InApp), Window(InWindow)
    {
        InApp->AddMessageHandler(*this);
    }
    ~FTtdPlacementPointerState()
    {
        if (const auto Pinned = App.Pin()) Pinned->RemoveMessageHandler(*this);
    }

    bool ProcessMessage(HWND Handle, uint32 Message, WPARAM Flags, LPARAM, int32&) override
    {
        if (Message != WM_LBUTTONDOWN && Message != WM_LBUTTONDBLCLK && Message != WM_LBUTTONUP)
            return false;
        const auto Owner = Window.Pin();
        const auto Native = Owner ? Owner->GetNativeWindow() : nullptr;
        if (Native && Native->GetOSWindowHandle() == Handle)
        {
            // Double-click is a press-type event. Queue each accepted
            // viewport click so a later plain press cannot overwrite a
            // shifted one. Bound the queue; drop the oldest if full.
            FEdge Edge{GFrameCounter, (Flags & MK_SHIFT) != 0};
            TArray<FEdge>& Queue = Message == WM_LBUTTONUP ? Releases : Presses;
            if (Queue.Num() >= 4) Queue.RemoveAt(0);
            Queue.Add(Edge);
        }
        return false;
    }

    bool ConsumeShift(bool bRelease)
    {
        TArray<FEdge>& Queue = bRelease ? Releases : Presses;
        // Discard expired HUD edges before selecting this viewport event.
        while (Queue.Num() && GFrameCounter - Queue[0].Frame > 1) Queue.RemoveAt(0);
        if (Queue.Num() == 0) return false;
        const FEdge Edge = Queue[0];
        Queue.RemoveAt(0);
        return Edge.bShift;
    }

    void Clear() { Presses.Reset(); Releases.Reset(); }

private:
    struct FEdge { uint64 Frame = 0; bool bShift = false; };
    TArray<FEdge> Presses;
    TArray<FEdge> Releases;
    TWeakPtr<FWindowsApplication> App;
    TWeakPtr<SWindow> Window;
};
#endif

#include <cstring>

namespace
{
    TtdNativeBridgeChooser::ESortMode GNativeBridgeChooserSortMode = TtdNativeBridgeChooser::ESortMode::Speed;
    bool GNativeBridgeChooserSortDescending = true;

    bool IsSlateTextEntryFocused()
    {
        if (!FSlateApplication::IsInitialized()) return false;
        const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
        if (!Focused) return false;
        static const FName EditableTextTypes[] = {TEXT("SEditableText"), TEXT("SEditableTextBox"),
            TEXT("SMultiLineEditableText"), TEXT("SMultiLineEditableTextBox")};
        return Algo::Find(EditableTextTypes, Focused->GetType()) != nullptr;
    }

bool IsSameNativeNewsItem(const Ttd3dBridge::NewsRecord& A, const Ttd3dBridge::NewsRecord& B)
{
    return A.year == B.year && A.month == B.month && A.day == B.day && A.type == B.type && A.style == B.style &&
        A.ref1_tile == B.ref1_tile && A.ref2_tile == B.ref2_tile && std::strcmp(A.headline, B.headline) == 0;
}
}

ATtdPlayerController::ATtdPlayerController()
{
    bShowMouseCursor = true;
    bEnableClickEvents = true;
    bEnableMouseOverEvents = true;
}

void ATtdPlayerController::BeginPlay()
{
    Super::BeginPlay();
#if PLATFORM_WINDOWS
    if (IsLocalController() && FSlateApplication::IsInitialized() && GetWorld() && GetWorld()->GetGameViewport())
    {
        const auto Window = GetWorld()->GetGameViewport()->GetWindow();
        const auto App = FSlateApplication::Get().GetPlatformApplication();
        if (Window && App && !IsRunningCommandlet())
        {
            PlacementPointerState = MakeShared<FTtdPlacementPointerState>(
                StaticCastSharedPtr<FWindowsApplication>(App), Window);
        }
    }
#endif

    bShowMouseCursor = true;
    if (UWorld* World = GetWorld())
    {
        ATtdGameWorldActor* InitWorldActor = GetWorldActor();
        UStaticMesh* Cube = InitWorldActor ? InitWorldActor->GetPreviewPadMesh() : nullptr;
        UStaticMesh* Cone = InitWorldActor ? InitWorldActor->GetPreviewArrowMesh() : nullptr;
        UMaterialInterface* GhostBase = InitWorldActor ? InitWorldActor->GetGhostMaterial() : nullptr;
        if (!GhostBase)
        {
            GhostBase = LoadObject<UMaterialInterface>(
                nullptr, TEXT("/Game/Materials/M_TtdGhost.M_TtdGhost"));
        }

        HoverCursorMesh = NewObject<UStaticMeshComponent>(this, TEXT("HoverCursorMesh"));
        if (HoverCursorMesh)
        {
            HoverCursorMesh->RegisterComponentWithWorld(World);
            HoverCursorMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            HoverCursorMesh->SetCastShadow(false);
            if (Cube) HoverCursorMesh->SetStaticMesh(Cube);
            if (GhostBase)
            {
                HoverCursorMat = UMaterialInstanceDynamic::Create(GhostBase, this);
                if (HoverCursorMat)
                {
                    HoverCursorMat->SetVectorParameterValue(TEXT("GhostColor"), FLinearColor(0.15f, 0.95f, 0.45f, 1.0f));
                    HoverCursorMat->SetScalarParameterValue(TEXT("GhostOpacity"), 0.55f);
                    HoverCursorMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.15f, 0.95f, 0.45f));
                    HoverCursorMesh->SetMaterial(0, HoverCursorMat);
                }
            }
            HoverCursorMesh->SetWorldScale3D(FVector(15.8f, 15.8f, 0.14f));
            HoverCursorMesh->SetVisibility(false);
        }

        PlacementGhostMesh = NewObject<UStaticMeshComponent>(this, TEXT("PlacementGhostMesh"));
        if (PlacementGhostMesh)
        {
            PlacementGhostMesh->RegisterComponentWithWorld(World);
            PlacementGhostMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            PlacementGhostMesh->SetCastShadow(true);
            if (GhostBase)
            {
                PlacementGhostMat = UMaterialInstanceDynamic::Create(GhostBase, this);
                if (PlacementGhostMat)
                {
                    PlacementGhostMat->SetVectorParameterValue(TEXT("GhostColor"), FLinearColor(0.18f, 0.95f, 0.48f, 1.0f));
                    PlacementGhostMat->SetScalarParameterValue(TEXT("GhostOpacity"), 0.68f);
                }
            }
            PlacementGhostMesh->SetVisibility(false);
        }

        FacingArrowMesh = NewObject<UStaticMeshComponent>(this, TEXT("FacingArrowMesh"));
        if (FacingArrowMesh)
        {
            FacingArrowMesh->RegisterComponentWithWorld(World);
            FacingArrowMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            FacingArrowMesh->SetCastShadow(false);
            if (Cone) FacingArrowMesh->SetStaticMesh(Cone);
            if (GhostBase)
            {
                FacingArrowMat = UMaterialInstanceDynamic::Create(GhostBase, this);
                if (FacingArrowMat)
                {
                    FacingArrowMat->SetVectorParameterValue(TEXT("GhostColor"), FLinearColor(1.0f, 0.85f, 0.15f, 1.0f));
                    FacingArrowMat->SetScalarParameterValue(TEXT("GhostOpacity"), 0.85f);
                    FacingArrowMesh->SetMaterial(0, FacingArrowMat);
                }
            }
            FacingArrowMesh->SetWorldScale3D(FVector(2.2f, 2.2f, 3.8f));
            FacingArrowMesh->SetVisibility(false);
        }

        DragPreviewInstances = NewObject<UInstancedStaticMeshComponent>(this, TEXT("DragPreviewInstances"));
        if (DragPreviewInstances)
        {
            DragPreviewInstances->RegisterComponentWithWorld(World);
            DragPreviewInstances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            DragPreviewInstances->SetCastShadow(false);
            if (Cube) DragPreviewInstances->SetStaticMesh(Cube);
            if (GhostBase)
            {
                DragPreviewMat = UMaterialInstanceDynamic::Create(GhostBase, this);
                if (DragPreviewMat)
                {
                    DragPreviewMat->SetVectorParameterValue(TEXT("GhostColor"), FLinearColor(0.20f, 0.78f, 1.0f, 1.0f));
                    DragPreviewMat->SetScalarParameterValue(TEXT("GhostOpacity"), 0.42f);
                    DragPreviewInstances->SetMaterial(0, DragPreviewMat);
                }
            }
            DragPreviewInstances->SetVisibility(false);
        }
    }

    if (GEngine && GEngine->GameViewport && !HudWidget.IsValid())
    {
        HudWidget = SNew(STtdHudWidget).OwnerController(this);
        GEngine->GameViewport->AddViewportWidgetContent(
            SNew(SWeakWidget).PossiblyNullContent(HudWidget.ToSharedRef()),
            10);
    }

    if (HudWidget.IsValid())
    {
        FInputModeGameAndUI InputMode;
        InputMode.SetWidgetToFocus(HudWidget.ToSharedRef());
        InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        InputMode.SetHideCursorDuringCapture(false);
        SetInputMode(InputMode);
    }

    if (ATtdGameWorldActor* WA = GetWorldActor())
    {
        if (WA->bConnectToOpenTTD)
        {
            // Select the native HUD immediately. Waiting for the bridge before
            // switching UI exposes the legacy simulator's fake date and cash
            // while OpenTTD is still connecting.
            SetNativeOpenTTDViewportMode(true);
        }
        if (ATtdCameraPawn* Cam = Cast<ATtdCameraPawn>(GetPawn()))
        {
            if (!WA->bConnectToOpenTTD)
            {
                const auto& Towns = WA->GetSnapshot().towns;
                if (!Towns.empty())
                {
                    Cam->CenterOnWorldLocation(WA->TileToWorldCenter(Towns[0].tile));
                }
            }
        }
    }
}

void ATtdPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    PlacementPointerState.Reset();
    NativeHotkeyFence.Reset();
    if (GEngine && GEngine->GameViewport && HudWidget.IsValid())
    {
        GEngine->GameViewport->RemoveViewportWidgetContent(HudWidget.ToSharedRef());
        HudWidget.Reset();
    }
    Super::EndPlay(EndPlayReason);
}

void ATtdPlayerController::PlayerTick(float DeltaTime)
{
    Super::PlayerTick(DeltaTime);
    if (FollowNativeVehicleId != INDEX_NONE)
    {
        bool bEdgeScroll = false;
        float MouseX = 0.0f, MouseY = 0.0f;
        int32 ViewW = 0, ViewH = 0;
        GetViewportSize(ViewW, ViewH);
        if (ViewW > 0 && ViewH > 0 && GetMousePosition(MouseX, MouseY))
        {
            bEdgeScroll = (MouseX <= 4.0f || MouseX >= static_cast<float>(ViewW - 4) ||
                           MouseY <= 4.0f || MouseY >= static_cast<float>(ViewH - 4));
        }
        const bool bManualPan = bEdgeScroll || IsInputKeyDown(EKeys::RightMouseButton) ||
            IsInputKeyDown(EKeys::MiddleMouseButton) || IsInputKeyDown(EKeys::Escape) ||
            IsInputKeyDown(EKeys::W) || IsInputKeyDown(EKeys::A) || IsInputKeyDown(EKeys::S) || IsInputKeyDown(EKeys::D) ||
            IsInputKeyDown(EKeys::Up) || IsInputKeyDown(EKeys::Down) || IsInputKeyDown(EKeys::Left) || IsInputKeyDown(EKeys::Right);
        if (bManualPan)
        {
            ClearFollowNativeVehicle();
        }
        else if (const ATtdGameWorldActor* FollowActor = GetWorldActor())
        {
            FVector TargetLoc = FVector::ZeroVector;
            if (FollowActor->GetNativeVehicleWorldLocation(static_cast<uint32>(FollowNativeVehicleId), TargetLoc))
            {
                if (APawn* CamPawn = GetPawn())
                {
                    const FVector CurLoc = CamPawn->GetActorLocation();
                    const FVector GoalLoc(TargetLoc.X, TargetLoc.Y, CurLoc.Z);
                    CamPawn->SetActorLocation(FMath::VInterpTo(CurLoc, GoalLoc, FMath::Max(DeltaTime, 0.001f), 6.0f));
                }
            }
            else
            {
                ClearFollowNativeVehicle();
            }
        }
    }
    if (bShowNativeMapWindow)
    {
        const ATtdGameWorldActor* WorldActor = GetWorldActor();
        if (WorldActor && WorldActor->HasNativeRuntimeStateForCurrentSession() && WorldActor->IsNativeMainMenu())
            SetNativeMapWindowVisible(false);
    }
    if (NativeWaypointVehicleRows.IsValid() && OpenNativeWaypointId >= 0)
    {
        const uint32 WaypointId = static_cast<uint32>(OpenNativeWaypointId);
        const ATtdGameWorldActor* WorldActor = GetWorldActor();
        const uint32 Revision = WorldActor ? WorldActor->GetNativeWaypointVehicleRevision() : 0;
        const uint32 Offset = WorldActor ? WorldActor->GetNativeWaypointVehicleOffset() : 0;
        const uint32 TotalCount = WorldActor ? WorldActor->GetNativeWaypointVehicleTotalCount() : 0;
        const bool bDetailAvailable = WorldActor && WorldActor->GetNativeWaypointDetail(WaypointId) != nullptr;
        const bool bPending = WorldActor && WorldActor->IsNativeWaypointDetailPending();
        static const TArray<Ttd3dBridge::VehicleRecord> EmptyVehicles;
        const TArray<Ttd3dBridge::VehicleRecord>& Vehicles = WorldActor ? WorldActor->GetNativeWaypointVehicles() : EmptyVehicles;
        if (NativeWaypointRowsForId != WaypointId || NativeWaypointRowsRevision != Revision ||
            NativeWaypointRowsOffset != Offset || NativeWaypointRowsTotalCount != TotalCount ||
            NativeWaypointRowsCount != Vehicles.Num() || bNativeWaypointRowsPending != bPending ||
            bNativeWaypointRowsDetailAvailable != bDetailAvailable)
        {
            NativeWaypointVehicleRows->ClearChildren();
            NativeWaypointRowsForId = WaypointId;
            NativeWaypointRowsRevision = Revision;
            NativeWaypointRowsOffset = Offset;
            NativeWaypointRowsTotalCount = TotalCount;
            NativeWaypointRowsCount = Vehicles.Num();
            bNativeWaypointRowsPending = bPending;
            bNativeWaypointRowsDetailAvailable = bDetailAvailable;
            if (!bDetailAvailable)
            {
                NativeWaypointVehicleRows->AddSlot().AutoHeight().Padding(4.0f)
                [ SNew(STextBlock).Text(FText::FromString(bPending
                    ? TEXT("Loading scheduled vehicles…") : TEXT("Waypoint details are unavailable. Use Refresh to retry."))) ];
            }
            else
            {
                const TWeakObjectPtr<ATtdPlayerController> WeakController(this);
                for (const Ttd3dBridge::VehicleRecord& Vehicle : Vehicles)
                {
                    const uint32 VehicleId = Vehicle.id;
                    const uint8 VehicleType = Vehicle.vehicle_type;
                    const TCHAR* TypeName = VehicleType == 0 ? TEXT("Train") : VehicleType == 1 ? TEXT("Road vehicle")
                        : VehicleType == 2 ? TEXT("Ship") : TEXT("Aircraft");
                    NativeWaypointVehicleRows->AddSlot().AutoHeight().Padding(2.0f)
                    [
                        SNew(SButton)
                        .OnClicked_Lambda([WeakController, VehicleId, VehicleType, VehicleOwner = Vehicle.owner]()
                        {
                            if (auto* PC = WeakController.Get())
                            {
                                PC->OpenNativeTownId = -1;
                                PC->OpenNativeIndustryId = -1;
                                PC->OpenStationId = -1;
                                PC->OpenNativeVehicleDetails(VehicleId, VehicleType, VehicleOwner);
                            }
                            return FReply::Handled();
                        })
                        [SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("%s #%u · Company %u"),
                            TypeName, VehicleId + 1, Vehicle.owner + 1)))]
                    ];
                }
                if (Vehicles.IsEmpty())
                    NativeWaypointVehicleRows->AddSlot().AutoHeight().Padding(4.0f)
                    [ SNew(STextBlock).Text(FText::FromString(TEXT("No scheduled vehicles on this page."))) ];
            }
        }
    }
    UpdateNativeFastForwardTabKey(DeltaTime);
    if (bQuitConfirmationModalActive)
    {
        (void)NativeHotkeyFence.ConsumeEscapeFenceForTick();
        return;
    }

    if (bNativeBridgeChooserPending || NativeBridgeChooserWindow.IsValid())
    {
        ATtdGameWorldActor* ExpectedWorld = NativeBridgeChooserWorld.Get();
        const bool bModeMatches = ExpectedWorld && (NativeBridgeChooserToken.bRoad
            ? ToolMode == ETtdToolMode::BridgeRoad : ToolMode == ETtdToolMode::BridgeRail);
        const bool bCurrent = ExpectedWorld && ExpectedWorld == GetWorldActor() &&
            ExpectedWorld->IsNativeOpenTTDViewActive() && bModeMatches && !bRemoveMode && !bDraggingTool &&
            ExpectedWorld->GetNativeOpenTTDSnapshot().MapGeneration == NativeBridgeChooserToken.MapGeneration &&
            ExpectedWorld->GetNativeOpenTTDServerEpoch() == NativeBridgeChooserToken.ServerEpoch;
        if (!bCurrent)
        {
            const bool bMapChanged = ExpectedWorld && ExpectedWorld == GetWorldActor() &&
                (ExpectedWorld->GetNativeOpenTTDSnapshot().MapGeneration != NativeBridgeChooserToken.MapGeneration ||
                 ExpectedWorld->GetNativeOpenTTDServerEpoch() != NativeBridgeChooserToken.ServerEpoch);
            CancelNativeBridgeChooser();
            if (bMapChanged && ExpectedWorld) ExpectedWorld->SetToast(TEXT("The map changed while selecting a bridge. Retry the drag."));
        }
        else if (bNativeBridgeChooserPending)
        {
            TtdNativeBridgeChooser::FToken ResponseToken;
            FTtdOpenTTDBridgeCandidates Response;
            if (ExpectedWorld->ConsumeNativeBridgeCandidates(ResponseToken, Response))
            {
                if (TtdNativeBridgeChooser::IsCurrent(ResponseToken, NativeBridgeChooserToken,
                    ExpectedWorld->GetNativeOpenTTDSnapshot().MapGeneration, ExpectedWorld->GetNativeOpenTTDServerEpoch()))
                    ShowNativeBridgeChooser(ResponseToken, MoveTemp(Response));
            }
            else if (FPlatformTime::Seconds() - NativeBridgeChooserStartedSeconds > 10.0)
            {
                CancelNativeBridgeChooser();
                ExpectedWorld->SetToast(TEXT("OpenTTD did not return bridge choices. Retry the drag."));
            }
        }
    }

    const bool bJoinPickerPending = bNativeRailStationJoinPickerPending;
    const bool bJoinPickerOpen = NativeRailStationJoinPickerWindow.IsValid();
    if (bJoinPickerPending || bJoinPickerOpen)
    {
        ATtdGameWorldActor* ExpectedWorld = NativeRailStationJoinPickerWorld.Get();
        const bool bCurrent = ExpectedWorld && ExpectedWorld == GetWorldActor() &&
            ExpectedWorld->IsNativeOpenTTDViewActive() && ToolMode == ETtdToolMode::Station && !bRemoveMode &&
            ExpectedWorld->GetNativeOpenTTDSnapshot().MapGeneration == NativeRailStationJoinMapGeneration &&
            ExpectedWorld->GetNativeOpenTTDServerEpoch() == NativeRailStationJoinServerEpoch;
        if (!bCurrent || (bJoinPickerPending && FPlatformTime::Seconds() - NativeRailStationJoinRequestStartedSeconds > 8.0))
        {
            CancelNativeRailStationJoinPicker();
            if (ExpectedWorld) ExpectedWorld->SetToast(TEXT("Rail station join selection expired; try again."));
        }
    }

    if (ATtdGameWorldActor* WorldActor = GetWorldActor(); WorldActor && WorldActor->IsNativeOpenTTDViewActive())
    {
        const auto& Snapshot = WorldActor->GetNativeOpenTTDSnapshot();
        if (Snapshot.MapGeneration != 0 && Snapshot.MapGeneration != NativeNewsLastMapGeneration)
        {
            NativeNewsLastMapGeneration = Snapshot.MapGeneration;
            NativeNewsKnownItems = Snapshot.News;
            bNativeNewsBaselineInitialized = true;
            bShowNativeNewsAlert = false;
            NativeNewsAlertQueue.Clear();
            NativeNewsAlertItem = {};
        }
        else if (Snapshot.MapGeneration != 0)
        {
            if (!bNativeNewsBaselineInitialized)
            {
                NativeNewsKnownItems = Snapshot.News;
                bNativeNewsBaselineInitialized = true;
            }
            else
            {
                bool bFeedChanged = Snapshot.News.Num() != NativeNewsKnownItems.Num();
                for (int32 Index = 0; !bFeedChanged && Index < Snapshot.News.Num(); ++Index)
                    bFeedChanged = !IsSameNativeNewsItem(Snapshot.News[Index], NativeNewsKnownItems[Index]);
                if (bFeedChanged)
                {
                    static const TCHAR* DisplaySettings[] = {
                        TEXT("news_display.arrival_player"), TEXT("news_display.arrival_other"), TEXT("news_display.accident"),
                        TEXT("news_display.accident_other"), TEXT("news_display.company_info"), TEXT("news_display.open"),
                        TEXT("news_display.close"), TEXT("news_display.economy"), TEXT("news_display.production_player"),
                        TEXT("news_display.production_other"), TEXT("news_display.production_nobody"), TEXT("news_display.advice"),
                        TEXT("news_display.new_vehicles"), TEXT("news_display.acceptance"), TEXT("news_display.subsidies"),
                        TEXT("news_display.general")
                    };
                    std::vector<FTtdNativeNewsAlert> NewItems;
                    TArray<uint8> MatchedPreviousItems;
                    MatchedPreviousItems.SetNumZeroed(NativeNewsKnownItems.Num());
                    for (const auto& Item : Snapshot.News) // OpenTTD publishes newest first.
                    {
                        bool bWasPresent = false;
                        for (int32 PreviousIndex = 0; PreviousIndex < NativeNewsKnownItems.Num(); ++PreviousIndex)
                        {
                            if (MatchedPreviousItems[PreviousIndex] == 0 &&
                                IsSameNativeNewsItem(Item, NativeNewsKnownItems[PreviousIndex]))
                            {
                                MatchedPreviousItems[PreviousIndex] = 1;
                                bWasPresent = true;
                                break;
                            }
                        }
                        if (bWasPresent) continue;
                        const FString SettingName = Item.type < UE_ARRAY_COUNT(DisplaySettings)
                            ? DisplaySettings[Item.type] : DisplaySettings[UE_ARRAY_COUNT(DisplaySettings) - 1];
                        const auto* DisplayOption = Snapshot.GameOptions.FindByPredicate([&SettingName](const auto& Option)
                        {
                            return FString(UTF8_TO_TCHAR(Option.name)) == SettingName;
                        });
                        const uint8 DisplayMode = DisplayOption
                            ? static_cast<uint8>(FMath::Clamp(DisplayOption->value, 0, 2)) : 0;
                        if (DisplayMode == 0) continue;
                        FTtdNativeNewsAlert Alert;
                        Alert.Item = Item;
                        Alert.DisplayMode = DisplayMode;
                        NewItems.push_back(Alert);
                    }
                    // Reverse newest-first records so the alert card presents every
                    // intervening event in the same oldest-to-newest order as the
                    // native newspaper queue.
                    NativeNewsAlertQueue.AppendNewestFirst(NewItems);

                    // Keep a bounded baseline matching the current native feed;
                    // items that age out cannot be rediscovered and replayed.
                    NativeNewsKnownItems = Snapshot.News;
                }
            }
        }
        if (bShowNativeNewsAlert && bShowNativeNewsWindow)
        {
            // The history overlay temporarily covers the transient card. Pause
            // its lifetime so queued headlines are not silently consumed while
            // the player is reading the archive.
            NativeNewsAlertExpiresAt += DeltaTime;
        }
        else if (bShowNativeNewsAlert && GetWorld() && GetWorld()->GetTimeSeconds() >= NativeNewsAlertExpiresAt)
        {
            bShowNativeNewsAlert = false;
        }
        if (!bShowNativeNewsAlert && !NativeNewsAlertQueue.IsEmpty())
        {
            FTtdNativeNewsAlert Alert;
            if (NativeNewsAlertQueue.TryPop(Alert))
            {
                NativeNewsAlertItem = Alert.Item;
                NativeNewsAlertDisplayMode = Alert.DisplayMode;
                bShowNativeNewsAlert = true;
                NativeNewsAlertExpiresAt = GetWorld()
                    ? GetWorld()->GetTimeSeconds() + (Alert.DisplayMode == 2 ? 20.0f : 8.0f) : 0.0f;
            }
        }
    }

    UpdateHoverTile();
    if (ATtdGameWorldActor* DockActor = GetWorldActor())
    {
        if (ToolMode == ETtdToolMode::Dock && !bRemoveMode && bHasHoverTile && DockActor->IsNativeOpenTTDViewActive())
        {
            const auto& Preview = DockActor->GetNativeDockPreview();
            if (DockPreviewHover.x != HoveredTile.x || DockPreviewHover.y != HoveredTile.y) {
                DockPreviewHover = HoveredTile; DockPreviewElapsed = DockPreviewRetry = 0.0f;
            }
            if (!Preview.Matches(HoveredTile.x, HoveredTile.y, DockActor->GetNativeOpenTTDSnapshot().MapGeneration,
                    DockActor->GetNativeOpenTTDServerEpoch()))
            {
                DockActor->InvalidateNativeDockPreview();
                DockPreviewElapsed += DeltaTime;
                DockPreviewRetry -= DeltaTime;
                if (DockPreviewElapsed >= 0.3f && DockPreviewRetry <= 0.0f) {
                    DockActor->RequestNativeDockPreview(HoveredTile);
                    DockPreviewRetry = 0.2f;
                }
            }
        }
        else { DockActor->InvalidateNativeDockPreview(); DockPreviewElapsed = DockPreviewRetry = 0.0f; }
    }
    if (ToolMode == ETtdToolMode::Waypoint && bDraggingTool && !bRemoveMode && bHasHoverTile)
    {
        ATtdGameWorldActor* Actor = GetWorldActor();
        if (Actor && Actor->IsNativeOpenTTDViewActive())
        {
            const auto* Rail = Actor->GetNativeOpenTTDSnapshot().Tiles.FindByPredicate([this](const auto& T) { return T.x == DragStartTile.x && T.y == DragStartTile.y; });
            if (Rail && (Rail->rail_track_bits == 1 || Rail->rail_track_bits == 2))
            {
                const uint8 Axis = Rail->rail_track_bits == 1 ? 0 : 1;
                const bool bAligned = Axis == 0 ? HoveredTile.x == DragStartTile.x : HoveredTile.y == DragStartTile.y;
                const int32 Count = Axis == 0 ? FMath::Abs(HoveredTile.y - DragStartTile.y) + 1 : FMath::Abs(HoveredTile.x - DragStartTile.x) + 1;
                if (bAligned && Count <= 64)
                {
                    ttd3d::sim::TileCoord Start = DragStartTile;
                    if (Axis == 0) Start.y = FMath::Min(HoveredTile.y, DragStartTile.y); else Start.x = FMath::Min(HoveredTile.x, DragStartTile.x);
                    if (WaypointQuoteTile.x != Start.x || WaypointQuoteTile.y != Start.y || WaypointQuoteAxis != Axis || WaypointQuoteCount != Count)
                    {
                        WaypointQuoteTile = Start; WaypointQuoteAxis = Axis; WaypointQuoteCount = static_cast<uint8>(Count);
                        WaypointQuoteElapsed = 0.0f; WaypointQuoteRetry = 0.0f;
                    }
                    WaypointQuoteElapsed += DeltaTime; WaypointQuoteRetry -= DeltaTime;
                    int64 Cost = 0; bool bPending = false;
                    if (WaypointQuoteElapsed >= 0.3f && WaypointQuoteRetry <= 0.0f && !Actor->GetNativeRailWaypointPreview(Start, Axis, static_cast<uint8>(Count), Cost, bPending) && !bPending)
                    {
                        Actor->RequestNativeRailWaypointPreview(Start, Axis, static_cast<uint8>(Count));
                        WaypointQuoteRetry = 0.2f;
                    }
                }
            }
        }
    }
    ATtdGameWorldActor* ConversionActor = GetWorldActor();
    if ((ToolMode == ETtdToolMode::ConvertRail || ToolMode == ETtdToolMode::ConvertRoad) &&
        ConversionActor && ConversionActor->IsNativeOpenTTDViewActive() && bDraggingTool && bHasHoverTile)
    {
        const bool bRoad = ToolMode == ETtdToolMode::ConvertRoad;
        const uint8 Type = bRoad ? SelectedNativeRoadType : SelectedNativeRailType;
        const bool bDiagonal = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
        if (ConversionQuoteStart.x != DragStartTile.x || ConversionQuoteStart.y != DragStartTile.y ||
            ConversionQuoteEnd.x != HoveredTile.x || ConversionQuoteEnd.y != HoveredTile.y ||
            ConversionQuoteType != Type || bConversionQuoteRoad != bRoad || bConversionQuoteDiagonal != bDiagonal)
        {
            ConversionQuoteStart = DragStartTile;
            ConversionQuoteEnd = HoveredTile;
            ConversionQuoteType = Type;
            bConversionQuoteRoad = bRoad;
            bConversionQuoteDiagonal = bDiagonal;
            ConversionQuoteElapsed = 0.0f;
            ConversionQuoteRetry = 0.0f;
        }
        ConversionQuoteElapsed += DeltaTime;
        ConversionQuoteRetry -= DeltaTime;
        int64 Cost = 0;
        bool bPending = false;
        bool bResolved = false;
        if (ConversionQuoteElapsed >= 0.3f && ConversionQuoteRetry <= 0.0f &&
            !ConversionActor->GetNativeConversionPreview(ConversionQuoteStart, ConversionQuoteEnd, bRoad, Type, bDiagonal, Cost, bPending, bResolved) && !bPending && !bResolved)
        {
            ConversionActor->RequestNativeConversionPreview(ConversionQuoteStart, ConversionQuoteEnd, bRoad, Type, bDiagonal);
            ConversionQuoteRetry = 0.2f;
        }
    }

    HandleOpenTtdHotkeys();

    if (WasInputKeyJustPressed(EKeys::LeftMouseButton))
    {
        HandleLeftPressed();
    }
    if (WasInputKeyJustReleased(EKeys::LeftMouseButton))
    {
        HandleLeftReleased();
    }
    if (WasInputKeyJustPressed(EKeys::RightMouseButton))
    {
        GetMousePosition(RightPressMousePos.X, RightPressMousePos.Y);
    }
    if (WasInputKeyJustReleased(EKeys::RightMouseButton))
    {
        FVector2D ReleasePos = FVector2D::ZeroVector;
        GetMousePosition(ReleasePos.X, ReleasePos.Y);
        if (FVector2D::Distance(RightPressMousePos, ReleasePos) < 6.0f)
        {
            HandleRightClick();
        }
    }
}

void ATtdPlayerController::UpdateNativeFastForwardTabKey(float DeltaTime)
{
    ATtdGameWorldActor* WorldActor = GetWorldActor();
    const bool bNativeGameActive = WorldActor && WorldActor->IsNativeOpenTTDViewActive() &&
        !WorldActor->IsNativeMainMenu();
    if (!bNativeGameActive)
    {
        if (WorldActor) WorldActor->CancelNativeFastForwardTabHold();
        bNativeFastForwardTabHoldActive = false;
        NativeFastForwardTabRetrySeconds = 0.0f;
        return;
    }

    bNativeFastForwardTabHoldActive = WorldActor->IsNativeFastForwardTabActive();
    const auto& Snapshot = WorldActor->GetNativeOpenTTDSnapshot();
    if (Snapshot.bNativeNetworking)
    {
        WorldActor->CancelNativeFastForwardTabHold();
        bNativeFastForwardTabHoldActive = false;
        NativeFastForwardTabRetrySeconds = 0.0f;
        return;
    }
    const bool bAltDown = IsInputKeyDown(EKeys::LeftAlt) || IsInputKeyDown(EKeys::RightAlt);
    const bool bInputModalOpen = bQuitConfirmationModalActive || bShowGameMenu || bShowHighScoreTable ||
        bShowNativeSaveLoadWindow || bShowOptionsWindow || bShowNativeNewGRFManager || bNativeScenarioEditDialog ||
        NativeRailStationJoinPickerWindow.IsValid();
    const bool bViewportFocused = GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport &&
        GEngine->GameViewport->IsFocused(GEngine->GameViewport->Viewport);
    const bool bShouldHold = !Snapshot.bNativeNetworking && !bInputModalOpen && !IsSlateTextEntryFocused() &&
        bViewportFocused && !bAltDown && IsInputKeyDown(EKeys::Tab);
    NativeFastForwardTabRetrySeconds = FMath::Max(0.0f, NativeFastForwardTabRetrySeconds - DeltaTime);

    if (bShouldHold)
    {
        if (NativeFastForwardTabRetrySeconds <= 0.0f &&
            (!WorldActor->IsNativeFastForwardTabHeld() || !Snapshot.bFastForward))
        {
            WorldActor->RequestNativeFastForwardTab(true);
            bNativeFastForwardTabHoldActive = WorldActor->IsNativeFastForwardTabActive();
            if (!bNativeFastForwardTabHoldActive)
            {
                NativeFastForwardTabRetrySeconds = 0.25f;
            }
        }
        else
        {
            bNativeFastForwardTabHoldActive = WorldActor->IsNativeFastForwardTabActive();
        }
        return;
    }

    if (!bNativeFastForwardTabHoldActive && !WorldActor->IsNativeFastForwardTabActive()) return;
    if (NativeFastForwardTabRetrySeconds > 0.0f) return;
    // Classic OpenTTD restores normal speed when the focused local Tab hold ends,
    // even if fast-forward had been selected from the speed toolbar beforehand.
    WorldActor->RequestNativeFastForwardTab(false);
    bNativeFastForwardTabHoldActive = WorldActor->IsNativeFastForwardTabActive();
    if (!bNativeFastForwardTabHoldActive)
    {
        NativeFastForwardTabRetrySeconds = 0.0f;
    }
    else
    {
        NativeFastForwardTabRetrySeconds = 0.25f;
    }
}

ATtdGameWorldActor* ATtdPlayerController::GetWorldActor() const
{
    if (CachedWorldActor.IsValid())
    {
        return CachedWorldActor.Get();
    }
    if (UWorld* World = GetWorld())
    {
        for (TActorIterator<ATtdGameWorldActor> It(World); It; ++It)
        {
            CachedWorldActor = *It;
            return *It;
        }
    }
    return nullptr;
}

bool ATtdPlayerController::BeginNativeRailStationJoinPicker(ATtdGameWorldActor* WorldActor,
    ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 Axis, uint8 TrackCount,
    bool bQuoteOnly, uint8 RailType)
{
    CancelNativeRailStationJoinPicker();
    if (!WorldActor || WorldActor != GetWorldActor() || ToolMode != ETtdToolMode::Station || bRemoveMode ||
        !WorldActor->IsNativeOpenTTDViewActive() || bNativeRailStationJoinPickerPending) return false;

    NativeRailStationJoinPickerWorld = WorldActor;
    NativeRailStationJoinStart = Start;
    NativeRailStationJoinEnd = End;
    NativeRailStationJoinAxis = Axis;
    NativeRailStationJoinTrackCount = TrackCount;
    NativeRailStationJoinRailType = RailType;
    NativeRailStationJoinRailType = WorldActor->GetNativeRailTypeForBuild(NativeRailStationJoinRailType);
    bNativeRailStationJoinQuoteOnly = bQuoteOnly;
    NativeRailStationJoinMapGeneration = WorldActor->GetNativeOpenTTDSnapshot().MapGeneration;
    NativeRailStationJoinServerEpoch = WorldActor->GetNativeOpenTTDServerEpoch();
    NativeRailStationJoinRequestStartedSeconds = FPlatformTime::Seconds();
    bNativeRailStationJoinPickerPending = true;
    if (WorldActor->RequestNativeRailStationJoinCandidates(Start, End, Axis, TrackCount,
        NativeRailStationJoinRailType, NativeRailStationJoinMapGeneration))
    {
        WorldActor->SetToast(TEXT("Checking native rail station join choices..."));
        return true;
    }
    bNativeRailStationJoinPickerPending = false;
    NativeRailStationJoinPickerWorld.Reset();
    return false;
}

void ATtdPlayerController::ShowNativeRailStationJoinPicker(bool bPlacementValid,
    const TArray<Ttd3dBridge::NativeEntityRecord>& Candidates, bool bMapChanged)
{
    if (!bNativeRailStationJoinPickerPending) return;
    ATtdGameWorldActor* ExpectedWorld = NativeRailStationJoinPickerWorld.Get();
    const bool bContextCurrent = ExpectedWorld && ExpectedWorld == GetWorldActor() &&
        ToolMode == ETtdToolMode::Station && !bDraggingTool &&
        !bRemoveMode && ExpectedWorld->GetNativeOpenTTDSnapshot().MapGeneration == NativeRailStationJoinMapGeneration &&
        ExpectedWorld->GetNativeOpenTTDServerEpoch() == NativeRailStationJoinServerEpoch;
    const auto ResetPicker = [this]()
    {
        bNativeRailStationJoinPickerPending = false;
        NativeRailStationJoinPickerWorld.Reset();
    };
    if (!bContextCurrent)
    {
        ResetPicker();
        return;
    }

    if (bMapChanged)
    {
        ResetPicker();
        ExpectedWorld->SetToast(TEXT("The map changed while choosing a station. Retry the station build."));
        return;
    }

    if (!bPlacementValid || !FSlateApplication::IsInitialized())
    {
        ResetPicker();
        ExpectedWorld->RequestNativeRailStation(NativeRailStationJoinStart, NativeRailStationJoinEnd,
            NativeRailStationJoinAxis, NativeRailStationJoinTrackCount, false, NativeRailStationJoinRailType,
            bNativeRailStationJoinQuoteOnly, UINT32_MAX, true, false, true,
            NativeRailStationJoinMapGeneration);
        return;
    }

    const TWeakObjectPtr<ATtdPlayerController> WeakController(this);
    const TWeakObjectPtr<ATtdGameWorldActor> WeakWorld(ExpectedWorld);
    const ttd3d::sim::TileCoord BuildStart = NativeRailStationJoinStart;
    const ttd3d::sim::TileCoord BuildEnd = NativeRailStationJoinEnd;
    const uint32 BuildMapGeneration = NativeRailStationJoinMapGeneration;
    const uint32 BuildServerEpoch = NativeRailStationJoinServerEpoch;
    const uint8 BuildAxis = NativeRailStationJoinAxis;
    const uint8 BuildTrackCount = NativeRailStationJoinTrackCount;
    const uint8 BuildRailType = NativeRailStationJoinRailType;
    const bool bBuildQuoteOnly = bNativeRailStationJoinQuoteOnly;
    TSharedRef<SWindow> PickerWindow = SNew(SWindow)
        .Title(FText::FromString(TEXT("Join rail station")))
        .ClientSize(FVector2D(480.0f, 420.0f))
        .SupportsMaximize(false)
        .SupportsMinimize(false);
    const TWeakPtr<SWindow> WeakPickerWindow(PickerWindow);
    NativeRailStationJoinPickerWindow = PickerWindow;
    const ttd3d::ui::FNativeRailStationChoiceCallback OnChoice =
        [WeakController, WeakWorld, WeakPickerWindow, BuildStart, BuildEnd, BuildMapGeneration,
            BuildServerEpoch, BuildAxis, BuildTrackCount, BuildRailType, bBuildQuoteOnly](uint32 StationId)
    {
        ATtdPlayerController* Controller = WeakController.Get();
        ATtdGameWorldActor* World = WeakWorld.Get();
        if (Controller && World && Controller->GetWorldActor() == World &&
            Controller->GetToolMode() == ETtdToolMode::Station && !Controller->IsDragging() && !Controller->IsRemoveMode() &&
            Controller->NativeRailStationJoinPickerWorld.Get() == World &&
            World->GetNativeOpenTTDSnapshot().MapGeneration == BuildMapGeneration &&
            World->GetNativeOpenTTDServerEpoch() == BuildServerEpoch &&
            Controller->NativeRailStationJoinPickerWindow.Pin() == WeakPickerWindow.Pin())
        {
            Controller->bNativeRailStationJoinPickerPending = false;
            Controller->NativeRailStationJoinPickerWorld.Reset();
            Controller->NativeRailStationJoinPickerWindow.Reset();
            World->RequestNativeRailStation(BuildStart, BuildEnd, BuildAxis,
                BuildTrackCount, false, BuildRailType, bBuildQuoteOnly, StationId, true, false, true,
                BuildMapGeneration);
        }
        if (TSharedPtr<SWindow> Window = WeakPickerWindow.Pin()) Window->RequestDestroyWindow();
    };
    TSharedRef<SVerticalBox> Rows = ttd3d::ui::MakeNativeRailStationJoinPickerRows(Candidates, OnChoice);
    ResetPicker();
    NativeRailStationJoinPickerWorld = ExpectedWorld;
    PickerWindow->SetContent(
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8.0f)
        [ SNew(STextBlock).Text(FText::FromString(TEXT("Select an eligible station or create a separate station."))) ]
        + SVerticalBox::Slot().FillHeight(1.0f).Padding(5.0f)
        [ SNew(SScrollBox) + SScrollBox::Slot()[Rows] ]
    );
    FSlateApplication::Get().AddWindow(PickerWindow, true);
}

void ATtdPlayerController::CancelNativeRailStationJoinPicker()
{
    bNativeRailStationJoinPickerPending = false;
    NativeRailStationJoinPickerWorld.Reset();
    if (TSharedPtr<SWindow> Window = NativeRailStationJoinPickerWindow.Pin()) Window->RequestDestroyWindow();
    NativeRailStationJoinPickerWindow.Reset();
}

bool ATtdPlayerController::BeginNativeBridgeChooser(ATtdGameWorldActor* WorldActor,
    ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bRoad, uint8 TransportType,
    bool bControlDown, bool bShiftDown)
{
    CancelNativeBridgeChooser();
    if (!WorldActor || WorldActor != GetWorldActor() || !WorldActor->IsNativeOpenTTDViewActive() ||
        (bRoad ? ToolMode != ETtdToolMode::BridgeRoad : ToolMode != ETtdToolMode::BridgeRail) || bRemoveMode)
        return false;

    const auto& Snapshot = WorldActor->GetNativeOpenTTDSnapshot();
    TtdNativeBridgeChooser::FToken Token;
    Token.StartX = Start.x;
    Token.StartY = Start.y;
    Token.EndX = End.x;
    Token.EndY = End.y;
    Token.MapGeneration = Snapshot.MapGeneration;
    Token.ServerEpoch = WorldActor->GetNativeOpenTTDServerEpoch();
    Token.RequestId = ++NativeBridgeChooserRequestId;
    Token.TransportType = TransportType;
    Token.bRoad = bRoad;
    if (Token.MapGeneration == 0 || Token.ServerEpoch == 0) return false;

    bNativeBridgeChooserControlDown = bControlDown;
    bNativeBridgeChooserQuoteOnly = bShiftDown;
    NativeBridgeChooserRememberedType = bRoad ? NativeLastRoadBridgeType : NativeLastRailBridgeType;
    NativeBridgeChooserSelectedType = SelectedNativeBridgeType;
    NativeBridgeChooserToken = Token;
    NativeBridgeChooserWorld = WorldActor;
    NativeBridgeChooserStartedSeconds = FPlatformTime::Seconds();
    bNativeBridgeChooserPending = true;
    NativeBridgeChooserCandidateTypes.Reset();
    if (!WorldActor->RequestNativeBridgeCandidates(Token))
    {
        bNativeBridgeChooserPending = false;
        NativeBridgeChooserWorld.Reset();
        NativeBridgeChooserToken = {};
        return false;
    }
    WorldActor->SetToast(TEXT("Checking native bridge choices..."));
    return true;
}

void ATtdPlayerController::ShowNativeBridgeChooser(const TtdNativeBridgeChooser::FToken& Token,
    FTtdOpenTTDBridgeCandidates&& Response)
{
    if (!bNativeBridgeChooserPending) return;
    ATtdGameWorldActor* WorldActor = NativeBridgeChooserWorld.Get();
    const bool bCurrent = WorldActor && WorldActor == GetWorldActor() &&
        TtdNativeBridgeChooser::IsCurrent(Token, NativeBridgeChooserToken,
            WorldActor->GetNativeOpenTTDSnapshot().MapGeneration, WorldActor->GetNativeOpenTTDServerEpoch()) &&
        (Token.bRoad ? ToolMode == ETtdToolMode::BridgeRoad : ToolMode == ETtdToolMode::BridgeRail) &&
        !bRemoveMode && !bDraggingTool;
    if (!bCurrent)
    {
        CancelNativeBridgeChooser();
        return;
    }
    bNativeBridgeChooserPending = false;
    if (Response.ExpectedMapGeneration != Token.MapGeneration || Response.bTimedOut || !Response.bSucceeded)
    {
        FString Failure = Response.ErrorMessage;
        if (!Response.ExtraErrorMessage.IsEmpty())
            Failure = Failure.IsEmpty() ? Response.ExtraErrorMessage
                : FString::Printf(TEXT("%s: %s"), *Failure, *Response.ExtraErrorMessage);
        if (Failure.IsEmpty())
            Failure = Response.bTimedOut ? TEXT("OpenTTD did not return bridge choices. Retry the drag.") :
                Response.ErrorStringId == Ttd3dBridge::BRIDGE_MAP_CHANGED
                    ? TEXT("The map changed while checking bridge choices. Retry the drag.")
                    : TEXT("OpenTTD rejected the bridge span. Adjust the banks and retry.");
        WorldActor->CancelNativeBridgeCandidates(Token);
        NativeBridgeChooserWorld.Reset();
        NativeBridgeChooserToken = {};
        WorldActor->SetToast(Failure);
        return;
    }
    if (Response.Candidates.IsEmpty())
    {
        WorldActor->CancelNativeBridgeCandidates(Token);
        NativeBridgeChooserWorld.Reset();
        NativeBridgeChooserToken = {};
        WorldActor->SetToast(!Response.ErrorMessage.IsEmpty() ? Response.ErrorMessage :
            TEXT("OpenTTD found no available bridge types for this span."));
        return;
    }
    NativeBridgeChooserCandidateTypes.Reset(Response.Candidates.Num());
    for (const auto& Candidate : Response.Candidates) NativeBridgeChooserCandidateTypes.Add(Candidate.bridge_type);

    if (bNativeBridgeChooserControlDown &&
        TtdNativeBridgeChooser::HasCandidateType(Response.Candidates, NativeBridgeChooserRememberedType))
    {
        SubmitNativeBridgeChoice(NativeBridgeChooserRememberedType, bNativeBridgeChooserQuoteOnly);
        return;
    }
    if (bNativeBridgeChooserQuoteOnly && !bNativeBridgeChooserControlDown &&
        TtdNativeBridgeChooser::HasCandidateType(Response.Candidates, NativeBridgeChooserSelectedType))
    {
        SubmitNativeBridgeChoice(NativeBridgeChooserSelectedType, true);
        return;
    }
    if (!FSlateApplication::IsInitialized())
    {
        WorldActor->CancelNativeBridgeCandidates(Token);
        NativeBridgeChooserWorld.Reset();
        NativeBridgeChooserToken = {};
        WorldActor->SetToast(TEXT("Bridge choices are ready, but the selection window is unavailable. Retry the drag."));
        return;
    }

    const TWeakObjectPtr<ATtdPlayerController> WeakController(this);
    const TWeakObjectPtr<ATtdGameWorldActor> WeakWorld(WorldActor);
    const TtdNativeBridgeChooser::FToken BuildToken = Token;
    const bool bQuoteOnly = bNativeBridgeChooserQuoteOnly;
    TSharedRef<SWindow> Window = SNew(SWindow)
        .Title(FText::FromString(Token.bRoad ? TEXT("Select road bridge") : TEXT("Select rail bridge")))
        .ClientSize(FVector2D(520.0f, 430.0f))
        .SupportsMaximize(false)
        .SupportsMinimize(false);
    TWeakPtr<SWindow> WeakPickerWindow(Window);
    TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
    TArray<Ttd3dBridge::BridgeCandidateRecord> Candidates = MoveTemp(Response.Candidates);

    const auto PopulateRows = [Rows, Candidates, WeakController, WeakWorld, WeakPickerWindow, BuildToken, bQuoteOnly]
        (TtdNativeBridgeChooser::ESortMode SortMode, bool bDescending)
    {
        Rows->ClearChildren();
        TArray<Ttd3dBridge::BridgeCandidateRecord> Sorted = Candidates;
        TtdNativeBridgeChooser::SortCandidates(Sorted, SortMode, bDescending);
        for (const auto& Candidate : Sorted)
        {
            const uint8 BridgeType = Candidate.bridge_type;
            FString RowText = TtdNativeBridgeChooser::CandidateRowText(Candidate);
            if (Candidate.speed == UINT16_MAX) RowText += TEXT(" · unlimited max speed");
            Rows->AddSlot().AutoHeight().Padding(3.0f)
            [
                SNew(SButton)
                .OnClicked_Lambda([WeakController, WeakWorld, WeakPickerWindow, BuildToken, BridgeType, bQuoteOnly]()
                {
                    ATtdPlayerController* PC = WeakController.Get();
                    ATtdGameWorldActor* WA = WeakWorld.Get();
                    if (PC && WA && PC->GetWorldActor() == WA && PC->NativeBridgeChooserWindow.Pin() == WeakPickerWindow.Pin() &&
                        TtdNativeBridgeChooser::IsCurrent(BuildToken, PC->NativeBridgeChooserToken,
                            WA->GetNativeOpenTTDSnapshot().MapGeneration, WA->GetNativeOpenTTDServerEpoch()) &&
                        (BuildToken.bRoad ? PC->ToolMode == ETtdToolMode::BridgeRoad : PC->ToolMode == ETtdToolMode::BridgeRail) &&
                        !PC->bRemoveMode && !PC->bDraggingTool)
                    {
                        PC->SubmitNativeBridgeChoice(BridgeType, bQuoteOnly);
                    }
                    if (TSharedPtr<SWindow> Picker = WeakPickerWindow.Pin()) Picker->RequestDestroyWindow();
                    return FReply::Handled();
                })
                [ SNew(STextBlock).Text(FText::FromString(RowText)) ]
            ];
        }
    };
    PopulateRows(GNativeBridgeChooserSortMode, GNativeBridgeChooserSortDescending);
    Window->SetContent(
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8.0f)
        [ SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(bQuoteOnly
            ? TEXT("Choose a bridge type to request its native quote. No bridge will be built.")
            : TEXT("Choose a bridge type to build this span. OpenTTD validates the final command."))) ]
        + SVerticalBox::Slot().AutoHeight().Padding(4.0f)
        [ SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text(FText::FromString(TEXT("Number")))
                .OnClicked_Lambda([PopulateRows]() { GNativeBridgeChooserSortMode = TtdNativeBridgeChooser::ESortMode::Index;
                    PopulateRows(GNativeBridgeChooserSortMode, GNativeBridgeChooserSortDescending); return FReply::Handled(); })]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text(FText::FromString(TEXT("Cost")))
                .OnClicked_Lambda([PopulateRows]() { GNativeBridgeChooserSortMode = TtdNativeBridgeChooser::ESortMode::Cost;
                    PopulateRows(GNativeBridgeChooserSortMode, GNativeBridgeChooserSortDescending); return FReply::Handled(); })]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text(FText::FromString(TEXT("Max speed")))
                .OnClicked_Lambda([PopulateRows]() { GNativeBridgeChooserSortMode = TtdNativeBridgeChooser::ESortMode::Speed;
                    PopulateRows(GNativeBridgeChooserSortMode, GNativeBridgeChooserSortDescending); return FReply::Handled(); })]
            + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text_Lambda([]()
                { return FText::FromString(GNativeBridgeChooserSortDescending ? TEXT("Descending") : TEXT("Ascending")); })
                .OnClicked_Lambda([PopulateRows]() { GNativeBridgeChooserSortDescending = !GNativeBridgeChooserSortDescending;
                    PopulateRows(GNativeBridgeChooserSortMode, GNativeBridgeChooserSortDescending); return FReply::Handled(); })]
        ]
        + SVerticalBox::Slot().FillHeight(1.0f).Padding(6.0f)
        [ SNew(SScrollBox).ScrollBarAlwaysVisible(true).ScrollBarThickness(FVector2D(8.0f, 8.0f))
            + SScrollBox::Slot()[Rows] ]
    );
    const uint64 WindowGeneration = ++NativeBridgeChooserWindowGeneration;
    Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([WeakController, BuildToken, WindowGeneration](const TSharedRef<SWindow>&)
    {
        if (ATtdPlayerController* PC = WeakController.Get(); PC && PC->NativeBridgeChooserWindowGeneration == WindowGeneration)
        {
            if (ATtdGameWorldActor* WA = PC->NativeBridgeChooserWorld.Get()) WA->CancelNativeBridgeCandidates(BuildToken);
            PC->bNativeBridgeChooserPending = false;
            PC->NativeBridgeChooserWorld.Reset();
            PC->NativeBridgeChooserToken = {};
            PC->NativeBridgeChooserCandidateTypes.Reset();
            PC->NativeBridgeChooserWindow.Reset();
            ++PC->NativeBridgeChooserWindowGeneration;
        }
    }));
    NativeBridgeChooserWindow = Window;
    FSlateApplication::Get().AddWindow(Window, true);
}

void ATtdPlayerController::SubmitNativeBridgeChoice(uint8 BridgeType, bool bQuoteOnly)
{
    ATtdGameWorldActor* WorldActor = NativeBridgeChooserWorld.Get();
    const TtdNativeBridgeChooser::FToken Token = NativeBridgeChooserToken;
    if (!WorldActor || WorldActor != GetWorldActor() || !NativeBridgeChooserCandidateTypes.Contains(BridgeType) ||
        !TtdNativeBridgeChooser::IsCurrent(Token, NativeBridgeChooserToken,
            WorldActor->GetNativeOpenTTDSnapshot().MapGeneration, WorldActor->GetNativeOpenTTDServerEpoch()) ||
        (Token.bRoad ? ToolMode != ETtdToolMode::BridgeRoad : ToolMode != ETtdToolMode::BridgeRail) || bRemoveMode || bDraggingTool)
        return;

    WorldActor->CancelNativeBridgeCandidates(Token);
    if (!bQuoteOnly)
    {
        NativeLastRailBridgeType = Token.bRoad ? NativeLastRailBridgeType : BridgeType;
        NativeLastRoadBridgeType = Token.bRoad ? BridgeType : NativeLastRoadBridgeType;
    }
    SelectedNativeBridgeType = BridgeType;
    bNativeBridgeChooserPending = false;
    NativeBridgeChooserWorld.Reset();
    NativeBridgeChooserToken = {};
    NativeBridgeChooserCandidateTypes.Reset();
    if (TSharedPtr<SWindow> Window = NativeBridgeChooserWindow.Pin()) Window->RequestDestroyWindow();
    NativeBridgeChooserWindow.Reset();
    ++NativeBridgeChooserWindowGeneration;

    WorldActor->RequestNativeBridge({Token.StartX, Token.StartY, 0}, {Token.EndX, Token.EndY, 0}, Token.bRoad,
        BridgeType, Token.bRoad ? 0 : Token.TransportType, Token.bRoad ? Token.TransportType : 0,
        bQuoteOnly, Token.MapGeneration, true);
}

void ATtdPlayerController::CancelNativeBridgeChooser()
{
    if (ATtdGameWorldActor* WorldActor = NativeBridgeChooserWorld.Get())
        WorldActor->CancelNativeBridgeCandidates(NativeBridgeChooserToken);
    bNativeBridgeChooserPending = false;
    NativeBridgeChooserWorld.Reset();
    NativeBridgeChooserToken = {};
    NativeBridgeChooserCandidateTypes.Reset();
    ++NativeBridgeChooserWindowGeneration;
    if (TSharedPtr<SWindow> Window = NativeBridgeChooserWindow.Pin()) Window->RequestDestroyWindow();
    NativeBridgeChooserWindow.Reset();
}

void ATtdPlayerController::OpenNativeSaveLoadDialog(bool bSaving)
{
    bNativeScenarioEditDialog = false;
	NativeSelectedSavegameIndex = INDEX_NONE;
	NativeSelectedScenarioIndex = INDEX_NONE;
    bNativeSaveLoadDialogForSaving = bSaving;
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    NativeFileDialogKind = bSaving && WorldActor && !WorldActor->GetNativeOpenTTDSnapshot().bCompanyValid ? 1 : 0;
    bShowGameMenu = false;
    bShowNativeSaveLoadWindow = true;
    if (ATtdGameWorldActor* MutableWorldActor = GetWorldActor()) {
        MutableWorldActor->InvalidateFileLoadCheck();
        MutableWorldActor->RequestNativeFileList(NativeFileDialogKind);
    }
}

void ATtdPlayerController::OpenNativeHeightmapSaveDialog()
{
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor || WorldActor->GetNativeOpenTTDSnapshot().bCompanyValid) return;
    NativeFileDialogKind = 2;
    NativeSelectedSavegameIndex = INDEX_NONE;
    NativeSelectedScenarioIndex = INDEX_NONE;
    bNativeScenarioEditDialog = false;
    bNativeSaveLoadDialogForSaving = true;
    bShowGameMenu = false;
    bShowNativeSaveLoadWindow = true;
    if (ATtdGameWorldActor* MutableWorldActor = GetWorldActor()) {
        MutableWorldActor->InvalidateFileLoadCheck();
        MutableWorldActor->RequestNativeFileList(2);
    }
}

void ATtdPlayerController::OpenNativeFileDialog(uint8 FileType, bool bEditScenario)
{
    if (FileType < 1 || FileType > 2) return;
    if (bEditScenario && FileType != 1) return;
    NativeFileDialogKind = FileType;
    NativeSelectedScenarioIndex = INDEX_NONE;
	NativeSelectedSavegameIndex = INDEX_NONE;
    bNativeScenarioEditDialog = bEditScenario;
    bNativeSaveLoadDialogForSaving = false;
    bShowGameMenu = false;
    bShowNativeSaveLoadWindow = true;
    if (ATtdGameWorldActor* WorldActor = GetWorldActor()) {
        WorldActor->InvalidateFileLoadCheck();
        WorldActor->RequestNativeFileList(FileType);
    }
}

void ATtdPlayerController::SetNativeOpenTTDViewportMode(bool bEnabled)
{
    if (bNativeOpenTTDViewportMode != bEnabled)
    {
        NativeHotkeyFence.Reset();
    }
    bNativeOpenTTDViewportMode = bEnabled;
    if (HudWidget.IsValid())
    {
        HudWidget->SetVisibility(EVisibility::Visible);
    }
    if (bEnabled)
    {
        CloseAllWindows();
        bRemoveMode = false;
        if (HoverCursorMesh) HoverCursorMesh->SetVisibility(false);
        if (PlacementGhostMesh) PlacementGhostMesh->SetVisibility(false);
        if (FacingArrowMesh) FacingArrowMesh->SetVisibility(false);
        if (DragPreviewInstances) DragPreviewInstances->SetVisibility(false);
        if (ATtdGameWorldActor* WA = GetWorldActor())
        {
            if (ATtdCameraPawn* Cam = Cast<ATtdCameraPawn>(GetPawn()))
            {
                const float TileSize = WA->GetWorldScaleConfig().tile_size_cm;
                Cam->SetMapBounds(WA->GetNativeOpenTTDMapWidth() * TileSize, WA->GetNativeOpenTTDMapHeight() * TileSize);
            }
        }
    }
}

void ATtdPlayerController::SetToolMode(ETtdToolMode Mode)
{
    if (Mode != ToolMode)
    {
        if (ATtdGameWorldActor* Actor = GetWorldActor()) Actor->InvalidateNativeDockPreview();
        DockPreviewElapsed = DockPreviewRetry = 0.0f;
        CancelNativeRailStationJoinPicker();
        CancelNativeBridgeChooser();
        const bool bIsBuyTool = Mode == ETtdToolMode::BuyTrain || Mode == ETtdToolMode::BuyRoadVehicle ||
            Mode == ETtdToolMode::BuyShip || Mode == ETtdToolMode::BuyAircraft;
        if (!bIsBuyTool)
        {
            bHasSelectedNativeDepot = false;
        }
    }
    if (Mode == ETtdToolMode::Depot || Mode == ETtdToolMode::RoadDepot || Mode == ETtdToolMode::ShipDepot)
    {
        bRemoveMode = false;
    }
    ToolMode = Mode;
    bDraggingTool = false;
    if (Mode >= ETtdToolMode::RailNS && Mode <= ETtdToolMode::Signal)
    {
        bShowRailToolbar = true;
    }
    else if (Mode >= ETtdToolMode::BuildRoad && Mode <= ETtdToolMode::TruckStop)
    {
        bShowRoadToolbar = true;
    }
    else if (Mode == ETtdToolMode::Dock || Mode == ETtdToolMode::ShipDepot || Mode == ETtdToolMode::BuyShip ||
        Mode == ETtdToolMode::BuildAirport || Mode == ETtdToolMode::BuyAircraft)
    {
        bShowRoadToolbar = true;
    }
    else if (Mode >= ETtdToolMode::LowerLand && Mode <= ETtdToolMode::PlantTrees)
    {
        bShowLandscapeToolbar = true;
    }
}

void ATtdPlayerController::ToggleRemoveMode()
{
    if (ToolMode == ETtdToolMode::Depot || ToolMode == ETtdToolMode::RoadDepot || ToolMode == ETtdToolMode::ShipDepot) return;
    bRemoveMode = !bRemoveMode;
    CancelNativeRailStationJoinPicker();
    CancelNativeBridgeChooser();
}

void ATtdPlayerController::ClearSelectedNativeDepot()
{
    bHasSelectedNativeDepot = false;
}

void ATtdPlayerController::ToggleNativeDriveThroughRoadStop()
{
    bNativeDriveThroughRoadStop = !bNativeDriveThroughRoadStop;
}

uint8 ATtdPlayerController::GetNativeDepotDirection() const
{
    using ttd3d::sim::Direction;
    switch (PlacementFacing)
    {
        case Direction::E: return 2; // +X (SW)
        case Direction::S: return 1; // +Y (SE)
        case Direction::W: return 0; // -X (NE)
        case Direction::N: return 3; // -Y (NW)
        default: return 2;
    }
}

uint8 ATtdPlayerController::GetNativeShipDepotAxis() const
{
    return (PlacementFacing == ttd3d::sim::Direction::S || PlacementFacing == ttd3d::sim::Direction::N) ? 1 : 0;
}

FString ATtdPlayerController::GetActiveModeStatusText() const
{
    FString ModeText = GetToolModeName();
    if (bRemoveMode)
    {
        ModeText += TEXT(" [REMOVE]");
    }
    if (ToolMode == ETtdToolMode::Depot || ToolMode == ETtdToolMode::RoadDepot ||
        ToolMode == ETtdToolMode::BusStop || ToolMode == ETtdToolMode::TruckStop)
    {
        if ((ToolMode == ETtdToolMode::BusStop || ToolMode == ETtdToolMode::TruckStop) && bNativeDriveThroughRoadStop)
        {
            ModeText += (GetNativeDepotDirection() & 1u) == 0u
                ? TEXT(" (Drive-Through) | Axis: X (NE-SW)")
                : TEXT(" (Drive-Through) | Axis: Y (NW-SE)");
        }
        else
        {
            ModeText += FString::Printf(TEXT(" | Facing: %s"), *GetPlacementFacingName());
            if (ToolMode == ETtdToolMode::BusStop || ToolMode == ETtdToolMode::TruckStop)
            {
                ModeText += TEXT(" (Bay)");
            }
        }
    }
    else if (ToolMode == ETtdToolMode::Station)
    {
        ModeText += GetNativeShipDepotAxis() == 0
            ? TEXT(" | Platforms: Axis X (NE-SW)")
            : TEXT(" | Platforms: Axis Y (NW-SE)");
    }
    else if (ToolMode == ETtdToolMode::ShipDepot)
    {
        ModeText += GetNativeShipDepotAxis() == 0 ? TEXT(" | Axis: X (2 tiles)") : TEXT(" | Axis: Y (2 tiles)");
    }
    else if (ToolMode == ETtdToolMode::BuildRoad)
    {
        ModeText += NativeRoadAxis == 0 ? TEXT(" | Axis: X (NE-SW)") : TEXT(" | Axis: Y (NW-SE)");
    }
    return ModeText;
}

void ATtdPlayerController::OpenNativeVehicleDetails(uint32 VehicleId, uint8 VehicleType, uint8 VehicleOwner)
{
    const auto* WA = GetWorldActor();
    if (!WA || VehicleType > 3 || VehicleId > static_cast<uint32>(MAX_int32)) return;
    const auto& Snapshot = WA->GetNativeOpenTTDSnapshot();
    const bool bOwnVehicle = Snapshot.bCompanyValid && VehicleOwner == Snapshot.LocalCompany;
    const int32 Id = static_cast<int32>(VehicleId);
    InspectedForeignServiceId = bOwnVehicle ? -1 : Id;
    OpenTrainId = bOwnVehicle && VehicleType == 0 ? Id : -1;
    OpenRoadVehId = bOwnVehicle && VehicleType == 1 ? Id : -1;
    OpenShipId = bOwnVehicle && VehicleType == 2 ? Id : -1;
    OpenAircraftId = bOwnVehicle && VehicleType == 3 ? Id : -1;
    if (!bOwnVehicle) return;
    if (VehicleType == 0 || VehicleType == 2) bShowTrainListWindow = true;
    else if (VehicleType == 1) bShowRoadVehListWindow = true;
    else bShowAircraftListWindow = true;
}

void ATtdPlayerController::CloseAllWindows()
{
    CancelNativeRailStationJoinPicker();
    CancelNativeBridgeChooser();
    ++NativeWaypointWindowGeneration;
    if (TSharedPtr<SWindow> WaypointWindow = NativeWaypointWindow.Pin()) WaypointWindow->RequestDestroyWindow();
    NativeWaypointWindow.Reset();
    OpenNativeWaypointId = -1;
    NativeWaypointVehicleRows.Reset();
    NativeWaypointRowsForId = UINT32_MAX;
    NativeWaypointRowsRevision = UINT32_MAX;
    NativeWaypointRowsOffset = UINT32_MAX;
    NativeWaypointRowsTotalCount = UINT32_MAX;
    NativeWaypointRowsCount = INDEX_NONE;
    bNativeWaypointRowsPending = false;
    bNativeWaypointRowsDetailAvailable = false;
    CloseNativeTownDetail();
    CloseNativeMapSignEditor();
    bShowNativeMapSignList = false;
    bShowNativeNewsWindow = false;
    bShowGameMenu = false;
    bShowOptionsWindow = false;
    bShowTownListWindow = false;
    bShowIndustryListWindow = false;
    bShowRoadVehListWindow = false;
    bShowAircraftListWindow = false;
    bShowNativeConstructionWindow = false;
    bShowRailToolbar = false;
    bShowRoadToolbar = false;
    bShowLandscapeToolbar = false;
    bShowNativeTransparencyToolbar = false;
    bShowFinancesWindow = false;
    bShowNativeSubsidyWindow = false;
    bShowTrainListWindow = false;
    OpenDepotId = -1;
    OpenRoadDepotId = -1;
    OpenTrainId = -1;
    OpenShipId = -1;
    OpenAircraftId = -1;
    InspectedForeignServiceId = -1;
    bShowNativeGroupWindow = false;
    SelectedNativeGroupId = UINT16_MAX;
    SelectedNativeGroupParentId = UINT16_MAX;
    bNativeFleetGroupFilter = false;
    bNativeFleetIncludeSubgroups = false;
    NativeGroupPage = 0;
    NativeGroupVehicleType = 0;
    NativeGroupName.Reset();
    NativeAutoReplaceFromEngineId = -1;
    NativeAutoReplaceToEngineId = -1;
    bNativeAutoReplaceWhenOld = false;
    NativeAutoReplaceScope = 0;
    bNativeGroupFlagRecursive = false;
    OpenRoadVehId = -1;
    OpenStationId = -1;
    OpenNativeIndustryId = -1;
    bShowNativeTownAuthoritySection = false;
    bDraggingTool = false;
    if (ATtdGameWorldActor* Actor = GetWorldActor()) Actor->InvalidateNativeDockPreview();
    DockPreviewElapsed = DockPreviewRetry = 0.0f;
    ToolMode = ETtdToolMode::Inspect;
}

void ATtdPlayerController::OpenNativeMapSignEditor(uint32 SignId)
{
    const ATtdGameWorldActor* Actor = GetWorldActor();
    if (!Actor || bQuitConfirmationModalActive) return;
    const auto* Sign = Actor->GetNativeMapSigns().FindByPredicate([SignId](const auto& Item) { return Item.id == SignId; });
    if (!Sign || (Sign->flags & Ttd3dBridge::MAP_SIGN_EDITABLE) == 0) return;

    OpenNativeMapSignId = SignId;
    NativeMapSignEditRevision = Actor->GetNativeMapSignRevision();
    NativeMapSignEditName = (Sign->flags & Ttd3dBridge::MAP_SIGN_DEFAULT_NAME) == 0
        ? FString(UTF8_TO_TCHAR(Sign->name)) : FString();
    NativeMapSignEditColour = UINT8_MAX;
}

void ATtdPlayerController::CloseNativeMapSignEditor()
{
    OpenNativeMapSignId = Ttd3dBridge::MAP_SIGN_NONE;
    NativeMapSignEditRevision = 0;
    NativeMapSignEditColour = UINT8_MAX;
    NativeMapSignEditName.Reset();
}

void ATtdPlayerController::OpenNativeTownDetail(uint32 TownId, bool bJumpCamera)
{
    if (TownId > UINT16_MAX) return;
    ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (TSharedPtr<SWindow> Window = NativeWaypointWindow.Pin()) Window->RequestDestroyWindow();
    NativeWaypointWindow.Reset();
    OpenNativeWaypointId = -1;
    if (OpenNativeTownId != static_cast<int32>(TownId)) CloseNativeTownDetail();
    OpenNativeTownId = static_cast<int32>(TownId);
    OpenNativeIndustryId = -1;
    OpenStationId = -1;
    SelectedNativeEntityKind = static_cast<uint8>(Ttd3dBridge::EntityKind::Town);
    SelectedNativeEntityId = TownId;
    if (WorldActor)
    {
        WorldActor->RequestNativeTownDetail(TownId, true);
        if (bJumpCamera)
        {
            const auto MatchTown = [TownId](const auto& Row)
                { return Row.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Town) && Row.id == TownId; };
            if (const auto* LiveEntity = WorldActor->GetNativeOpenTTDSnapshot().Entities.FindByPredicate(MatchTown))
            {
                JumpCameraToTile(ttd3d::sim::TileCoord{LiveEntity->tile_x, LiveEntity->tile_y});
            }
            else if (const auto* Entity = WorldActor->GetNativeEntityDirectory().FindByPredicate(MatchTown))
            {
                JumpCameraToTile(ttd3d::sim::TileCoord{Entity->tile_x, Entity->tile_y});
            }
            else if (const auto* Detail = WorldActor->GetNativeTownDetail(TownId))
            {
                JumpCameraToTile(ttd3d::sim::TileCoord{Detail->tile_x, Detail->tile_y});
            }
        }
    }
}

void ATtdPlayerController::CloseNativeTownDetail()
{
    if (OpenNativeTownId < 0) return;

    const uint32 TownId = static_cast<uint32>(OpenNativeTownId);
    OpenNativeTownId = -1;
    if (ATtdGameWorldActor* WorldActor = GetWorldActor())
        WorldActor->SetNativeTownCatchment(TownId, false);
}

void ATtdPlayerController::OpenNativeIndustryDetail(uint32 IndustryId, bool bJumpCamera)
{
    if (IndustryId > UINT16_MAX) return;
    ATtdGameWorldActor* WorldActor = GetWorldActor();
    CloseNativeTownDetail();
    if (TSharedPtr<SWindow> Window = NativeWaypointWindow.Pin()) Window->RequestDestroyWindow();
    NativeWaypointWindow.Reset();
    OpenNativeWaypointId = -1;
    OpenNativeIndustryId = static_cast<int32>(IndustryId);
    OpenStationId = -1;
    SelectedNativeEntityKind = static_cast<uint8>(Ttd3dBridge::EntityKind::Industry);
    SelectedNativeEntityId = IndustryId;
    if (WorldActor)
    {
        WorldActor->RequestNativeIndustryDetail(IndustryId, true);
        if (bJumpCamera)
        {
            const auto MatchInd = [IndustryId](const auto& Row)
                { return Row.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Industry) && Row.id == IndustryId; };
            if (const auto* Detail = WorldActor->GetNativeIndustryDetail(IndustryId))
            {
                JumpCameraToTile(ttd3d::sim::TileCoord{Detail->centre_tile_x, Detail->centre_tile_y});
            }
            else if (const auto* LiveEntity = WorldActor->GetNativeOpenTTDSnapshot().Entities.FindByPredicate(MatchInd))
            {
                JumpCameraToTile(ttd3d::sim::TileCoord{LiveEntity->tile_x, LiveEntity->tile_y});
            }
            else if (const auto* Entity = WorldActor->GetNativeEntityDirectory().FindByPredicate(MatchInd))
            {
                JumpCameraToTile(ttd3d::sim::TileCoord{Entity->tile_x, Entity->tile_y});
            }
        }
    }
}

void ATtdPlayerController::OpenNativeWaypointDetail(uint32 WaypointId, bool bJumpCamera)
{
    ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor || WaypointId > UINT16_MAX || !WorldActor->IsNativeOpenTTDViewActive()) return;
    CloseNativeTownDetail();
    OpenNativeWaypointId = static_cast<int32>(WaypointId);
    OpenNativeTownId = -1;
    OpenNativeIndustryId = -1;
    OpenStationId = -1;
    SelectedNativeEntityKind = static_cast<uint8>(Ttd3dBridge::EntityKind::Waypoint);
    SelectedNativeEntityId = WaypointId;
    WorldActor->RequestNativeWaypointDetail(WaypointId);
    if (bJumpCamera)
    {
        if (const auto* Detail = WorldActor->GetNativeWaypointDetail(WaypointId))
            JumpCameraToTile({Detail->center_x, Detail->center_y});
        else if (const auto* Entity = WorldActor->GetNativeOpenTTDSnapshot().Entities.FindByPredicate(
            [WaypointId](const auto& Row) { return Row.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Waypoint) && Row.id == WaypointId; }))
            JumpCameraToTile({Entity->tile_x, Entity->tile_y});
    }

    if (TSharedPtr<SWindow> Existing = NativeWaypointWindow.Pin())
    {
        ++NativeWaypointWindowGeneration;
        Existing->RequestDestroyWindow();
        NativeWaypointWindow.Reset();
    }
    const TWeakObjectPtr<ATtdPlayerController> WeakController(this);
    const uint64 WindowGeneration = ++NativeWaypointWindowGeneration;
    TSharedPtr<SEditableTextBox> RenameBox;
    const TSharedRef<SWindow> Window = SNew(SWindow)
        .Title(FText::FromString(TEXT("OpenTTD Waypoint")))
        .ClientSize(FVector2D(470.0f, 560.0f))
        .SizingRule(ESizingRule::UserSized)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(8.0f)
            [
                SNew(STextBlock).AutoWrapText(true).Text_Lambda([WeakController, WaypointId]()
                {
                    const auto* PC = WeakController.Get();
                    const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                    const auto* Detail = WA ? WA->GetNativeWaypointDetail(WaypointId) : nullptr;
                    if (!Detail) return FText::FromString(WA && WA->IsNativeWaypointDetailPending()
                        ? TEXT("Loading native waypoint details…") : TEXT("Waypoint is outside the loaded region or no longer exists."));
                    const FString Name(UTF8_TO_TCHAR(Detail->name));
                    const TCHAR* TypeName = Detail->station_type == 6 ? TEXT("Buoy") :
                        (Detail->station_type == 8 ? TEXT("Road waypoint") : TEXT("Rail waypoint"));
                    const FString Owner = Detail->owner == 0x10 ? TEXT("Neutral") :
                        Detail->owner < 15 ? FString::Printf(TEXT("Company %u"), Detail->owner + 1) :
                        Detail->owner == 0x12 ? TEXT("Deity") : FString::Printf(TEXT("Owner %u"), Detail->owner);
                    return FText::FromString(FString::Printf(TEXT("%s\n%s · %s\nID %u · tile (%d, %d)"),
                        *Name, TypeName, *Owner, WaypointId, Detail->center_x, Detail->center_y));
                })
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(6.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text(FText::FromString(TEXT("Center")))
                    .OnClicked_Lambda([WeakController, WaypointId]() { if (auto* PC = WeakController.Get()) if (auto* WA = PC->GetWorldActor())
                    { if (const auto* D = WA->GetNativeWaypointDetail(WaypointId)) PC->JumpCameraToTile({D->center_x, D->center_y}); } return FReply::Handled(); })]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text_Lambda([WeakController, WaypointId]()
                    { const auto* PC = WeakController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                      return FText::FromString(WA && WA->IsNativeWaypointCatchmentVisible(WaypointId) ? TEXT("Hide catchment") : TEXT("Show catchment")); })
                    .OnClicked_Lambda([WeakController, WaypointId]() { if (auto* PC = WeakController.Get()) if (auto* WA = PC->GetWorldActor())
                    WA->SetNativeWaypointCatchment(WaypointId, !WA->IsNativeWaypointCatchmentVisible(WaypointId)); return FReply::Handled(); })]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(6.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.0f).Padding(2.0f)[SAssignNew(RenameBox, SEditableTextBox).HintText(FText::FromString(TEXT("New waypoint name")))
                    .OnTextCommitted_Lambda([WeakController, WaypointId](const FText& Text, ETextCommit::Type CommitType)
                    { if (CommitType == ETextCommit::OnEnter) if (auto* PC = WeakController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeWaypointRename(WaypointId, Text.ToString()); })]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text(FText::FromString(TEXT("Rename")))
                    .IsEnabled_Lambda([WeakController, WaypointId]() { const auto* PC = WeakController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const auto* D = WA ? WA->GetNativeWaypointDetail(WaypointId) : nullptr; return D && (D->flags & Ttd3dBridge::WAYPOINT_DETAIL_CAN_RENAME) != 0; })
                    .OnClicked_Lambda([WeakController, WaypointId, WeakRenameBox = TWeakPtr<SEditableTextBox>(RenameBox)]() { if (auto* PC = WeakController.Get()) if (auto* WA = PC->GetWorldActor())
                        if (const auto Box = WeakRenameBox.Pin()) WA->RequestNativeWaypointRename(WaypointId, Box->GetText().ToString()); return FReply::Handled(); })]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text(FText::FromString(TEXT("Reset name")))
                    .IsEnabled_Lambda([WeakController, WaypointId]() { const auto* PC = WeakController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        const auto* D = WA ? WA->GetNativeWaypointDetail(WaypointId) : nullptr; return D && (D->flags & Ttd3dBridge::WAYPOINT_DETAIL_CAN_RENAME) != 0; })
                    .OnClicked_Lambda([WeakController, WaypointId]() { if (auto* PC = WeakController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeWaypointRename(WaypointId, FString()); return FReply::Handled(); })]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text(FText::FromString(TEXT("Current name")))
                    .OnClicked_Lambda([WeakController, WaypointId, WeakRenameBox = TWeakPtr<SEditableTextBox>(RenameBox)]() { if (auto* PC = WeakController.Get()) if (auto* WA = PC->GetWorldActor())
                        if (const auto Box = WeakRenameBox.Pin()) if (const auto* D = WA->GetNativeWaypointDetail(WaypointId)) Box->SetText(FText::FromString(UTF8_TO_TCHAR(D->name))); return FReply::Handled(); })]
                + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text(FText::FromString(TEXT("Refresh")))
                    .OnClicked_Lambda([WeakController, WaypointId]() { if (auto* PC = WeakController.Get()) if (auto* WA = PC->GetWorldActor()) WA->RequestNativeWaypointDetail(WaypointId, 0); return FReply::Handled(); })]
            ]
            + SVerticalBox::Slot().FillHeight(1.0f).Padding(8.0f)
            [
                SNew(SBorder).Padding(6.0f)[SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[SNew(STextBlock).Text(FText::FromString(TEXT("Scheduled vehicles"))).Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))]
                    + SVerticalBox::Slot().AutoHeight().Padding(2.0f)[SNew(STextBlock).AutoWrapText(true).Text_Lambda([WeakController, WaypointId]()
                    {
                        const auto* PC = WeakController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                        if (!WA || !WA->GetNativeWaypointDetail(WaypointId)) return FText::FromString(TEXT("Waypoint details are unavailable. Use Refresh to retry."));
                        const auto& Vehicles = WA->GetNativeWaypointVehicles();
                        const uint32 First = Vehicles.Num() > 0 ? WA->GetNativeWaypointVehicleOffset() + 1 : 0;
                        const uint32 Last = WA->GetNativeWaypointVehicleOffset() + Vehicles.Num();
                        return FText::FromString(FString::Printf(TEXT("%u vehicles · showing %u–%u"), WA->GetNativeWaypointVehicleTotalCount(), First, Last));
                    })]
                    + SVerticalBox::Slot().FillHeight(1.0f)
                    [ SNew(SScrollBox).ScrollBarAlwaysVisible(true).ScrollBarThickness(FVector2D(8.0f, 8.0f))
                        + SScrollBox::Slot()[SAssignNew(NativeWaypointVehicleRows, SVerticalBox)] ]
                    + SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text(FText::FromString(TEXT("Previous")))
                            .IsEnabled_Lambda([WeakController, WaypointId]() { const auto* PC = WeakController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                return WA && WA->GetNativeWaypointDetail(WaypointId) && WA->GetNativeWaypointVehicleOffset() > 0; })
                            .OnClicked_Lambda([WeakController, WaypointId]()
                        { if (auto* PC = WeakController.Get()) if (auto* WA = PC->GetWorldActor())
                            WA->RequestNativeWaypointDetail(WaypointId, WA->GetNativeWaypointVehicleOffset() > 32 ? WA->GetNativeWaypointVehicleOffset() - 32 : 0); return FReply::Handled(); })]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2.0f)[SNew(SButton).Text(FText::FromString(TEXT("Next")))
                            .IsEnabled_Lambda([WeakController, WaypointId]() { const auto* PC = WeakController.Get(); const auto* WA = PC ? PC->GetWorldActor() : nullptr;
                                return WA && WA->GetNativeWaypointDetail(WaypointId) && WA->GetNativeWaypointVehicleOffset() + WA->GetNativeWaypointVehicles().Num() < WA->GetNativeWaypointVehicleTotalCount(); })
                            .OnClicked_Lambda([WeakController, WaypointId]()
                        { if (auto* PC = WeakController.Get()) if (auto* WA = PC->GetWorldActor())
                            WA->RequestNativeWaypointDetail(WaypointId, WA->GetNativeWaypointVehicleOffset() + WA->GetNativeWaypointVehicles().Num()); return FReply::Handled(); })]
                    ]
                ]
            ]
        ];
    Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([WeakController, WaypointId, WindowGeneration](const TSharedRef<SWindow>&)
    {
        if (ATtdPlayerController* PC = WeakController.Get(); PC && PC->NativeWaypointWindowGeneration == WindowGeneration &&
            PC->OpenNativeWaypointId == static_cast<int32>(WaypointId))
        {
            if (ATtdGameWorldActor* WA = PC->GetWorldActor()) WA->ClearNativeWaypointDetailRequest(WaypointId);
            PC->OpenNativeWaypointId = -1;
            PC->NativeWaypointVehicleRows.Reset();
            PC->NativeWaypointRowsForId = UINT32_MAX;
            PC->NativeWaypointRowsRevision = UINT32_MAX;
            PC->NativeWaypointRowsOffset = UINT32_MAX;
            PC->NativeWaypointRowsTotalCount = UINT32_MAX;
            PC->NativeWaypointRowsCount = INDEX_NONE;
            PC->bNativeWaypointRowsPending = false;
            PC->bNativeWaypointRowsDetailAvailable = false;
        }
    }));
    NativeWaypointWindow = Window;
    NativeWaypointRowsForId = UINT32_MAX;
    NativeWaypointRowsRevision = UINT32_MAX;
    NativeWaypointRowsOffset = UINT32_MAX;
    NativeWaypointRowsTotalCount = UINT32_MAX;
    NativeWaypointRowsCount = INDEX_NONE;
    bNativeWaypointRowsPending = false;
    bNativeWaypointRowsDetailAvailable = false;
    FSlateApplication::Get().AddWindow(Window, true);
}

void ATtdPlayerController::JumpCameraToTile(ttd3d::sim::TileCoord Tile)
{
    ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor) return;
    if (ATtdCameraPawn* Cam = Cast<ATtdCameraPawn>(GetPawn()))
    {
        Cam->CenterOnWorldLocation(WorldActor->TileToWorldCenter(Tile));
    }
}

bool ATtdPlayerController::GetNativeMapViewportOutline(TArray<FVector2D>& OutTilePoints) const
{
    OutTilePoints.Reset();
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor) return false;

    const auto& Scale = WorldActor->GetWorldScaleConfig();
    const float TileSize = Scale.tile_size_cm;
    const uint32 MapWidth = WorldActor->GetNativeOpenTTDMapWidth();
    const uint32 MapHeight = WorldActor->GetNativeOpenTTDMapHeight();
    const auto& Overview = WorldActor->GetNativeOpenTTDSnapshot().MapOverview;
    if (TileSize <= KINDA_SMALL_NUMBER || MapWidth == 0 || MapHeight == 0 ||
        Overview.Num() != Ttd3dBridge::MAP_OVERVIEW_CELLS) return false;

    int32 ViewportWidth = 0;
    int32 ViewportHeight = 0;
    GetViewportSize(ViewportWidth, ViewportHeight);
    if (ViewportWidth <= 0 || ViewportHeight <= 0) return false;

    const FVector2D ViewportCorners[] = {
        FVector2D(0.0, 0.0), FVector2D(ViewportWidth, 0.0),
        FVector2D(ViewportWidth, ViewportHeight), FVector2D(0.0, ViewportHeight),
    };
    for (const FVector2D& ScreenPoint : ViewportCorners)
    {
        FVector RayOrigin;
        FVector RayDirection;
        if (!DeprojectScreenPositionToWorld(ScreenPoint.X, ScreenPoint.Y, RayOrigin, RayDirection))
        {
            OutTilePoints.Reset();
            return false;
        }

        // Downward rays converge against the sampled native elevation surface. Rays above
        // the horizon extend to a map-sized far boundary and are clipped by the minimap.
        double Distance = 0.0;
        if (RayDirection.Z < -KINDA_SMALL_NUMBER)
        {
            Distance = -RayOrigin.Z / RayDirection.Z;
            if (Distance < 0.0)
            {
                OutTilePoints.Reset();
                return false;
            }

            // Refine the plane hit against bilinearly interpolated native tile heights.
            for (int32 Iteration = 0; Iteration < 5; ++Iteration)
            {
                const FVector Hit = RayOrigin + RayDirection * Distance;
                const double GridX = FMath::Clamp(
                    static_cast<double>(Hit.X / TileSize / MapWidth * Ttd3dBridge::MAP_OVERVIEW_SIDE) - 0.5,
                    0.0, static_cast<double>(Ttd3dBridge::MAP_OVERVIEW_SIDE - 1));
                const double GridY = FMath::Clamp(
                    static_cast<double>(Hit.Y / TileSize / MapHeight * Ttd3dBridge::MAP_OVERVIEW_SIDE) - 0.5,
                    0.0, static_cast<double>(Ttd3dBridge::MAP_OVERVIEW_SIDE - 1));
                const int32 X0 = FMath::FloorToInt(GridX);
                const int32 Y0 = FMath::FloorToInt(GridY);
                const int32 X1 = FMath::Min(X0 + 1, static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE - 1));
                const int32 Y1 = FMath::Min(Y0 + 1, static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE - 1));
                const double AlphaX = GridX - X0;
                const double AlphaY = GridY - Y0;
                const auto Elevation = [&Overview](int32 X, int32 Y)
                {
                    return static_cast<double>(Overview[Y * Ttd3dBridge::MAP_OVERVIEW_SIDE + X].elevation_quarters) * 0.25;
                };
                const double North = FMath::Lerp(Elevation(X0, Y0), Elevation(X1, Y0), AlphaX);
                const double South = FMath::Lerp(Elevation(X0, Y1), Elevation(X1, Y1), AlphaX);
                const double GroundZ = FMath::Lerp(North, South, AlphaY) * Scale.height_step_cm;
                const double RefinedDistance = (GroundZ - RayOrigin.Z) / RayDirection.Z;
                if (!FMath::IsFinite(RefinedDistance) || RefinedDistance < 0.0) break;
                Distance = RefinedDistance;
            }
        }
        else
        {
            const float HorizontalRayLength = FVector2D(RayDirection.X, RayDirection.Y).Length();
            if (HorizontalRayLength <= KINDA_SMALL_NUMBER)
            {
                OutTilePoints.Reset();
                return false;
            }
            const double MapDiagonalCm = FMath::Sqrt(
                FMath::Square(static_cast<double>(WorldActor->GetNativeOpenTTDMapWidth()) * TileSize) +
                FMath::Square(static_cast<double>(WorldActor->GetNativeOpenTTDMapHeight()) * TileSize));
            Distance = (MapDiagonalCm * 2.0) / HorizontalRayLength;
        }

        const FVector GroundPoint = RayOrigin + RayDirection * Distance;
        OutTilePoints.Add(FVector2D(GroundPoint.X / TileSize, GroundPoint.Y / TileSize));
    }
    return OutTilePoints.Num() == 4;
}

FString ATtdPlayerController::GetEstimatedToolCostText() const
{
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    const bool bNativeOpenTTD = WorldActor && WorldActor->IsNativeOpenTTDViewActive();
    if ((ToolMode == ETtdToolMode::ConvertRail || ToolMode == ETtdToolMode::ConvertRoad) &&
        WorldActor && WorldActor->IsNativeOpenTTDViewActive() && bDraggingTool)
    {
        const bool bRoad = ToolMode == ETtdToolMode::ConvertRoad;
        const uint8 Type = bRoad ? SelectedNativeRoadType : SelectedNativeRailType;
        const bool bDiagonal = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
        int64 Cost = 0; bool bPending = false; bool bResolved = false;
        if (WorldActor->GetNativeConversionPreview(DragStartTile, HoveredTile, bRoad, Type, bDiagonal, Cost, bPending, bResolved))
            return FString::Printf(TEXT("OpenTTD conversion quote: $%lld"), Cost);
        if (bResolved) return TEXT("OpenTTD: conversion is invalid for this area");
        if (bPending) return TEXT("OpenTTD: pricing conversion area...");
        return TEXT("OpenTTD: waiting for conversion price quote...");
    }
    if (ToolMode == ETtdToolMode::Waypoint && WorldActor && WorldActor->IsNativeOpenTTDViewActive() && bDraggingTool && WaypointQuoteCount > 0)
    {
        int64 Cost = 0; bool bPending = false;
        if (WorldActor->GetNativeRailWaypointPreview(WaypointQuoteTile, WaypointQuoteAxis, WaypointQuoteCount, Cost, bPending)) return FString::Printf(TEXT("OpenTTD quote: $%lld"), Cost);
        if (bPending) return TEXT("OpenTTD: pricing waypoint...");
        return TEXT("OpenTTD: waiting for price quote...");
    }
    if (bNativeOpenTTD)
    {
        if (bDraggingTool && bHasHoverTile)
        {
            const int32 Dx = FMath::Abs(HoveredTile.x - DragStartTile.x);
            const int32 Dy = FMath::Abs(HoveredTile.y - DragStartTile.y);
            if (ToolMode == ETtdToolMode::Station)
            {
                const uint8 Axis = Dx >= Dy ? 0 : 1;
                const int32 Platforms = Axis == 0 ? Dy + 1 : Dx + 1;
                const int32 Length = Axis == 0 ? Dx + 1 : Dy + 1;
                return FString::Printf(TEXT("%d platform%s x %d tiles | Shift-release quotes without building"),
                    Platforms, Platforms == 1 ? TEXT("") : TEXT("s"), Length);
            }
            if (ToolMode == ETtdToolMode::LevelLand)
                return FString::Printf(TEXT("Level %d tiles | Shift-release estimates cost without changing terrain"), (Dx + 1) * (Dy + 1));
            if (ToolMode == ETtdToolMode::BuildRoad)
                return TEXT("Drag to build | Shift-release requests OpenTTD's quote only");
            if (ToolMode == ETtdToolMode::BridgeRail || ToolMode == ETtdToolMode::BridgeRoad)
                return FString::Printf(TEXT("Drag banks to choose a native bridge | Ctrl reuses type %u when available | Shift quotes only"), SelectedNativeBridgeType);
            return TEXT("OpenTTD validates this area and returns the native cost");
        }

        if (bRemoveMode)
            return TEXT("OpenTTD validates removal and returns any refund");
        if (ToolMode == ETtdToolMode::BridgeRail || ToolMode == ETtdToolMode::BridgeRoad)
            return TEXT("Bridge chooser | Ctrl reuses the last available type | Shift quotes without building");
        if (ToolMode == ETtdToolMode::TunnelRail || ToolMode == ETtdToolMode::TunnelRoad)
            return TEXT("Click to build tunnel | Shift-click quotes without building");
        if (ToolMode == ETtdToolMode::PlantTrees)
            return TEXT("OpenTTD validates tree species, terrain and cost");
        if (ToolMode == ETtdToolMode::BuildAirport)
            return FString::Printf(TEXT("Airport type %u, layout %u | Shift-click quotes without building"), SelectedNativeAirportType, SelectedNativeAirportLayout);
        if (ToolMode == ETtdToolMode::Depot) return TEXT("Train depot | Shift-click quotes without building");
        if (ToolMode == ETtdToolMode::RoadDepot) return TEXT("Road depot | Shift-release quotes without building");
        if (ToolMode == ETtdToolMode::Dock) {
            const ATtdGameWorldActor* DockActor = GetWorldActor();
            if (DockActor && bHasHoverTile) {
                const auto& Dock = DockActor->GetNativeDockPreview();
                if (Dock.Matches(HoveredTile.x, HoveredTile.y, DockActor->GetNativeOpenTTDSnapshot().MapGeneration,
                        DockActor->GetNativeOpenTTDServerEpoch())) {
                    if (Dock.Pending) return TEXT("Dock | Waiting for OpenTTD quote...");
                    if (Dock.Resolved && Dock.Valid) return FString::Printf(TEXT("Dock | OpenTTD quote: %lld | Shift-click quotes only"), Dock.Cost);
                    if (Dock.Resolved) return TEXT("Dock | OpenTTD rejected this location");
                }
            }
            return TEXT("Dock | Waiting for OpenTTD footprint");
        }
        if (ToolMode == ETtdToolMode::ShipDepot) return TEXT("Ship depot | Shift-click quotes without building");
        if (ToolMode == ETtdToolMode::BusStop || ToolMode == ETtdToolMode::TruckStop)
            return TEXT("Road stop | Shift-click quotes without building");
        if (ToolMode == ETtdToolMode::FoundTown)
            return TEXT("OpenTTD validates town placement and cost");
        if (ToolMode == ETtdToolMode::BuildIndustry)
            return FString::Printf(TEXT("OpenTTD validates industry placement | %s"), *GetNativeIndustryLayoutLabel());
        if (ToolMode == ETtdToolMode::BuildEditorObject)
            return FString::Printf(TEXT("OpenTTD validates native object footprint and view | %s"), *GetNativeEditorObjectLabel());
        if (ToolMode == ETtdToolMode::LevelLand)
            return TEXT("Drag to level land | Shift-release estimates cost without changing terrain");
        if (ToolMode == ETtdToolMode::RailNS || ToolMode == ETtdToolMode::RailNE || ToolMode == ETtdToolMode::RailEW ||
            ToolMode == ETtdToolMode::RailNW || ToolMode == ETtdToolMode::RailLeft || ToolMode == ETtdToolMode::RailRight)
            return TEXT("Click to build | Shift-click requests OpenTTD's quote only");
        return TEXT("OpenTTD validates placement and returns the native cost");
    }
    if (bDraggingTool && bHasHoverTile)
    {
        const int32 Dx = FMath::Abs(HoveredTile.x - DragStartTile.x);
        const int32 Dy = FMath::Abs(HoveredTile.y - DragStartTile.y);
        const int32 Tiles = (ToolMode == ETtdToolMode::AutoRail && Dx == Dy)
            ? (Dx + 1)
            : (Dx + Dy + 1);
        if (ToolMode == ETtdToolMode::AutoRail)
        {
            return FString::Printf(TEXT("Est: $%d (%d seg)"), Tiles * 600, Tiles);
        }
        if (ToolMode == ETtdToolMode::BuildRoad)
        {
            return FString::Printf(TEXT("Est: $%d (%d tiles)"), Tiles * 300, Tiles);
        }
        if (ToolMode == ETtdToolMode::Station && WorldActor && WorldActor->IsNativeOpenTTDViewActive())
        {
            const uint8 Axis = Dx >= Dy ? 0 : 1;
            const int32 Platforms = Axis == 0 ? Dy + 1 : Dx + 1;
            const int32 Length = Axis == 0 ? Dx + 1 : Dy + 1;
            return FString::Printf(TEXT("%d platform%s x %d tiles | OpenTTD quotes cost"),
                Platforms, Platforms == 1 ? TEXT("") : TEXT("s"), Length);
        }
        if (ToolMode == ETtdToolMode::LevelLand)
        {
            const int32 Area = (Dx + 1) * (Dy + 1);
            return FString::Printf(TEXT("Est: %d tiles"), Area);
        }
    }
    switch (ToolMode)
    {
        case ETtdToolMode::RailNS:
        case ETtdToolMode::RailNE:
        case ETtdToolMode::RailEW:
        case ETtdToolMode::RailNW:
        case ETtdToolMode::RailLeft:
        case ETtdToolMode::RailRight:
        case ETtdToolMode::AutoRail:   return bRemoveMode ? TEXT("Refund/Clear") : TEXT("Cost: $600/seg");
        case ETtdToolMode::BuildRoad:  return bRemoveMode ? TEXT("Clear Road") : TEXT("Cost: $300/tile");
        case ETtdToolMode::Depot:      return TEXT("Cost: $2,500");
        case ETtdToolMode::RoadDepot:  return TEXT("Cost: $1,800");
        case ETtdToolMode::Station:    return bRemoveMode ? TEXT("Clear rail station") : TEXT("Drag rectangle for platforms and length");
        case ETtdToolMode::Signal:     return TEXT("Cost: $400");
        case ETtdToolMode::BusStop:    return TEXT("Cost: $1,200");
        case ETtdToolMode::TruckStop:  return TEXT("Cost: $1,500");
        case ETtdToolMode::BuildHQ:    return TEXT("Cost: $5,000");
        case ETtdToolMode::TunnelRail:
        case ETtdToolMode::TunnelRoad: return TEXT("Native OpenTTD validates tunnel slope and cost");
        case ETtdToolMode::BridgeRail:
        case ETtdToolMode::BridgeRoad: return FString::Printf(TEXT("Bridge chooser | Ctrl reuses last type | T selects quote type"));
        case ETtdToolMode::LowerLand:
        case ETtdToolMode::RaiseLand:  return TEXT("Cost: $250");
        case ETtdToolMode::PlantTrees:
            return WorldActor && WorldActor->IsNativeOpenTTDViewActive()
                ? TEXT("OpenTTD validates tree species, terrain and cost") : TEXT("Cost: $100");
        case ETtdToolMode::FoundTown: return TEXT("OpenTTD validates town placement and name");
        case ETtdToolMode::PlaceMapSign: return TEXT("Click a map tile to place a sign.");
        case ETtdToolMode::BuildIndustry: return FString::Printf(TEXT("OpenTTD validates industry placement | %s"), *GetNativeIndustryLayoutLabel());
        case ETtdToolMode::BuildEditorObject: return FString::Printf(TEXT("OpenTTD validates native object footprint and view | %s"), *GetNativeEditorObjectLabel());
        case ETtdToolMode::BuildBuoy: return TEXT("Click open water to place a Ship Buoy (Shift=quote, Remove=demolish)");
        case ETtdToolMode::BuildRoadWaypoint: return TEXT("Click a straight road to place a Road Waypoint (Shift=quote, Remove=remove)");
        case ETtdToolMode::Dynamite:   return TEXT("Cost: $200");
        default:                       return TEXT("");
    }
}

FString ATtdPlayerController::GetToolModeName() const
{
    if (ToolMode == ETtdToolMode::Signal)
    {
        static const TCHAR* SignalNames[] = {TEXT("Block"), TEXT("Entry"), TEXT("Exit"), TEXT("Combo"), TEXT("Path"), TEXT("Path one-way")};
        return FString::Printf(TEXT("%s %s signal (%s)"), bRemoveMode ? TEXT("Remove") : TEXT("Build"),
            SignalNames[NativeSignalType], NativeSignalVariant == 0 ? TEXT("electric") : TEXT("semaphore"));
    }
    switch (ToolMode)
    {
        case ETtdToolMode::Inspect: return TEXT("Query / Inspect");
        case ETtdToolMode::RailNS: return bRemoveMode ? TEXT("Remove Rail (|)") : TEXT("Build Rail (|)");
        case ETtdToolMode::RailNE: return bRemoveMode ? TEXT("Remove Rail (/)") : TEXT("Build Rail (/)");
        case ETtdToolMode::RailEW: return bRemoveMode ? TEXT("Remove Rail (-)") : TEXT("Build Rail (-)");
        case ETtdToolMode::RailNW: return bRemoveMode ? TEXT("Remove Rail (\\)") : TEXT("Build Rail (\\)");
        case ETtdToolMode::RailLeft: return bRemoveMode ? TEXT("Remove Rail (Left)") : TEXT("Build Rail (Left)");
        case ETtdToolMode::RailRight: return bRemoveMode ? TEXT("Remove Rail (Right)") : TEXT("Build Rail (Right)");
        case ETtdToolMode::AutoRail: return bRemoveMode ? TEXT("Remove AutoRail") : TEXT("AutoRail (Drag)");
        case ETtdToolMode::Dynamite: return TEXT("Dynamite");
        case ETtdToolMode::Depot: return TEXT("Build Depot");
        case ETtdToolMode::BuyTrain: return TEXT("Buy Selected Train Engine");
        case ETtdToolMode::BuyRoadVehicle: return TEXT("Buy Selected Road Engine");
        case ETtdToolMode::Dock: return TEXT("Build Dock");
        case ETtdToolMode::ShipDepot: return TEXT("Build Ship Depot");
        case ETtdToolMode::BuyShip: return TEXT("Buy Selected Ship");
        case ETtdToolMode::BuildAirport: return TEXT("Build Selected Airport");
        case ETtdToolMode::BuyAircraft: return TEXT("Buy Selected Aircraft");
        case ETtdToolMode::Waypoint: return TEXT("Waypoint");
        case ETtdToolMode::Station: return TEXT("Build Station");
        case ETtdToolMode::LowerLand: return TEXT("Lower Land (Q)");
        case ETtdToolMode::RaiseLand: return TEXT("Raise Land (W)");
        case ETtdToolMode::LevelLand: return TEXT("Level Land (Drag)");
        case ETtdToolMode::BuyLand: return TEXT("Buy Land (Drag)");
        case ETtdToolMode::BuildCanal: return TEXT("Build Canal (Drag)");
        case ETtdToolMode::BuildLock: return TEXT("Build Lock (Slope tile)");
        case ETtdToolMode::BuildSea: return TEXT("Build Sea (Editor Drag)");
        case ETtdToolMode::BuildRiver: return TEXT("Build River (Editor Drag)");
        case ETtdToolMode::PlantTrees: return FString::Printf(TEXT("Plant Trees (I) | %s"), *GetNativeTreeTypeLabel());
        case ETtdToolMode::PickOrderStation: return TEXT("Click Station for Order");
        case ETtdToolMode::BuildRoad: return bRemoveMode ? TEXT("Remove Road (Drag)") : TEXT("Build Road (Drag)");
        case ETtdToolMode::ConvertRail: return TEXT("Convert rail type (drag; Ctrl diagonal)");
        case ETtdToolMode::ConvertRoad: return TEXT("Convert road type (drag; Ctrl diagonal)");
        case ETtdToolMode::RoadDepot: return TEXT("Build Road Depot");
        case ETtdToolMode::BusStop: return TEXT("Build Bus Station");
        case ETtdToolMode::TruckStop: return TEXT("Build Truck Loading Bay");
        case ETtdToolMode::BuildHQ: return TEXT("Build Company HQ");
        case ETtdToolMode::TunnelRail: return TEXT("Build Rail Tunnel");
        case ETtdToolMode::TunnelRoad: return TEXT("Build Road Tunnel");
        case ETtdToolMode::BridgeRail: return TEXT("Select Rail Bridge Type");
        case ETtdToolMode::BridgeRoad: return TEXT("Select Road Bridge Type");
        case ETtdToolMode::FoundTown: return TEXT("Found Town");
        case ETtdToolMode::BuildIndustry: return FString::Printf(TEXT("Place Industry: %s (G type, L layout)"), *GetNativeIndustryLayoutLabel());
        case ETtdToolMode::BuildEditorObject: return FString::Printf(TEXT("Place Scenario Object: %s (O type, V view)"), *GetNativeEditorObjectLabel());
        case ETtdToolMode::BuildBuoy: return TEXT("Build Ship Buoy");
        case ETtdToolMode::BuildRoadWaypoint: return TEXT("Build Road Waypoint");
        case ETtdToolMode::PlaceMapSign: return TEXT("Place Sign");
        case ETtdToolMode::PickRoadOrder: return TEXT("Click Destination (Road/Town/Station)");
        default: return TEXT("Inspect");
    }
}

void ATtdPlayerController::CycleTrainCargo()
{
    if (bNativeOpenTTDViewportMode)
    {
        const ATtdGameWorldActor* WorldActor = GetWorldActor();
        if (WorldActor != nullptr)
        {
            TArray<uint8> NativeCargoTypes;
            for (const Ttd3dBridge::CargoRecord& Cargo : WorldActor->GetNativeOpenTTDSnapshot().Cargos)
            {
                NativeCargoTypes.AddUnique(Cargo.cargo_type);
            }
            NativeCargoTypes.Sort();
            if (!NativeCargoTypes.IsEmpty())
            {
                int32 CurrentIndex = NativeCargoTypes.IndexOfByKey(SelectedCargoSlot);
                SelectedCargoSlot = NativeCargoTypes[(CurrentIndex + 1) % NativeCargoTypes.Num()];
                return;
            }
        }
    }

    static constexpr uint8 kSlots[] = {1, 0, 7, 8, 5};
    int32 Idx = 0;
    for (int32 i = 0; i < UE_ARRAY_COUNT(kSlots); ++i)
    {
        if (kSlots[i] == SelectedCargoSlot)
        {
            Idx = (i + 1) % UE_ARRAY_COUNT(kSlots);
            break;
        }
    }
    SelectedCargoSlot = kSlots[Idx];
}

uint8 ATtdPlayerController::GetSelectedCargoSlot() const
{
    if (bNativeOpenTTDViewportMode)
    {
        const ATtdGameWorldActor* WorldActor = GetWorldActor();
        if (WorldActor != nullptr)
        {
            const TArray<Ttd3dBridge::CargoRecord>& NativeCargos = WorldActor->GetNativeOpenTTDSnapshot().Cargos;
            const Ttd3dBridge::CargoRecord* SelectedCargo = NativeCargos.FindByPredicate(
                [this](const Ttd3dBridge::CargoRecord& Entry) { return Entry.cargo_type == SelectedCargoSlot; });
            if (SelectedCargo != nullptr) return SelectedCargo->cargo_type;

            uint8 FirstCargoType = UINT8_MAX;
            for (const Ttd3dBridge::CargoRecord& Cargo : NativeCargos)
            {
                FirstCargoType = FMath::Min(FirstCargoType, Cargo.cargo_type);
            }
            if (FirstCargoType != UINT8_MAX) return FirstCargoType;
        }
    }
    return SelectedCargoSlot;
}

FString ATtdPlayerController::GetSelectedCargoName() const
{
    if (bNativeOpenTTDViewportMode)
    {
        const ATtdGameWorldActor* WorldActor = GetWorldActor();
        if (WorldActor != nullptr)
        {
            const TArray<Ttd3dBridge::CargoRecord>& NativeCargos = WorldActor->GetNativeOpenTTDSnapshot().Cargos;
            if (const Ttd3dBridge::CargoRecord* Cargo = NativeCargos.FindByPredicate(
                    [this](const Ttd3dBridge::CargoRecord& Entry) { return Entry.cargo_type == GetSelectedCargoSlot(); }))
            {
                const int32 NameLength = static_cast<int32>(strnlen(Cargo->name, Ttd3dBridge::MAX_CARGO_NAME_BYTES));
                FUTF8ToTCHAR Name(Cargo->name, NameLength);
                return FString(Name.Length(), Name.Get());
            }
        }
    }

    switch (SelectedCargoSlot)
    {
        case 0: return TEXT("Passengers");
        case 1: return TEXT("Coal");
        case 7: return TEXT("Wood");
        case 8: return TEXT("Iron Ore");
        case 5: return TEXT("Goods");
        default: return TEXT("Cargo");
    }
}

void ATtdPlayerController::CycleNativeTreeType(int32 Direction)
{
    if (Direction == 0) return;
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor || !WorldActor->IsNativeOpenTTDViewActive()) return;
    const auto& Snapshot = WorldActor->GetNativeOpenTTDSnapshot();
    if (Snapshot.NativeTreeTypeCount == 0) return;
    const int32 Base = Snapshot.NativeTreeTypeBase;
    const int32 Count = Snapshot.NativeTreeTypeCount;
    const int32 Last = Base + Count - 1;
    if (NativeTreeTypeSelection < Base || NativeTreeTypeSelection > Last)
    {
        NativeTreeTypeSelection = Direction > 0 ? static_cast<int16>(Base) : static_cast<int16>(Last);
    }
    else if (Direction > 0)
    {
        NativeTreeTypeSelection = NativeTreeTypeSelection == Last ? -1 : static_cast<int16>(NativeTreeTypeSelection + 1);
    }
    else
    {
        NativeTreeTypeSelection = NativeTreeTypeSelection == Base ? -1 : static_cast<int16>(NativeTreeTypeSelection - 1);
    }
}

uint8 ATtdPlayerController::GetNativeTreeTypeForPlant() const
{
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor || !WorldActor->IsNativeOpenTTDViewActive()) return 0xFF;
    const auto& Snapshot = WorldActor->GetNativeOpenTTDSnapshot();
    const int32 Base = Snapshot.NativeTreeTypeBase;
    const int32 End = Base + Snapshot.NativeTreeTypeCount;
    return NativeTreeTypeSelection >= Base && NativeTreeTypeSelection < End
        ? static_cast<uint8>(NativeTreeTypeSelection) : static_cast<uint8>(0xFF);
}

FString ATtdPlayerController::GetNativeTreeTypeLabel() const
{
    const uint8 Selected = GetNativeTreeTypeForPlant();
    return Selected == 0xFF ? TEXT("Random tree type") : FString::Printf(TEXT("Tree type %u"), Selected);
}

void ATtdPlayerController::CycleNativeIndustryType(int32 Direction)
{
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (Direction == 0 || !WorldActor || !WorldActor->IsNativeOpenTTDViewActive()) return;
    const auto& Types = WorldActor->GetNativeOpenTTDSnapshot().IndustryTypes;
    TArray<uint8> Available;
    for (const auto& Type : Types) if ((Type.flags & 0x03) == 0x03 && Type.layout_count > 0) Available.Add(Type.type);
    if (Available.IsEmpty()) return;
    int32 Index = Available.IndexOfByKey(SelectedNativeIndustryType);
    if (Index == INDEX_NONE) Index = Direction > 0 ? -1 : 0;
    else Index = (Index + (Direction > 0 ? 1 : Available.Num() - 1)) % Available.Num();
    SelectedNativeIndustryType = Available[Index];
    SelectedNativeIndustryLayout = 0;
}

void ATtdPlayerController::CycleNativeIndustryLayout(int32 Direction)
{
    if (Direction == 0) return;
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor || !WorldActor->IsNativeOpenTTDViewActive()) return;
    const auto& Types = WorldActor->GetNativeOpenTTDSnapshot().IndustryTypes;
    const auto* Type = Types.FindByPredicate([this](const auto& Entry)
        { return Entry.type == SelectedNativeIndustryType && (Entry.flags & 0x03) == 0x03; });
    if (!Type || Type->layout_count == 0) return;
    SelectedNativeIndustryLayout = static_cast<uint8>((SelectedNativeIndustryLayout +
        (Direction > 0 ? 1 : Type->layout_count - 1)) % Type->layout_count);
}

FString ATtdPlayerController::GetNativeIndustryTypeLabel() const
{
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor || !WorldActor->IsNativeOpenTTDViewActive()) return TEXT("Industry");
    const auto& Types = WorldActor->GetNativeOpenTTDSnapshot().IndustryTypes;
    if (const auto* Type = Types.FindByPredicate([this](const auto& Entry) { return Entry.type == SelectedNativeIndustryType; }))
    {
        const int32 Length = static_cast<int32>(strnlen(Type->name, Ttd3dBridge::MAX_INDUSTRY_TYPE_NAME_BYTES));
        FUTF8ToTCHAR Name(Type->name, Length);
        return Name.Length() > 0 ? FString(Name.Length(), Name.Get()) : FString::Printf(TEXT("Industry %u"), Type->type);
    }
    return TEXT("No available industry");
}

FString ATtdPlayerController::GetNativeIndustryLayoutLabel() const
{
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor || !WorldActor->IsNativeOpenTTDViewActive()) return TEXT("Industry layout 1");
    const auto& Types = WorldActor->GetNativeOpenTTDSnapshot().IndustryTypes;
    if (const auto* Type = Types.FindByPredicate([this](const auto& Entry) { return Entry.type == SelectedNativeIndustryType; }))
    {
        const uint8 LayoutCount = FMath::Max<uint8>(Type->layout_count, 1);
        const uint8 Layout = FMath::Min<uint8>(SelectedNativeIndustryLayout, LayoutCount - 1);
        return FString::Printf(TEXT("%s | layout %u/%u"), *GetNativeIndustryTypeLabel(),
            Layout + 1, LayoutCount);
    }
    return TEXT("No available industry");
}

void ATtdPlayerController::CycleNativeEditorObject(int32 Direction)
{
    if (Direction == 0) return;
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor || WorldActor->GetNativeOpenTTDSnapshot().NativeGameMode != 2) return;
    const auto& Objects = WorldActor->GetNativeObjectSpecCatalog().IsEmpty()
        ? WorldActor->GetNativeOpenTTDSnapshot().ObjectSpecs : WorldActor->GetNativeObjectSpecCatalog();
    if (Objects.IsEmpty()) return;
    int32 Index = Objects.IndexOfByPredicate([this](const auto& Entry) { return Entry.type == SelectedNativeEditorObject; });
    if (Index == INDEX_NONE) Index = Direction > 0 ? -1 : 0;
    Index = (Index + (Direction > 0 ? 1 : Objects.Num() - 1)) % Objects.Num();
    SelectedNativeEditorObject = Objects[Index].type;
    SelectedNativeEditorObjectView = 0;
}

void ATtdPlayerController::CycleNativeEditorObjectView(int32 Direction)
{
    if (Direction == 0) return;
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor) return;
    const auto& Objects = WorldActor->GetNativeObjectSpecCatalog().IsEmpty()
        ? WorldActor->GetNativeOpenTTDSnapshot().ObjectSpecs : WorldActor->GetNativeObjectSpecCatalog();
    const auto* Object = Objects.FindByPredicate(
        [this](const auto& Entry) { return Entry.type == SelectedNativeEditorObject; });
    if (!Object || Object->views == 0) return;
    SelectedNativeEditorObjectView = static_cast<uint8>((SelectedNativeEditorObjectView +
        (Direction > 0 ? 1 : Object->views - 1)) % Object->views);
}

FString ATtdPlayerController::GetNativeEditorObjectLabel() const
{
    const ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor) return TEXT("No map object");
    const auto& Objects = WorldActor->GetNativeObjectSpecCatalog().IsEmpty()
        ? WorldActor->GetNativeOpenTTDSnapshot().ObjectSpecs : WorldActor->GetNativeObjectSpecCatalog();
    const auto* Object = Objects.FindByPredicate([this](const auto& Entry) { return Entry.type == SelectedNativeEditorObject; });
    if (!Object) return Objects.IsEmpty() ? TEXT("No available map objects") : TEXT("Select map object");
    const int32 Length = static_cast<int32>(strnlen(Object->name, Ttd3dBridge::MAX_OBJECT_NAME_BYTES));
    FUTF8ToTCHAR Name(Object->name, Length);
    const FString Label = Name.Length() > 0 ? FString(Name.Length(), Name.Get()) : FString::Printf(TEXT("Object %u"), Object->type);
    return FString::Printf(TEXT("%s (%ux%u)"), *Label, Object->width, Object->height);
}

void ATtdPlayerController::RotatePlacementFacing()
{
    using ttd3d::sim::Direction;
    switch (PlacementFacing)
    {
        case Direction::E: PlacementFacing = Direction::S; break;
        case Direction::S: PlacementFacing = Direction::W; break;
        case Direction::W: PlacementFacing = Direction::N; break;
        default:           PlacementFacing = Direction::E; break;
    }
    NativeRoadAxis ^= 1;
    switch (ToolMode)
    {
        case ETtdToolMode::RailNS:    ToolMode = ETtdToolMode::RailEW; break;
        case ETtdToolMode::RailEW:    ToolMode = ETtdToolMode::RailNE; break;
        case ETtdToolMode::RailNE:    ToolMode = ETtdToolMode::RailNW; break;
        case ETtdToolMode::RailNW:    ToolMode = ETtdToolMode::RailLeft; break;
        case ETtdToolMode::RailLeft:  ToolMode = ETtdToolMode::RailRight; break;
        case ETtdToolMode::RailRight: ToolMode = ETtdToolMode::RailNS; break;
        default: break;
    }
}

FString ATtdPlayerController::GetPlacementFacingName() const
{
    using ttd3d::sim::Direction;
    switch (PlacementFacing)
    {
        case Direction::E: return TEXT("E");
        case Direction::S: return TEXT("S");
        case Direction::W: return TEXT("W");
        case Direction::N: return TEXT("N");
        default:           return TEXT("E");
    }
}

void ATtdPlayerController::UpdateHoverTile()
{
    ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor)
    {
        return;
    }

    // Lazily bind Shipping-safe procedural preview meshes & cooked ghost material
    // in case WorldActor was not yet spawned during PlayerController::BeginPlay.
    if (UStaticMesh* PadMesh = WorldActor->GetPreviewPadMesh())
    {
        if (HoverCursorMesh && !HoverCursorMesh->GetStaticMesh()) HoverCursorMesh->SetStaticMesh(PadMesh);
        if (DragPreviewInstances && !DragPreviewInstances->GetStaticMesh()) DragPreviewInstances->SetStaticMesh(PadMesh);
    }
    if (UStaticMesh* ArrowMesh = WorldActor->GetPreviewArrowMesh())
    {
        if (FacingArrowMesh && !FacingArrowMesh->GetStaticMesh()) FacingArrowMesh->SetStaticMesh(ArrowMesh);
    }
    if (UMaterialInterface* GhostBase = WorldActor->GetGhostMaterial())
    {
        if (HoverCursorMesh && !HoverCursorMat)
        {
            HoverCursorMat = UMaterialInstanceDynamic::Create(GhostBase, this);
            if (HoverCursorMat)
            {
                HoverCursorMat->SetScalarParameterValue(TEXT("GhostOpacity"), 0.55f);
                HoverCursorMesh->SetMaterial(0, HoverCursorMat);
            }
        }
        if (PlacementGhostMesh && !PlacementGhostMat)
        {
            PlacementGhostMat = UMaterialInstanceDynamic::Create(GhostBase, this);
            if (PlacementGhostMat)
            {
                PlacementGhostMat->SetScalarParameterValue(TEXT("GhostOpacity"), 0.68f);
            }
        }
        if (FacingArrowMesh && !FacingArrowMat)
        {
            FacingArrowMat = UMaterialInstanceDynamic::Create(GhostBase, this);
            if (FacingArrowMat)
            {
                FacingArrowMat->SetVectorParameterValue(TEXT("GhostColor"), FLinearColor(1.0f, 0.85f, 0.15f, 1.0f));
                FacingArrowMat->SetScalarParameterValue(TEXT("GhostOpacity"), 0.85f);
                FacingArrowMesh->SetMaterial(0, FacingArrowMat);
            }
        }
        if (DragPreviewInstances && !DragPreviewMat)
        {
            DragPreviewMat = UMaterialInstanceDynamic::Create(GhostBase, this);
            if (DragPreviewMat)
            {
                DragPreviewMat->SetScalarParameterValue(TEXT("GhostOpacity"), 0.45f);
                DragPreviewInstances->SetMaterial(0, DragPreviewMat);
            }
        }
    }

    auto hide_previews = [&]()
    {
        if (WorldActor) WorldActor->UpdateNativePreviewOverlay({}, {}, false);
        if (HoverCursorMesh) HoverCursorMesh->SetVisibility(false);
        if (PlacementGhostMesh) PlacementGhostMesh->SetVisibility(false);
        if (FacingArrowMesh) FacingArrowMesh->SetVisibility(false);
        if (DragPreviewInstances)
        {
            DragPreviewInstances->ClearInstances();
            DragPreviewInstances->SetVisibility(false);
        }
    };

    FVector WorldOrigin;
    FVector WorldDir;
    if (!DeprojectMousePositionToWorld(WorldOrigin, WorldDir))
    {
        bHasHoverTile = false;
        hide_previews();
        return;
    }

    FHitResult Hit;
    const FVector TraceEnd = WorldOrigin + WorldDir * 250000.0f;
    bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, WorldOrigin, TraceEnd, ECC_Visibility);
    FVector HitPos = Hit.ImpactPoint;
    if (!bHit && FMath::Abs(WorldDir.Z) > 1e-4f)
    {
        const float T = (200.0f - WorldOrigin.Z) / WorldDir.Z;
        if (T > 0.0f)
        {
            HitPos = WorldOrigin + WorldDir * T;
            bHit = true;
        }
    }

    if (!bHit)
    {
        bHasHoverTile = false;
        hide_previews();
        return;
    }

    HoveredTile = WorldActor->WorldToTile(HitPos);
    HoveredWorldPoint = HitPos;
    bHasHoverTile = true;

    FVector Center = WorldActor->TileToWorldCenter(HoveredTile);
    if (WorldActor->IsNativeOpenTTDViewActive())
    {
        using namespace ttd3d::presentation;
        NativePlacementPreviewInput PreviewIn{};
        PreviewIn.hover_x = HoveredTile.x;
        PreviewIn.hover_y = HoveredTile.y;
        PreviewIn.drag_start_x = DragStartTile.x;
        PreviewIn.drag_start_y = DragStartTile.y;
        PreviewIn.dragging = bDraggingTool;
        PreviewIn.remove_mode = bRemoveMode || ToolMode == ETtdToolMode::Dynamite;
        PreviewIn.shift_quote = IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift);
        PreviewIn.bidirectional = (ToolMode == ETtdToolMode::BusStop || ToolMode == ETtdToolMode::TruckStop) && bNativeDriveThroughRoadStop;
        PreviewIn.depot_diag_dir = GetNativeDepotDirection();
        PreviewIn.road_axis = NativeRoadAxis;
        PreviewIn.ship_depot_axis = GetNativeShipDepotAxis();
        PreviewIn.airport_type = SelectedNativeAirportType;
        PreviewIn.start_local_u = static_cast<float>(DragStartLocalUV.X);
        PreviewIn.start_local_v = static_cast<float>(DragStartLocalUV.Y);
        if (ToolMode == ETtdToolMode::RailNE) PreviewIn.preferred_diag_track = 2;
        else if (ToolMode == ETtdToolMode::RailNW) PreviewIn.preferred_diag_track = 3;
        else if (ToolMode == ETtdToolMode::RailLeft) PreviewIn.preferred_diag_track = 4;
        else if (ToolMode == ETtdToolMode::RailRight) PreviewIn.preferred_diag_track = 5;
        PreviewIn.map_width = WorldActor->GetNativeOpenTTDMapWidth() > 0 ? WorldActor->GetNativeOpenTTDMapWidth() : 256;
        PreviewIn.map_height = WorldActor->GetNativeOpenTTDMapHeight() > 0 ? WorldActor->GetNativeOpenTTDMapHeight() : 256;

        switch (ToolMode)
        {
            case ETtdToolMode::RailNS: PreviewIn.kind = bDraggingTool ? NativePreviewKind::RailLine : NativePreviewKind::RailPiece; PreviewIn.rail_piece_track = 0; break;
            case ETtdToolMode::RailEW: PreviewIn.kind = bDraggingTool ? NativePreviewKind::RailLine : NativePreviewKind::RailPiece; PreviewIn.rail_piece_track = 1; break;
            case ETtdToolMode::RailNE: PreviewIn.kind = bDraggingTool ? NativePreviewKind::RailLine : NativePreviewKind::RailPiece; PreviewIn.rail_piece_track = 2; break;
            case ETtdToolMode::RailNW: PreviewIn.kind = bDraggingTool ? NativePreviewKind::RailLine : NativePreviewKind::RailPiece; PreviewIn.rail_piece_track = 3; break;
            case ETtdToolMode::RailLeft: PreviewIn.kind = bDraggingTool ? NativePreviewKind::RailLine : NativePreviewKind::RailPiece; PreviewIn.rail_piece_track = 4; break;
            case ETtdToolMode::RailRight: PreviewIn.kind = bDraggingTool ? NativePreviewKind::RailLine : NativePreviewKind::RailPiece; PreviewIn.rail_piece_track = 5; break;
            case ETtdToolMode::AutoRail:
            case ETtdToolMode::Signal:
                PreviewIn.kind = NativePreviewKind::RailLine;
                break;
            case ETtdToolMode::BuildRoad:
                PreviewIn.kind = NativePreviewKind::RoadLine;
                break;
            case ETtdToolMode::Station:
                PreviewIn.kind = NativePreviewKind::RailStation;
                break;
            case ETtdToolMode::Depot:
            case ETtdToolMode::RoadDepot:
            case ETtdToolMode::BusStop:
            case ETtdToolMode::TruckStop:
            case ETtdToolMode::Dock:
                PreviewIn.kind = NativePreviewKind::DirectionalFacility;
                break;
            case ETtdToolMode::ShipDepot:
                PreviewIn.kind = NativePreviewKind::ShipDepot;
                break;
            case ETtdToolMode::BuildAirport:
                PreviewIn.kind = NativePreviewKind::Airport;
                break;
            case ETtdToolMode::BuildHQ:
                PreviewIn.kind = NativePreviewKind::ObjectFootprint;
                PreviewIn.object_width = 2;
                PreviewIn.object_height = 2;
                break;
            case ETtdToolMode::BuildEditorObject:
                PreviewIn.kind = NativePreviewKind::ObjectFootprint;
                break;
            case ETtdToolMode::BridgeRail:
            case ETtdToolMode::BridgeRoad:
                PreviewIn.kind = NativePreviewKind::BridgeSpan;
                break;
            case ETtdToolMode::LevelLand:
            case ETtdToolMode::BuyLand:
            case ETtdToolMode::PlantTrees:
            case ETtdToolMode::Dynamite:
            case ETtdToolMode::ConvertRail:
            case ETtdToolMode::ConvertRoad:
            case ETtdToolMode::BuildCanal:
            case ETtdToolMode::BuildSea:
            case ETtdToolMode::BuildRiver:
                PreviewIn.kind = NativePreviewKind::AreaRect;
                break;
            default:
                PreviewIn.kind = NativePreviewKind::SingleTile;
                break;
        }

        NativePlacementPreviewResult Preview = ComputeNativePlacementPreview(PreviewIn);
        // Immediate client-side terrain-class cue (e.g., land tool hovering water, or water tool hovering dry land)
        // while still keeping Selection (cyan) distinct from ConfirmedInvalid (red).
        const bool bLandOnlyTool =
            ToolMode == ETtdToolMode::RailNS || ToolMode == ETtdToolMode::RailEW ||
            ToolMode == ETtdToolMode::RailNE || ToolMode == ETtdToolMode::RailNW ||
            ToolMode == ETtdToolMode::RailLeft || ToolMode == ETtdToolMode::RailRight ||
            ToolMode == ETtdToolMode::AutoRail || ToolMode == ETtdToolMode::Depot ||
            ToolMode == ETtdToolMode::Station || ToolMode == ETtdToolMode::BuildRoad ||
            ToolMode == ETtdToolMode::RoadDepot || ToolMode == ETtdToolMode::BusStop ||
            ToolMode == ETtdToolMode::TruckStop || ToolMode == ETtdToolMode::BuildAirport ||
            ToolMode == ETtdToolMode::TunnelRail || ToolMode == ETtdToolMode::TunnelRoad ||
            ToolMode == ETtdToolMode::FoundTown || ToolMode == ETtdToolMode::BuildIndustry ||
            ToolMode == ETtdToolMode::BuildEditorObject || ToolMode == ETtdToolMode::BuildHQ ||
            ToolMode == ETtdToolMode::BuildRoadWaypoint;
        if (Preview.in_bounds && !PreviewIn.remove_mode && (bLandOnlyTool || ToolMode == ETtdToolMode::ShipDepot || ToolMode == ETtdToolMode::Dock || ToolMode == ETtdToolMode::BuildBuoy))
        {
            const auto& SnapTiles = WorldActor->GetNativeOpenTTDSnapshot().Tiles;
            const int32 NumSnapTiles = SnapTiles.Num();
            if (NumSnapTiles > 0)
            {
                const Ttd3dBridge::TileRecord* Begin = SnapTiles.GetData();
                const Ttd3dBridge::TileRecord* End = Begin + NumSnapTiles;
                auto FindSnapTile = [Begin, End](int32 X, int32 Y) -> const Ttd3dBridge::TileRecord*
                {
                    const NativePreviewTile Key{ X, Y };
                    const Ttd3dBridge::TileRecord* It = std::lower_bound(Begin, End, Key,
                        [](const Ttd3dBridge::TileRecord& Rec, const NativePreviewTile& K)
                        {
                            return Rec.y != K.y ? Rec.y < K.y : Rec.x < K.x;
                        });
                    return (It != End && It->x == X && It->y == Y) ? It : nullptr;
                };
                {
                    for (const NativePreviewTile& PT : Preview.tiles)
                    {
                        const Ttd3dBridge::TileRecord* It = FindSnapTile(PT.x, PT.y);
                        if (!It) continue;
                        const bool bIsWater = It->tile_type == 6;
                        if ((bLandOnlyTool && bIsWater) || ((ToolMode == ETtdToolMode::ShipDepot || ToolMode == ETtdToolMode::BuildBuoy) && !bIsWater))
                        {
                            Preview.color = NativePreviewColorKind::ConfirmedInvalid;
                            break;
                        }
                    }
                }
            }
        }
        if (ToolMode == ETtdToolMode::Dock && !PreviewIn.remove_mode)
        {
            const auto& Dock = WorldActor->GetNativeDockPreview();
            Preview.color = NativePreviewColorKind::Selection;
            if (Dock.Matches(HoveredTile.x, HoveredTile.y, WorldActor->GetNativeOpenTTDSnapshot().MapGeneration,
                    WorldActor->GetNativeOpenTTDServerEpoch()) && Dock.Resolved)
            {
                Preview.color = Dock.Valid ? NativePreviewColorKind::ConfirmedValid : NativePreviewColorKind::ConfirmedInvalid;
                if (Dock.Valid) {
                    Preview.tiles.clear();
                    Preview.tiles.push_back({Dock.ShoreX, Dock.ShoreY});
                    Preview.tiles.push_back({Dock.WaterX, Dock.WaterY});
                    Center = WorldActor->TileToWorldCenter({Dock.ShoreX, Dock.ShoreY, 0});
                }
            }
        }
        // P1.10: Populate OpenTTD station catchment-area tiles for all 4 station types
        // (Rail Station: 4, Bus/Truck Stop Road & Tram: 3, Ship Dock: 5, Airport: 4..6).
        if (!PreviewIn.remove_mode && !Preview.tiles.empty())
        {
            int32 CatchmentRadius = 0;
            if (ToolMode == ETtdToolMode::Station) CatchmentRadius = 4;
            else if (ToolMode == ETtdToolMode::BusStop || ToolMode == ETtdToolMode::TruckStop) CatchmentRadius = 3;
            else if (ToolMode == ETtdToolMode::Dock) CatchmentRadius = 5;
            else if (ToolMode == ETtdToolMode::BuildAirport) CatchmentRadius = NativeAirportCatchmentRadius(PreviewIn.airport_type);
            if (CatchmentRadius > 0)
            {
                PopulateNativeCatchmentTiles(Preview, CatchmentRadius, PreviewIn.map_width, PreviewIn.map_height);
            }
        }
        // Render the authoritative 3D footprint frame + direction arrow directly on
        // ATtdGameWorldActor's visible UProceduralMeshComponent (CookedVertexColorMat),
        // avoiding APlayerController's default bHidden=true actor flag in Shipping.
        WorldActor->UpdateNativePreviewOverlay(Preview, HoveredTile, true);

        FLinearColor PreviewColor(0.20f, 0.78f, 1.0f); // Selection (cyan)
        if (Preview.color == NativePreviewColorKind::Remove) PreviewColor = FLinearColor(0.95f, 0.25f, 0.15f);
        else if (Preview.color == NativePreviewColorKind::Quote) PreviewColor = FLinearColor(1.0f, 0.80f, 0.18f);
        else if (Preview.color == NativePreviewColorKind::ConfirmedValid) PreviewColor = FLinearColor(0.15f, 0.95f, 0.45f);
        else if (Preview.color == NativePreviewColorKind::ConfirmedInvalid) PreviewColor = FLinearColor(0.95f, 0.18f, 0.18f);

        if (HoverCursorMesh)
        {
            HoverCursorMesh->SetWorldLocation(Center + FVector(0.0f, 0.0f, 34.0f));
            HoverCursorMesh->SetVisibility(true);
            if (HoverCursorMat)
            {
                HoverCursorMat->SetVectorParameterValue(TEXT("GhostColor"), PreviewColor);
                HoverCursorMat->SetVectorParameterValue(TEXT("Color"), PreviewColor);
            }
        }

        if (DragPreviewInstances)
        {
            DragPreviewInstances->ClearInstances();
            if (Preview.tiles.size() > 1 || ToolMode != ETtdToolMode::Inspect)
            {
                if (DragPreviewMat)
                {
                    DragPreviewMat->SetVectorParameterValue(TEXT("GhostColor"), PreviewColor);
                }
                for (const NativePreviewTile& PT : Preview.tiles)
                {
                    const FVector TilePos = WorldActor->TileToWorldCenter({PT.x, PT.y, 0}) + FVector(0.0f, 0.0f, 28.0f);
                    DragPreviewInstances->AddInstance(FTransform(FRotator::ZeroRotator, TilePos, FVector(9.4f, 9.4f, 0.28f)), true);
                }
                DragPreviewInstances->MarkRenderStateDirty();
                DragPreviewInstances->SetVisibility(true);
            }
            else
            {
                DragPreviewInstances->SetVisibility(false);
            }
        }

        UStaticMesh* PreviewMesh = WorldActor->GetPreviewMeshForTool(static_cast<uint8>(ToolMode));
        if (PlacementGhostMesh && PreviewMesh && !bRemoveMode)
        {
            if (PlacementGhostMesh->GetStaticMesh() != PreviewMesh)
            {
                PlacementGhostMesh->SetStaticMesh(PreviewMesh);
            }
            if (PlacementGhostMat)
            {
                PlacementGhostMat->SetVectorParameterValue(TEXT("GhostColor"), PreviewColor);
                PlacementGhostMesh->SetMaterial(0, PlacementGhostMat);
            }
            const float NativeYaw = (ToolMode == ETtdToolMode::ShipDepot)
                ? (GetNativeShipDepotAxis() == 0 ? 0.0f : 90.0f)
                : ttd3d::presentation::NativeDiagDirectionToUnrealYawDegrees(GetNativeDepotDirection());
            PlacementGhostMesh->SetWorldLocation(Center);
            PlacementGhostMesh->SetWorldRotation(FRotator(0.0f, NativeYaw, 0.0f));
            PlacementGhostMesh->SetVisibility(true);
        }
        else if (PlacementGhostMesh)
        {
            PlacementGhostMesh->SetVisibility(false);
        }

        if (FacingArrowMesh && Preview.has_direction_arrow)
        {
            const FVector ArrowDir = FVector(static_cast<float>(Preview.arrow_dx), static_cast<float>(Preview.arrow_dy), 0.0f).GetSafeNormal();
            const float ArrowYaw = FMath::RadiansToDegrees(FMath::Atan2(ArrowDir.Y, ArrowDir.X));
            FacingArrowMesh->SetWorldLocation(Center + ArrowDir * 520.0f + FVector(0.0f, 0.0f, 200.0f));
            FacingArrowMesh->SetWorldRotation(FRotator(-90.0f, ArrowYaw, 0.0f));
            FacingArrowMesh->SetVisibility(true);
        }
        else if (FacingArrowMesh)
        {
            FacingArrowMesh->SetVisibility(false);
        }
        return;
    }

    const bool bRequiresOffRoad = (ToolMode == ETtdToolMode::Depot || ToolMode == ETtdToolMode::RoadDepot ||
                                   ToolMode == ETtdToolMode::Station || ToolMode == ETtdToolMode::BusStop ||
                                   ToolMode == ETtdToolMode::TruckStop || ToolMode == ETtdToolMode::BuildHQ);
    const bool bBuildingTool = bRequiresOffRoad || (ToolMode == ETtdToolMode::PlantTrees);
    const bool bRoadBlocked = bRequiresOffRoad && WorldActor->HasRoadAtTile(HoveredTile);
    const bool bBuildingConflict = bBuildingTool && WorldActor->HasAnyBuildingAtTile(HoveredTile);
    const bool bRoadConflict = !bRemoveMode && (ToolMode == ETtdToolMode::BuildRoad) &&
                               !WorldActor->CanBuildRoadOnTile(HoveredTile);
    bool bRailConflict = false;
    if (!bRemoveMode)
    {
        if (ToolMode == ETtdToolMode::RailNS || ToolMode == ETtdToolMode::RailNE ||
            ToolMode == ETtdToolMode::RailEW || ToolMode == ETtdToolMode::RailNW)
        {
            ttd3d::sim::Direction Dir = ttd3d::sim::Direction::S;
            if (ToolMode == ETtdToolMode::RailNE) Dir = ttd3d::sim::Direction::NE;
            else if (ToolMode == ETtdToolMode::RailEW) Dir = ttd3d::sim::Direction::E;
            else if (ToolMode == ETtdToolMode::RailNW) Dir = ttd3d::sim::Direction::NW;
            const auto Delta = ttd3d::sim::DirectionDelta(Dir);
            const ttd3d::sim::TileCoord NextTile{HoveredTile.x + Delta.x, HoveredTile.y + Delta.y, 0};
            bRailConflict = !WorldActor->CanBuildRailOnTile(HoveredTile, NextTile);
        }
        else if (ToolMode == ETtdToolMode::AutoRail)
        {
            bRailConflict = WorldActor->HasAnyBuildingAtTile(HoveredTile);
        }
    }
    const bool bBuildable = WorldActor->IsTileBuildable(HoveredTile) &&
                            !bRoadBlocked && !bBuildingConflict && !bRoadConflict && !bRailConflict;
    FLinearColor Col = bBuildable ? FLinearColor(0.15f, 0.95f, 0.45f) : FLinearColor(0.95f, 0.20f, 0.20f);
    if (bRemoveMode || ToolMode == ETtdToolMode::Dynamite)
    {
        Col = FLinearColor(0.95f, 0.25f, 0.15f);
    }
    else if (bDraggingTool)
    {
        Col = FLinearColor(0.20f, 0.78f, 1.0f);
    }

    if (HoverCursorMesh)
    {
        HoverCursorMesh->SetWorldLocation(Center + FVector(0.0f, 0.0f, 26.0f));
        HoverCursorMesh->SetVisibility(true);
        if (HoverCursorMat)
        {
            HoverCursorMat->SetVectorParameterValue(TEXT("GhostColor"), Col);
            HoverCursorMat->SetVectorParameterValue(TEXT("Color"), Col);
        }
    }

    // 3D Placement Ghost Mesh + Facing Direction Arrow
    const float YawDeg = FMath::RadiansToDegrees(ttd3d::presentation::DirectionToYawRad(PlacementFacing));
    UStaticMesh* PreviewMesh = WorldActor->GetPreviewMeshForTool(static_cast<uint8>(ToolMode));
    if (PlacementGhostMesh && PreviewMesh && !bRemoveMode)
    {
        if (PlacementGhostMesh->GetStaticMesh() != PreviewMesh)
        {
            PlacementGhostMesh->SetStaticMesh(PreviewMesh);
        }
        if (PlacementGhostMat)
        {
            PlacementGhostMat->SetVectorParameterValue(TEXT("GhostColor"), Col);
            PlacementGhostMesh->SetMaterial(0, PlacementGhostMat);
        }
        FVector Offset = FVector::ZeroVector;
        if (ToolMode == ETtdToolMode::Station) Offset = FVector(0.0f, 340.0f, 0.0f);
        else if (ToolMode == ETtdToolMode::Signal) Offset = FVector(160.0f, -220.0f, 0.0f);
        PlacementGhostMesh->SetWorldLocation(Center + Offset);
        PlacementGhostMesh->SetWorldRotation(FRotator(0.0f, YawDeg, 0.0f));
        PlacementGhostMesh->SetVisibility(true);

        const bool bDirectionalTool = (ToolMode == ETtdToolMode::Depot || ToolMode == ETtdToolMode::RoadDepot ||
                                       ToolMode == ETtdToolMode::Station || ToolMode == ETtdToolMode::Signal);
        if (FacingArrowMesh && bDirectionalTool)
        {
            const float YawRad = FMath::DegreesToRadians(YawDeg);
            const FVector ForwardDir(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.0f);
            FacingArrowMesh->SetWorldLocation(Center + ForwardDir * 680.0f + FVector(0.0f, 0.0f, 180.0f));
            // UE5 Cone points +Z by default; Pitch -90 rotates +Z to +X (aligned with YawDeg)
            FacingArrowMesh->SetWorldRotation(FRotator(-90.0f, YawDeg, 0.0f));
            FacingArrowMesh->SetVisibility(true);
        }
        else if (FacingArrowMesh)
        {
            FacingArrowMesh->SetVisibility(false);
        }
    }
    else
    {
        if (PlacementGhostMesh) PlacementGhostMesh->SetVisibility(false);
        if (FacingArrowMesh) FacingArrowMesh->SetVisibility(false);
    }

    // Dragged Route / Area Footprint Shadows
    if (DragPreviewInstances)
    {
        DragPreviewInstances->ClearInstances();
        if (bDraggingTool)
        {
            if (DragPreviewMat)
            {
                const FLinearColor DragCol = bRemoveMode
                    ? FLinearColor(0.95f, 0.25f, 0.15f, 1.0f)
                    : FLinearColor(0.20f, 0.78f, 1.0f, 1.0f);
                DragPreviewMat->SetVectorParameterValue(TEXT("GhostColor"), DragCol);
            }

            auto add_drag_tile = [&](ttd3d::sim::TileCoord T)
            {
                const FVector TC = WorldActor->TileToWorldCenter(T);
                DragPreviewInstances->AddInstance(
                    FTransform(FRotator::ZeroRotator, TC + FVector(0.0f, 0.0f, 18.0f), FVector(15.2f, 15.2f, 0.14f)),
                    false);
            };

            if (ToolMode == ETtdToolMode::LevelLand)
            {
                const int32 MinX = FMath::Min(DragStartTile.x, HoveredTile.x);
                const int32 MaxX = FMath::Max(DragStartTile.x, HoveredTile.x);
                const int32 MinY = FMath::Min(DragStartTile.y, HoveredTile.y);
                const int32 MaxY = FMath::Max(DragStartTile.y, HoveredTile.y);
                for (int32 y = MinY; y <= MaxY && (y - MinY) < 24; ++y)
                {
                    for (int32 x = MinX; x <= MaxX && (x - MinX) < 24; ++x)
                    {
                        add_drag_tile({x, y, 0});
                    }
                }
            }
            else if (ToolMode == ETtdToolMode::Waypoint && WorldActor->IsNativeOpenTTDViewActive())
            {
                const auto* StartTile = WorldActor->GetNativeOpenTTDSnapshot().Tiles.FindByPredicate([this](const auto& Tile)
                {
                    return Tile.x == DragStartTile.x && Tile.y == DragStartTile.y;
                });
                if (StartTile && (StartTile->rail_track_bits == 0x01 || StartTile->rail_track_bits == 0x02))
                {
                    const bool bXAxis = StartTile->rail_track_bits == 0x01;
                    const int32 EndCoordinate = bXAxis ? HoveredTile.y : HoveredTile.x;
                    const int32 StartCoordinate = bXAxis ? DragStartTile.y : DragStartTile.x;
                    const int32 Count = FMath::Clamp(FMath::Abs(EndCoordinate - StartCoordinate) + 1, 1, 64);
                    for (int32 Offset = 0; Offset < Count; ++Offset)
                    {
                        const int32 Coordinate = FMath::Min(EndCoordinate, StartCoordinate) + Offset;
                        add_drag_tile(bXAxis
                            ? ttd3d::sim::TileCoord{DragStartTile.x, Coordinate, 0}
                            : ttd3d::sim::TileCoord{Coordinate, DragStartTile.y, 0});
                    }
                }
            }
            else if (ToolMode == ETtdToolMode::Station && WorldActor->IsNativeOpenTTDViewActive())
            {
                const int32 MinX = FMath::Min(DragStartTile.x, HoveredTile.x);
                const int32 MaxX = FMath::Max(DragStartTile.x, HoveredTile.x);
                const int32 MinY = FMath::Min(DragStartTile.y, HoveredTile.y);
                const int32 MaxY = FMath::Max(DragStartTile.y, HoveredTile.y);
                const int32 LengthX = MaxX - MinX + 1;
                const int32 LengthY = MaxY - MinY + 1;
                const float TileSize = WorldActor->GetWorldScaleConfig().tile_size_cm;
                const FVector GroundCenter = WorldActor->TileToWorldCenter({MinX + (LengthX - 1) / 2, MinY + (LengthY - 1) / 2, 0});
                const FVector StationFootprintCenter(GroundCenter.X + (LengthX % 2 == 0 ? TileSize * 0.5f : 0.0f),
                    GroundCenter.Y + (LengthY % 2 == 0 ? TileSize * 0.5f : 0.0f), GroundCenter.Z + 18.0f);
                DragPreviewInstances->AddInstance(FTransform(FRotator::ZeroRotator, StationFootprintCenter,
                    FVector(LengthX * TileSize / 100.0f, LengthY * TileSize / 100.0f, 0.14f)), false);
            }
            else if (ToolMode == ETtdToolMode::AutoRail || ToolMode == ETtdToolMode::BuildRoad || ToolMode == ETtdToolMode::Station)
            {
                ttd3d::sim::TileCoord Cur = DragStartTile;
                ttd3d::sim::TileCoord DragEnd = HoveredTile;
                if ((ToolMode == ETtdToolMode::BuildRoad || ToolMode == ETtdToolMode::Station) && WorldActor->IsNativeOpenTTDViewActive())
                {
                    const uint8 Axis = ToolMode == ETtdToolMode::Station
                        ? (FMath::Abs(DragEnd.x - DragStartTile.x) >= FMath::Abs(DragEnd.y - DragStartTile.y) ? 0 : 1)
                        : NativeRoadAxis;
                    if (Axis == 0) DragEnd.y = DragStartTile.y;
                    else DragEnd.x = DragStartTile.x;
                }
                add_drag_tile(Cur);
                int32 Guard = 0;
                if (ToolMode == ETtdToolMode::AutoRail &&
                    FMath::Abs(DragEnd.x - Cur.x) == FMath::Abs(DragEnd.y - Cur.y))
                {
                    const int32 Dx = (DragEnd.x > Cur.x) ? 1 : -1;
                    const int32 Dy = (DragEnd.y > Cur.y) ? 1 : -1;
                    while (Cur.x != DragEnd.x && ++Guard < 96)
                    {
                        Cur.x += Dx;
                        Cur.y += Dy;
                        add_drag_tile(Cur);
                    }
                }
                else
                {
                    while (Cur.x != DragEnd.x && ++Guard < 96)
                    {
                        Cur.x += (DragEnd.x > Cur.x) ? 1 : -1;
                        add_drag_tile(Cur);
                    }
                    while (Cur.y != DragEnd.y && ++Guard < 96)
                    {
                        Cur.y += (DragEnd.y > Cur.y) ? 1 : -1;
                        add_drag_tile(Cur);
                    }
                }
            }
            DragPreviewInstances->MarkRenderStateDirty();
            DragPreviewInstances->SetVisibility(true);
        }
        else
        {
            DragPreviewInstances->SetVisibility(false);
        }
    }
}

void ATtdPlayerController::FlushPressedKeys()
{
    Super::FlushPressedKeys();
    NativeMouseUpModifierCapture = {};
#if PLATFORM_WINDOWS
    if (PlacementPointerState) PlacementPointerState->Clear();
#endif
    bDraggingTool = false;
}

bool ATtdPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
    using EModifierKey = FTtdNativeMouseUpModifierCapture::EModifierKey;
    const bool bKeyDown = Params.Event == IE_Pressed || Params.Event == IE_Repeat;
    if (Params.Key == EKeys::LeftControl)
        NativeMouseUpModifierCapture.SetModifierKey(EModifierKey::LeftControl, bKeyDown);
    else if (Params.Key == EKeys::RightControl)
        NativeMouseUpModifierCapture.SetModifierKey(EModifierKey::RightControl, bKeyDown);
    else if (Params.Key == EKeys::LeftShift)
        NativeMouseUpModifierCapture.SetModifierKey(EModifierKey::LeftShift, bKeyDown);
    else if (Params.Key == EKeys::RightShift)
        NativeMouseUpModifierCapture.SetModifierKey(EModifierKey::RightShift, bKeyDown);

    if (Params.Key == EKeys::LeftMouseButton)
    {
        // FSceneViewport snapshots the pointer event before dispatch. Live
        // platform state may already reflect the following key release.
        const bool bHasSlate = FSlateApplication::IsInitialized();
        const FModifierKeysState Modifiers = bHasSlate
            ? FSlateApplication::Get().GetModifierKeys() : FModifierKeysState();
        bool bShift = Modifiers.IsShiftDown() || (Params.Viewport &&
            (Params.Viewport->KeyState(EKeys::LeftShift) || Params.Viewport->KeyState(EKeys::RightShift)));
#if PLATFORM_WINDOWS
        if (PlacementPointerState && (Params.Event == IE_Pressed || Params.Event == IE_DoubleClick || Params.Event == IE_Released))
            bShift |= PlacementPointerState->ConsumeShift(Params.Event == IE_Released);
#endif
        if (Params.Event == IE_Pressed)
        {
            NativeMouseUpModifierCapture.OnLeftMouseButtonPressed(bShift);
        }
        else if (Params.Event == IE_DoubleClick)
        {
            NativeMouseUpModifierCapture.OnLeftMouseButtonDoubleClick(bShift);
        }
        else if (Params.Event == IE_Released)
        {
            const bool bControl = bHasSlate ? Modifiers.IsControlDown()
                : (IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl));
            NativeMouseUpModifierCapture.OnLeftMouseButtonReleased(
                bHasSlate || bShift, bControl, bShift);
        }
    }

    // Read the modifiers during dispatch, before a queued release can reach PlayerTick.
    if ((Params.Event == IE_Pressed || Params.Event == IE_Repeat) && FSlateApplication::IsInitialized() &&
        HandleNativeTransparencyKey(Params.Key, FSlateApplication::Get().GetModifierKeys(), Params.Event == IE_Repeat))
    {
        return true;
    }
    return Super::InputKey(Params);
}

void ATtdPlayerController::MarkNativeEscapeConsumedBySlate()
{
    NativeHotkeyFence.MarkEscapeConsumedBySlate();
}

ttd3d::presentation::NativeHotkeyContext ATtdPlayerController::BuildNativeHotkeyContext(
    const ATtdGameWorldActor* WorldActor) const
{
    ttd3d::presentation::NativeHotkeyContext Context;
    if (WorldActor)
    {
        const auto& Snapshot = WorldActor->GetNativeOpenTTDSnapshot();
        Context.native_game_mode = Snapshot.NativeGameMode;
        Context.has_runtime_state = WorldActor->HasNativeRuntimeStateForCurrentSession();
        Context.company_valid = Snapshot.bCompanyValid;
        Context.error_presentation_active = WorldActor->HasActiveNativeErrorPresentation();
    }
    Context.text_entry_focused = IsSlateTextEntryFocused();
    Context.quit_confirmation_modal_active = bQuitConfirmationModalActive;
    Context.active_slate_modal_window =
        FSlateApplication::IsInitialized() && FSlateApplication::Get().GetActiveModalWindow().IsValid();
    Context.join_picker_window_open = NativeRailStationJoinPickerWindow.IsValid();
    Context.game_menu_open = bShowGameMenu;
    Context.high_score_table_open = bShowHighScoreTable;
    Context.save_load_window_open = bShowNativeSaveLoadWindow;
    Context.options_window_open = bShowOptionsWindow;
    Context.newgrf_manager_open = bShowNativeNewGRFManager;
    Context.transparency_toolbar_open = bShowNativeTransparencyToolbar;
    Context.dragging_tool = bDraggingTool;
    switch (ToolMode)
    {
        case ETtdToolMode::Inspect: Context.tool_state = ttd3d::presentation::NativeHotkeyToolState::Inspect; break;
        case ETtdToolMode::Signal: Context.tool_state = ttd3d::presentation::NativeHotkeyToolState::Signal; break;
        case ETtdToolMode::BridgeRail: Context.tool_state = ttd3d::presentation::NativeHotkeyToolState::BridgeRail; break;
        case ETtdToolMode::BridgeRoad: Context.tool_state = ttd3d::presentation::NativeHotkeyToolState::BridgeRoad; break;
        case ETtdToolMode::BuildIndustry: Context.tool_state = ttd3d::presentation::NativeHotkeyToolState::BuildIndustry; break;
        case ETtdToolMode::BuildEditorObject: Context.tool_state = ttd3d::presentation::NativeHotkeyToolState::BuildEditorObject; break;
        default: Context.tool_state = ttd3d::presentation::NativeHotkeyToolState::OtherPlacement; break;
    }
    Context.has_hover_tile = bHasHoverTile;
    Context.news_alert_visible = bShowNativeNewsAlert && !bShowNativeNewsWindow;
    return Context;
}

bool ATtdPlayerController::HandleNativeTransparencyKey(const FKey& Key, const FModifierKeysState& Modifiers, bool bIsRepeat)
{
    const bool bCtrl = Modifiers.IsControlDown();
    const bool bShift = Modifiers.IsShiftDown();
    if ((Key != EKeys::X && !bCtrl) || Modifiers.IsAltDown() || Modifiers.IsCommandDown())
    {
        return false;
    }
    ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor || !WorldActor->IsNativeOpenTTDViewActive()) return false;
    if (!ttd3d::presentation::CanHandleNativeTransparencyHotkey(BuildNativeHotkeyContext(WorldActor)))
    {
        return false;
    }

    if (Key == EKeys::X)
    {
        if (bIsRepeat) return true;
        if (bShift)
        {
            if (!bCtrl) RotatePlacementFacing();
        }
        else if (bCtrl)
        {
            bShowNativeTransparencyToolbar = !bShowNativeTransparencyToolbar;
        }
        else
        {
            WorldActor->ToggleUnlockedNativeTransparency();
        }
        return true;
    }

    static const FKey NumberKeys[] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five,
        EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine};
    for (const ETtdTransparencyCategory Category : TtdTransparencyCategories)
    {
        if (Key == NumberKeys[static_cast<uint8>(Category)])
        {
            if (!bIsRepeat)
                WorldActor->ChangeNativeTransparency(Category, bShift ? ETtdTransparencyAction::ToggleInvisibility
                    : ETtdTransparencyAction::ToggleTransparency);
            return true;
        }
    }
    return false;
}

void ATtdPlayerController::HandleOpenTtdHotkeys()
{
    if (ATtdGameWorldActor* NativeWorld = GetWorldActor(); NativeWorld && NativeWorld->IsNativeOpenTTDViewActive())
    {
        const bool bEscapeConsumedBySlate = NativeHotkeyFence.ConsumeEscapeFenceForTick();
        const ttd3d::presentation::NativeHotkeyModifiers Modifiers{
            IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl),
            IsInputKeyDown(EKeys::LeftAlt) || IsInputKeyDown(EKeys::RightAlt),
            IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift),
            IsInputKeyDown(EKeys::LeftCommand) || IsInputKeyDown(EKeys::RightCommand),
        };

        auto ExecuteHotkey = [this, NativeWorld, Modifiers, bEscapeConsumedBySlate](
            const FKey& UnrealKey, ttd3d::presentation::NativeHotkeyKey PolicyKey) -> bool
        {
            if (!WasInputKeyJustPressed(UnrealKey)) return false;
            const ttd3d::presentation::NativeHotkeyContext Context = BuildNativeHotkeyContext(NativeWorld);
            const ttd3d::presentation::NativeHotkeyAction Action =
                ttd3d::presentation::ResolveNativeHotkey(Context, PolicyKey, Modifiers, bEscapeConsumedBySlate);
            switch (Action)
            {
                case ttd3d::presentation::NativeHotkeyAction::None:
                    return false;
                case ttd3d::presentation::NativeHotkeyAction::DismissNewsAlert:
                    bShowNativeNewsAlert = false;
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::DismissErrorPresentation:
                    NativeWorld->DismissNativeErrorPresentation();
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::TogglePause:
                    NativeWorld->RequestNativePause(!NativeWorld->GetNativeOpenTTDSnapshot().bPaused);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::OpenFinancesWindow:
                    SetFinancesWindowVisible(true);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::OpenMapWindow:
                    SetNativeMapWindowVisible(true);
                    if (NativeWorld->GetNativeOpenTTDSnapshot().MapOverview.IsEmpty())
                        NativeWorld->RequestNativeMapOverview();
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::ToggleMapWindow:
                    SetNativeMapWindowVisible(!bShowNativeMapWindow);
                    if (bShowNativeMapWindow && NativeWorld->GetNativeOpenTTDSnapshot().MapOverview.IsEmpty())
                        NativeWorld->RequestNativeMapOverview();
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CenterCameraOnHoverTile:
                    if (ATtdCameraPawn* Cam = Cast<ATtdCameraPawn>(GetPawn()))
                        Cam->CenterOnWorldLocation(NativeWorld->TileToWorldCenter(HoveredTile));
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::FoundTown:
                    SetToolMode(ETtdToolMode::FoundTown);
                    NativeWorld->SetToast(TEXT("Found Town: click a clear tile. OpenTTD validates placement."));
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectEditorIndustry:
                    if (ToolMode == ETtdToolMode::BuildIndustry ||
                        !NativeWorld->GetNativeOpenTTDSnapshot().IndustryTypes.ContainsByPredicate(
                            [this](const auto& Entry) { return Entry.type == SelectedNativeIndustryType && (Entry.flags & 0x03) == 0x03; }))
                        CycleNativeIndustryType(1);
                    SetToolMode(ETtdToolMode::BuildIndustry);
                    NativeWorld->SetToast(FString::Printf(TEXT("Scenario Editor industry: %s"), *GetNativeIndustryTypeLabel()));
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CycleEditorIndustryLayout:
                    CycleNativeIndustryLayout(1);
                    NativeWorld->SetToast(FString::Printf(TEXT("Scenario Editor industry: %s"), *GetNativeIndustryLayoutLabel()));
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectEditorObject:
                    if (ToolMode != ETtdToolMode::BuildEditorObject || SelectedNativeEditorObject == UINT16_MAX)
                        CycleNativeEditorObject(1);
                    SetToolMode(ETtdToolMode::BuildEditorObject);
                    NativeWorld->SetToast(FString::Printf(TEXT("Scenario Editor object: %s"), *GetNativeEditorObjectLabel()));
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CycleEditorObjectView:
                    CycleNativeEditorObjectView(1);
                    NativeWorld->SetToast(FString::Printf(TEXT("Scenario Editor object view %u"), SelectedNativeEditorObjectView + 1));
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectRailNS:
                    SetToolMode(ETtdToolMode::RailNS);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectRailNE:
                    SetToolMode(ETtdToolMode::RailNE);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectRailEW:
                    SetToolMode(ETtdToolMode::RailEW);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectRailNW:
                    SetToolMode(ETtdToolMode::RailNW);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectRailLeft:
                    SetToolMode(ETtdToolMode::RailLeft);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectRailRight:
                    SetToolMode(ETtdToolMode::RailRight);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectDepot:
                    SetToolMode(ETtdToolMode::Depot);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectWaypoint:
                    SetToolMode(ETtdToolMode::Waypoint);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectStation:
                    SetToolMode(ETtdToolMode::Station);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectAutoRail:
                    SetToolMode(ETtdToolMode::AutoRail);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectOrCycleSignal:
                    if (ToolMode == ETtdToolMode::Signal)
                    {
                        NativeSignalType = static_cast<uint8>((NativeSignalType + 1) % 6);
                        static const TCHAR* SignalNames[] = {TEXT("Block"), TEXT("Entry"), TEXT("Exit"), TEXT("Combo"), TEXT("Path"), TEXT("Path one-way")};
                        NativeWorld->SetToast(FString::Printf(TEXT("Signal type: %s"), SignalNames[NativeSignalType]));
                    }
                    else
                    {
                        SetToolMode(ETtdToolMode::Signal);
                    }
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CycleSignalVariant:
                    NativeSignalVariant = static_cast<uint8>((NativeSignalVariant + 1) % 2);
                    NativeWorld->SetToast(NativeSignalVariant == 0 ? TEXT("Signal appearance: electric") : TEXT("Signal appearance: semaphore"));
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectBuildRoad:
                    SetToolMode(ETtdToolMode::BuildRoad);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CycleBridgeType:
                    SelectedNativeBridgeType = static_cast<uint8>((SelectedNativeBridgeType + 1) % 13);
                    NativeWorld->RequestNativeBridgeSpec(SelectedNativeBridgeType, ToolMode == ETtdToolMode::BridgeRoad);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectBuyTrain:
                    SetToolMode(ETtdToolMode::BuyTrain);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::SelectBuyRoadVehicle:
                    SetToolMode(ETtdToolMode::BuyRoadVehicle);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::ToggleRoadAxis:
                    NativeRoadAxis ^= 1;
                    SelectedDescription = NativeRoadAxis == 0 ? TEXT("Native road axis: X") : TEXT("Native road axis: Y");
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::ToggleRemoveMode:
                    ToggleRemoveMode();
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CloseSaveLoadWindow:
                    bShowNativeSaveLoadWindow = false;
                    if (ATtdGameWorldActor* WA = GetWorldActor()) WA->InvalidateFileLoadCheck();
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CloseOptionsWindow:
                    bShowOptionsWindow = false;
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CloseNewGRFManager:
                    bShowNativeNewGRFManager = false;
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CloseGameMenu:
                    bShowGameMenu = false;
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CancelActivePlacement:
                    bDraggingTool = false;
                    SetToolMode(ETtdToolMode::Inspect);
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::CloseTransparencyToolbar:
                    bShowNativeTransparencyToolbar = false;
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::ToggleGameMenu:
                    bShowGameMenu = !bShowGameMenu;
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::QuickSave:
                    NativeWorld->QuickSave();
                    return true;
                case ttd3d::presentation::NativeHotkeyAction::QuickLoad:
                    NativeWorld->QuickLoad();
                    return true;
            }
            return false;
        };

        using PolicyKey = ttd3d::presentation::NativeHotkeyKey;
        ExecuteHotkey(EKeys::E, PolicyKey::E);
        ExecuteHotkey(EKeys::G, PolicyKey::G);
        ExecuteHotkey(EKeys::L, PolicyKey::L);
        ExecuteHotkey(EKeys::O, PolicyKey::O);
        ExecuteHotkey(EKeys::M, PolicyKey::M);
        ExecuteHotkey(EKeys::One, PolicyKey::One);
        ExecuteHotkey(EKeys::Two, PolicyKey::Two);
        ExecuteHotkey(EKeys::Three, PolicyKey::Three);
        ExecuteHotkey(EKeys::Four, PolicyKey::Four);
        ExecuteHotkey(EKeys::Five, PolicyKey::Five);
        ExecuteHotkey(EKeys::Six, PolicyKey::Six);
        ExecuteHotkey(EKeys::Seven, PolicyKey::Seven);
        ExecuteHotkey(EKeys::Eight, PolicyKey::Eight);
        ExecuteHotkey(EKeys::Nine, PolicyKey::Nine);
        ExecuteHotkey(EKeys::A, PolicyKey::A);
        ExecuteHotkey(EKeys::S, PolicyKey::S);
        ExecuteHotkey(EKeys::B, PolicyKey::B);
        ExecuteHotkey(EKeys::T, PolicyKey::T);
        ExecuteHotkey(EKeys::U, PolicyKey::U);
        ExecuteHotkey(EKeys::V, PolicyKey::V);
        ExecuteHotkey(EKeys::R, PolicyKey::R);
        ExecuteHotkey(EKeys::Escape, PolicyKey::Escape);
        ExecuteHotkey(EKeys::C, PolicyKey::C);
        ExecuteHotkey(EKeys::SpaceBar, PolicyKey::Space);
        ExecuteHotkey(EKeys::F4, PolicyKey::F4);
        ExecuteHotkey(EKeys::F5, PolicyKey::F5);
        ExecuteHotkey(EKeys::F8, PolicyKey::F8);
        ExecuteHotkey(EKeys::F9, PolicyKey::F9);
        if (!ExecuteHotkey(EKeys::F1, PolicyKey::F1))
            ExecuteHotkey(EKeys::Pause, PolicyKey::Pause);
        return;
    }

    // Exact OpenTTD Rail Toolbar hotkeys
    if (WasInputKeyJustPressed(EKeys::One)) SetToolMode(ETtdToolMode::RailNS);
    if (WasInputKeyJustPressed(EKeys::Two)) SetToolMode(ETtdToolMode::RailNE);
    if (WasInputKeyJustPressed(EKeys::Three)) SetToolMode(ETtdToolMode::RailEW);
    if (WasInputKeyJustPressed(EKeys::Four)) SetToolMode(ETtdToolMode::RailNW);
    if (WasInputKeyJustPressed(EKeys::Five) || WasInputKeyJustPressed(EKeys::A)) SetToolMode(ETtdToolMode::AutoRail);
    if (WasInputKeyJustPressed(EKeys::Six) || WasInputKeyJustPressed(EKeys::D)) SetToolMode(ETtdToolMode::Dynamite);
    if (WasInputKeyJustPressed(EKeys::Seven)) SetToolMode(ETtdToolMode::Depot);
    if (WasInputKeyJustPressed(EKeys::Eight)) SetToolMode(ETtdToolMode::Waypoint);
    if (WasInputKeyJustPressed(EKeys::Nine)) SetToolMode(ETtdToolMode::Station);
    if (WasInputKeyJustPressed(EKeys::S)) SetToolMode(ETtdToolMode::Signal);
    if (WasInputKeyJustPressed(EKeys::R)) ToggleRemoveMode();

    // Exact OpenTTD Landscaping hotkeys
    if (WasInputKeyJustPressed(EKeys::Q)) SetToolMode(ETtdToolMode::LowerLand);
    if (WasInputKeyJustPressed(EKeys::W)) SetToolMode(ETtdToolMode::RaiseLand);
    if (WasInputKeyJustPressed(EKeys::E)) SetToolMode(ETtdToolMode::LevelLand);
    if (WasInputKeyJustPressed(EKeys::U))
    {
        if (ATtdGameWorldActor* World = GetWorldActor(); World && World->IsNativeOpenTTDViewActive())
            SetToolMode(ETtdToolMode::BuyLand);
    }
    if (WasInputKeyJustPressed(EKeys::I)) SetToolMode(ETtdToolMode::PlantTrees);

    // Global OpenTTD hotkeys
    if (WasInputKeyJustPressed(EKeys::B)) { bShowRoadToolbar = !bShowRoadToolbar; if (bShowRoadToolbar) SetToolMode(ETtdToolMode::BuildRoad); }
    if (WasInputKeyJustPressed(EKeys::H)) SetToolMode(ETtdToolMode::BuildHQ);
    if (WasInputKeyJustPressed(EKeys::F)) SetFinancesWindowVisible(!bShowFinancesWindow);
    if (WasInputKeyJustPressed(EKeys::N)) bShowNativeNewsWindow = !bShowNativeNewsWindow;
    if (WasInputKeyJustPressed(EKeys::X) &&
        !IsInputKeyDown(EKeys::LeftControl) && !IsInputKeyDown(EKeys::RightControl) &&
        !IsInputKeyDown(EKeys::LeftAlt) && !IsInputKeyDown(EKeys::RightAlt) &&
        !IsInputKeyDown(EKeys::LeftShift) && !IsInputKeyDown(EKeys::RightShift))
    {
        RotatePlacementFacing();
    }
    if (WasInputKeyJustPressed(EKeys::Delete)) CloseAllWindows();
    if (WasInputKeyJustPressed(EKeys::Escape))
    {
        if (bDraggingTool || ToolMode != ETtdToolMode::Inspect)
        {
            bDraggingTool = false;
            ToolMode = ETtdToolMode::Inspect;
        }
        else
        {
            bShowGameMenu = !bShowGameMenu;
        }
    }

    ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor) return;

    if (WasInputKeyJustPressed(EKeys::C) && bHasHoverTile)
    {
        if (ATtdCameraPawn* Cam = Cast<ATtdCameraPawn>(GetPawn()))
        {
            Cam->CenterOnWorldLocation(WorldActor->TileToWorldCenter(HoveredTile));
        }
    }
    if (WasInputKeyJustPressed(EKeys::SpaceBar) || WasInputKeyJustPressed(EKeys::F1))
    {
        if (WorldActor->IsNativeOpenTTDViewActive())
        {
            WorldActor->RequestNativePause(!WorldActor->GetNativeOpenTTDSnapshot().bPaused);
        }
        else
        {
            WorldActor->SetSimSpeed(WorldActor->GetSimSpeed() == 0 ? 1 : 0);
        }
    }
    if (WasInputKeyJustPressed(EKeys::Tab))
    {
        if (WorldActor->IsNativeOpenTTDViewActive())
        {
            WorldActor->RequestNativeFastForward(!WorldActor->GetNativeOpenTTDSnapshot().bFastForward);
        }
        else
        {
            WorldActor->SetSimSpeed(WorldActor->GetSimSpeed() >= 4 ? 1 : 4);
        }
    }
    if (WasInputKeyJustPressed(EKeys::F5))
    {
        WorldActor->QuickSave();
    }
    if (WasInputKeyJustPressed(EKeys::F9))
    {
        WorldActor->QuickLoad();
    }
}

void ATtdPlayerController::TryAppendNativeStationOrder(ATtdGameWorldActor* WorldActor, uint32 VehicleId, uint32 StationId)
{
    if (!WorldActor) return;
    if (!WorldActor->OnNativeStationOrderComplete)
    {
        TWeakObjectPtr<ATtdPlayerController> WeakThis(this);
        TWeakObjectPtr<ATtdGameWorldActor> WeakWorld(WorldActor);
        WorldActor->OnNativeStationOrderComplete = [WeakThis, WeakWorld](uint64 CompletedReqId, bool bSucceeded)
        {
            if (ATtdPlayerController* Self = WeakThis.Get())
            {
                const uint32 Serial = WeakWorld.IsValid() ? WeakWorld->GetNativeFleetSnapshotSerial() : 0;
                Self->NativeOrderGuard.OnCommandResult(CompletedReqId, bSucceeded, Serial);
            }
        };
    }

    const auto& Snapshot = WorldActor->GetNativeOpenTTDSnapshot();
    const auto* Detail = Snapshot.VehicleDetails.FindByPredicate([VehicleId](const auto& Entry) { return Entry.id == VehicleId; });
    if (!Detail)
    {
        WorldActor->SetToast(TEXT("Waiting for vehicle orders to refresh. Try again."));
        return;
    }

    const auto Decision = NativeOrderGuard.TryBeginInsert(
        WorldActor->GetNativeOpenTTDServerEpoch(),
        Snapshot.MapGeneration,
        VehicleId,
        StationId,
        Detail->manual_order_count,
        WorldActor->GetNativeFleetSnapshotSerial(),
        Snapshot.bVehicleOrdersTruncated);

    if (!Decision.allowed)
    {
        WorldActor->SetToast(Decision.order_list_full
            ? TEXT("This vehicle has too many orders to add another.")
            : TEXT("Waiting for the previous order to be acknowledged. Try again."));
        return;
    }

    if (!WorldActor->RequestNativeStationOrder(VehicleId, StationId, Decision.order_index, Decision.request_id))
    {
        NativeOrderGuard.CancelRequest(Decision.request_id);
    }
}

void ATtdPlayerController::HandleLeftPressed()
{
    const bool bPressShift = NativeMouseUpModifierCapture.ConsumePressShift(
        IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift));
    if (bShowGameMenu) return;
    ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor) return;
    if (WorldActor->IsNativeOpenTTDViewActive() && ToolMode == ETtdToolMode::Inspect)
    {
        if (const auto* GameHud = Cast<ATtdGameHud>(GetHUD()))
        {
            // Native town signs are clickable only in the ordinary inspect tool.
            // Construction/removal, active Slate modals, and text entry retain
            // their normal input paths.
            if (!bRemoveMode && !bDraggingTool && !bQuitConfirmationModalActive && !IsSlateTextEntryFocused() &&
                FSlateApplication::IsInitialized() && !FSlateApplication::Get().GetActiveModalWindow().IsValid())
            {
                FVector2D Mouse;
                uint8 LabelKind = 0;
                uint32 LabelEntityId = UINT32_MAX;
                if (GetMousePosition(Mouse.X, Mouse.Y) && GameHud->TryHitNativeStationWaypointLabel(Mouse,
                    WorldActor, WorldActor->GetNativeOpenTTDSnapshot().MapGeneration,
                    WorldActor->GetNativeOpenTTDServerEpoch(), LabelKind, LabelEntityId))
                {
                    if (LabelKind == static_cast<uint8>(Ttd3dBridge::EntityKind::Waypoint))
                    {
                        OpenNativeWaypointDetail(LabelEntityId, true);
                    }
                    else if (LabelKind == static_cast<uint8>(Ttd3dBridge::EntityKind::Industry))
                    {
                        OpenNativeIndustryDetail(LabelEntityId, false);
                    }
                    else if (LabelKind == static_cast<uint8>(Ttd3dBridge::EntityKind::Station))
                    {
                        CloseNativeTownDetail();
                        OpenNativeTownId = -1;
                        OpenNativeIndustryId = -1;
                        OpenNativeWaypointId = -1;
                        OpenStationId = static_cast<int32>(LabelEntityId);
                        SelectedNativeEntityKind = LabelKind;
                        SelectedNativeEntityId = LabelEntityId;
                        if (TSharedPtr<SWindow> Window = NativeWaypointWindow.Pin()) Window->RequestDestroyWindow();
                        NativeWaypointWindow.Reset();
                    }
                    return;
                }
                uint32 TownId = UINT32_MAX;
                if (GetMousePosition(Mouse.X, Mouse.Y) &&
                    GameHud->TryHitNativeTownViewportLabel(Mouse, WorldActor,
                        WorldActor->GetNativeOpenTTDSnapshot().MapGeneration,
                        WorldActor->GetNativeOpenTTDServerEpoch(), TownId))
                {
                    OpenNativeTownDetail(TownId, true);
                    return;
                }
                const uint32 SignId = GetMousePosition(Mouse.X, Mouse.Y)
                    ? GameHud->FindNativeMapSignAt(Mouse) : Ttd3dBridge::MAP_SIGN_NONE;
                if (SignId != Ttd3dBridge::MAP_SIGN_NONE)
                {
                    OpenNativeMapSignEditor(SignId);
                    return;
                }
            }
        }
    }
    if (!bHasHoverTile) return;

    if (WorldActor->IsNativeOpenTTDViewActive())
    {
        if (ToolMode == ETtdToolMode::PlaceMapSign)
        {
            if (WorldActor->RequestPlaceNativeMapSign(HoveredTile)) SetToolMode(ETtdToolMode::Inspect);
            return;
        }
        if (ToolMode == ETtdToolMode::TunnelRail || ToolMode == ETtdToolMode::TunnelRoad)
        {
            WorldActor->RequestNativeTunnel(HoveredTile, ToolMode == ETtdToolMode::TunnelRoad, SelectedNativeRailType, SelectedNativeRoadType, bPressShift);
            return;
        }
        if (ToolMode == ETtdToolMode::BuildHQ)
        {
            WorldActor->SetNativeHqYawDegrees(ttd3d::presentation::NativeDiagDirectionToUnrealYawDegrees(GetNativeDepotDirection()));
            WorldActor->BuildHqAtTile(HoveredTile);
            SetToolMode(ETtdToolMode::Inspect);
            return;
        }
        if (ToolMode == ETtdToolMode::Inspect)
        {
            SelectedDescription = WorldActor->GetNativeTileDescription(HoveredTile);
            OpenTrainId = -1;
            OpenRoadVehId = -1;
            OpenShipId = -1;
            OpenAircraftId = -1;
            InspectedForeignServiceId = -1;
            OpenStationId = -1;
            OpenNativeIndustryId = -1;
            const auto& Tiles = WorldActor->GetNativeOpenTTDSnapshot().Tiles;
            const auto* HoveredNativeTile = Tiles.FindByPredicate([this](const Ttd3dBridge::TileRecord& Tile)
            {
                return Tile.x == HoveredTile.x && Tile.y == HoveredTile.y;
            });
            if (HoveredNativeTile)
            {
                const uint8 DepotType = (HoveredNativeTile->feature_flags & 0x08) ? 0 :
                    (HoveredNativeTile->feature_flags & 0x10) ? 1 :
                    (HoveredNativeTile->tile_type == 6 && (HoveredNativeTile->reserved & 0x07) == 3) ? 2 : 0xFF;
                if (DepotType != 0xFF)
                {
                    const auto& Snapshot = WorldActor->GetNativeOpenTTDSnapshot();
                    if (!Snapshot.bCompanyValid || HoveredNativeTile->owner != Snapshot.LocalCompany)
                    {
                        WorldActor->SetToast(TEXT("Select one of your depots to buy vehicles."));
                        return;
                    }
                    CloseNativeTownDetail();
                    SetToolMode(DepotType == 0 ? ETtdToolMode::BuyTrain : DepotType == 1 ? ETtdToolMode::BuyRoadVehicle : ETtdToolMode::BuyShip);
                    SelectedNativeDepotTile = HoveredTile;
                    SelectedNativeDepotVehicleType = DepotType;
                    bHasSelectedNativeDepot = true;
                    return;
                }
            }
            const bool bIsWaypointTile = HoveredNativeTile &&
                (HoveredNativeTile->station_type == 6 || HoveredNativeTile->station_type == 7 || HoveredNativeTile->station_type == 8);
            const auto* StationTile = (HoveredNativeTile && HoveredNativeTile->station_type != 0xFF && !bIsWaypointTile)
                ? HoveredNativeTile : nullptr;
            if (bIsWaypointTile)
            {
                OpenNativeWaypointDetail(HoveredNativeTile->entity_id, false);
            }
            else if (StationTile)
            {
                CloseNativeTownDetail();
                OpenStationId = static_cast<int32>(StationTile->entity_id);
                const auto& Snapshot = WorldActor->GetNativeOpenTTDSnapshot();
                if (StationTile->station_type == 1 && Snapshot.bCompanyValid && StationTile->owner == Snapshot.LocalCompany)
                {
                    SelectedNativeDepotTile = HoveredTile;
                    SelectedNativeDepotVehicleType = 3;
                    bHasSelectedNativeDepot = true;
                }
                if (const auto* Station = WorldActor->GetNativeEntityDirectory().FindByPredicate([StationTile](const auto& Entity)
                    { return Entity.kind == 1 && Entity.id == StationTile->entity_id; }))
                {
                    SelectedNativeEntityKind = Station->kind;
                    SelectedNativeEntityId = Station->id;
                }
                else
                {
                    SelectedNativeEntityKind = 1;
                    SelectedNativeEntityId = StationTile->entity_id;
                    if (!WorldActor->IsNativeEntityDirectoryComplete()) WorldActor->RequestNativeEntityDirectory();
                }
            }
            else if (HoveredNativeTile && HoveredNativeTile->tile_type == 8)
            {
                OpenNativeIndustryDetail(HoveredNativeTile->entity_id, false);
                if (!WorldActor->IsNativeEntityDirectoryComplete()) WorldActor->RequestNativeEntityDirectory();
            }
            else if (HoveredNativeTile && HoveredNativeTile->tile_type == 3 && HoveredNativeTile->parent_id <= UINT16_MAX)
            {
                OpenNativeTownDetail(HoveredNativeTile->parent_id, false);
                if (!WorldActor->IsNativeEntityDirectoryComplete()) WorldActor->RequestNativeEntityDirectory();
            }
            else
            {
                CloseNativeTownDetail();
            }
            const auto& Fleet = WorldActor->GetNativeOpenTTDSnapshot();
            for (const Ttd3dBridge::VehicleRecord& Vehicle : Fleet.Vehicles)
            {
                if (Vehicle.x < 0 || Vehicle.y < 0 || Vehicle.vehicle_type > 3 ||
                    Vehicle.x / Ttd3dBridge::WORLD_UNITS_PER_TILE != HoveredTile.x ||
                    Vehicle.y / Ttd3dBridge::WORLD_UNITS_PER_TILE != HoveredTile.y) continue;
                // IsFrontEngine is only defined for ground vehicles. Ships and aircraft
                // identify their primary vehicle through the native details list.
                const bool bPrimary = Vehicle.vehicle_type <= 1 ? (Vehicle.role_flags & 0x01) != 0 :
                    Fleet.VehicleDetails.ContainsByPredicate([&Vehicle](const auto& D) { return D.id == Vehicle.id; });
                if (!bPrimary) continue;
                OpenNativeVehicleDetails(Vehicle.id, Vehicle.vehicle_type, Vehicle.owner);
                break;
            }
            return;
        }
        if (ToolMode == ETtdToolMode::PickOrderStation)
        {
            const int32 OrderVehicleId = OpenTrainId >= 0 ? OpenTrainId : OpenShipId >= 0 ? OpenShipId : OpenAircraftId;
            if (OrderVehicleId >= 0)
            {
                const auto* StationTile = WorldActor->GetNativeOpenTTDSnapshot().Tiles.FindByPredicate(
                    [this](const Ttd3dBridge::TileRecord& Tile)
                    {
                        return Tile.x == HoveredTile.x && Tile.y == HoveredTile.y && Tile.station_type != 0xFF &&
                            (OpenShipId < 0 || Tile.station_type == 5) &&
                            (OpenAircraftId < 0 || Tile.station_type == 1);
                    });
                if (StationTile)
                {
                    TryAppendNativeStationOrder(WorldActor, static_cast<uint32>(OrderVehicleId), StationTile->entity_id);
                }
            }
            return;
        }
        if (ToolMode == ETtdToolMode::PickRoadOrder)
        {
            if (OpenRoadVehId >= 0)
            {
                const auto* StationTile = WorldActor->GetNativeOpenTTDSnapshot().Tiles.FindByPredicate(
                    [this](const Ttd3dBridge::TileRecord& Tile)
                    {
                        return Tile.x == HoveredTile.x && Tile.y == HoveredTile.y && Tile.tile_type == 5 && Tile.station_type != 0xFF;
                    });
                if (StationTile)
                {
                    TryAppendNativeStationOrder(WorldActor, static_cast<uint32>(OpenRoadVehId), StationTile->entity_id);
                }
            }
            return;
        }
        if (ToolMode == ETtdToolMode::Signal)
        {
            bDraggingTool = true;
            DragStartTile = HoveredTile;
            return;
        }

        if (ToolMode == ETtdToolMode::RaiseLand || ToolMode == ETtdToolMode::LowerLand)
        {
            const FVector Center = WorldActor->TileToWorldCenter(HoveredTile);
            const float LocalX = HoveredWorldPoint.X - Center.X;
            const float LocalY = HoveredWorldPoint.Y - Center.Y;
            uint8 Slope = 8; // OpenTTD north corner
            if (LocalX >= 0.0f && LocalY < 0.0f) Slope = 4;       // east
            else if (LocalX >= 0.0f && LocalY >= 0.0f) Slope = 2; // south
            else if (LocalX < 0.0f && LocalY >= 0.0f) Slope = 1; // west
            WorldActor->RequestNativeTerraform(HoveredTile, Slope, ToolMode == ETtdToolMode::RaiseLand);
            return;
        }

        if (ToolMode == ETtdToolMode::Waypoint)
        {
            const auto* RailTile = WorldActor->GetNativeOpenTTDSnapshot().Tiles.FindByPredicate([this](const auto& Tile)
            {
                return Tile.x == HoveredTile.x && Tile.y == HoveredTile.y;
            });
            if (bRemoveMode)
            {
                if (!RailTile || RailTile->station_type != 7)
                {
                    WorldActor->SetToast(TEXT("Select an existing rail waypoint to remove it."));
                    return;
                }
            }
            else if (!RailTile || (RailTile->rail_track_bits != 0x01 && RailTile->rail_track_bits != 0x02))
            {
                WorldActor->SetToast(TEXT("Build a rail waypoint on a straight rail tile."));
                return;
            }
            bDraggingTool = true;
            DragStartTile = HoveredTile;
            return;
        }
        if (ToolMode == ETtdToolMode::Station)
        {
            bDraggingTool = true;
            DragStartTile = HoveredTile;
            return;
        }
        if (ToolMode == ETtdToolMode::Dynamite)
        {
            bDraggingTool = true;
            DragStartTile = HoveredTile;
            return;
        }
        if (ToolMode == ETtdToolMode::PlantTrees)
        {
            bDraggingTool = true;
            DragStartTile = HoveredTile;
            return;
        }
        if (ToolMode == ETtdToolMode::Depot)
        {
            WorldActor->RequestNativeRailDepot(HoveredTile, GetNativeDepotDirection(), SelectedNativeRailType, bPressShift);
            return;
        }
        if (ToolMode == ETtdToolMode::BuyTrain)
        {
            WorldActor->RequestNativeBuyTrain(HoveredTile, SelectedNativeTrainEngineId >= 0
                ? static_cast<uint32>(SelectedNativeTrainEngineId) : UINT32_MAX);
            return;
        }
        if (ToolMode == ETtdToolMode::BuyRoadVehicle)
        {
            WorldActor->RequestNativeBuyRoadVehicle(HoveredTile, SelectedNativeRoadEngineId >= 0
                ? static_cast<uint32>(SelectedNativeRoadEngineId) : UINT32_MAX);
            return;
        }
        if (ToolMode == ETtdToolMode::RoadDepot) { WorldActor->RequestNativeRoadDepot(HoveredTile, GetNativeDepotDirection(), SelectedNativeRoadType, bPressShift); return; }
        if (ToolMode == ETtdToolMode::Dock) { WorldActor->InvalidateNativeDockPreview(); WorldActor->RequestNativeDock(HoveredTile, bPressShift); return; }
        if (ToolMode == ETtdToolMode::BuildBuoy)
        {
            if (bRemoveMode) WorldActor->DemolishAtTile(HoveredTile);
            else WorldActor->RequestNativeBuildBuoy(HoveredTile, bPressShift);
            return;
        }
        if (ToolMode == ETtdToolMode::BuildRoadWaypoint)
        {
            if (bRemoveMode) WorldActor->RequestNativeRemoveRoadWaypoint(HoveredTile, HoveredTile, bPressShift);
            else WorldActor->RequestNativeBuildRoadWaypoint(HoveredTile, NativeRoadAxis, 1, 1, UINT32_MAX, false, bPressShift);
            return;
        }
        if (ToolMode == ETtdToolMode::ShipDepot) { WorldActor->RequestNativeShipDepot(HoveredTile, GetNativeShipDepotAxis(), bPressShift); return; }
        if (ToolMode == ETtdToolMode::BuyShip)
        {
            WorldActor->RequestNativeBuyShip(HoveredTile, SelectedNativeShipEngineId >= 0
                ? static_cast<uint32>(SelectedNativeShipEngineId) : UINT32_MAX);
            return;
        }
        if (ToolMode == ETtdToolMode::BuildAirport) { WorldActor->RequestNativeAirport(HoveredTile, SelectedNativeAirportType, SelectedNativeAirportLayout, bPressShift); return; }
        if (ToolMode == ETtdToolMode::BuyAircraft)
        {
            WorldActor->RequestNativeBuyAircraft(HoveredTile, SelectedNativeAircraftEngineId >= 0
                ? static_cast<uint32>(SelectedNativeAircraftEngineId) : UINT32_MAX);
            return;
        }
        if (ToolMode == ETtdToolMode::FoundTown)
        {
            WorldActor->RequestNativeTown(HoveredTile);
            return;
        }
        if (ToolMode == ETtdToolMode::BuildIndustry)
        {
            WorldActor->RequestNativeEditorIndustry(HoveredTile, SelectedNativeIndustryType, SelectedNativeIndustryLayout);
            return;
        }
        if (ToolMode == ETtdToolMode::BuildEditorObject)
        {
            WorldActor->RequestNativeEditorObject(HoveredTile, SelectedNativeEditorObject, SelectedNativeEditorObjectView);
            return;
        }
        if (ToolMode == ETtdToolMode::BusStop || ToolMode == ETtdToolMode::TruckStop)
        {
            WorldActor->RequestNativeRoadStop(HoveredTile, ToolMode == ETtdToolMode::TruckStop, GetNativeDepotDirection(), SelectedNativeRoadType, bPressShift, bNativeDriveThroughRoadStop);
            return;
        }

        if (ToolMode == ETtdToolMode::LevelLand || ToolMode == ETtdToolMode::BuildRoad || ToolMode == ETtdToolMode::BridgeRail || ToolMode == ETtdToolMode::BridgeRoad ||
            ToolMode == ETtdToolMode::BuyLand || ToolMode == ETtdToolMode::BuildCanal || ToolMode == ETtdToolMode::BuildSea || ToolMode == ETtdToolMode::BuildRiver ||
            ToolMode == ETtdToolMode::ConvertRail || ToolMode == ETtdToolMode::ConvertRoad)
        {
			bDraggingTool = true;
			DragStartTile = HoveredTile;
            return;
        }
        if (ToolMode == ETtdToolMode::AutoRail)
        {
            bDraggingTool = true;
            DragStartTile = HoveredTile;
            return;
        }

        if (ToolMode == ETtdToolMode::RailNS || ToolMode == ETtdToolMode::RailEW ||
            ToolMode == ETtdToolMode::RailNE || ToolMode == ETtdToolMode::RailNW ||
            ToolMode == ETtdToolMode::RailLeft || ToolMode == ETtdToolMode::RailRight)
        {
            bDraggingTool = true;
            DragStartTile = HoveredTile;
            const FVector TileCenter = WorldActor->TileToWorldCenter(HoveredTile);
            const float TileSize = 1600.0f;
            DragStartLocalUV.X = FMath::Clamp((HoveredWorldPoint.X - (TileCenter.X - TileSize * 0.5f)) / TileSize, 0.0f, 1.0f);
            DragStartLocalUV.Y = FMath::Clamp((HoveredWorldPoint.Y - (TileCenter.Y - TileSize * 0.5f)) / TileSize, 0.0f, 1.0f);
            return;
        }
        SelectedDescription = TEXT("This tool is not connected to the native OpenTTD command adapter yet.");
        return;
    }

    if (ToolMode == ETtdToolMode::AutoRail || ToolMode == ETtdToolMode::LevelLand ||
        ((ToolMode == ETtdToolMode::BuildCanal || ToolMode == ETtdToolMode::BuildSea || ToolMode == ETtdToolMode::BuildRiver) && WorldActor->IsNativeOpenTTDViewActive()) ||
        (ToolMode == ETtdToolMode::BuyLand && WorldActor->IsNativeOpenTTDViewActive()) || ToolMode == ETtdToolMode::BuildRoad ||
        (ToolMode == ETtdToolMode::PlantTrees && WorldActor->IsNativeOpenTTDViewActive()) ||
        (WorldActor->IsNativeOpenTTDViewActive() && (ToolMode == ETtdToolMode::BridgeRail || ToolMode == ETtdToolMode::BridgeRoad ||
            ToolMode == ETtdToolMode::ConvertRail || ToolMode == ETtdToolMode::ConvertRoad)) ||
        (ToolMode == ETtdToolMode::Dynamite && WorldActor->IsNativeOpenTTDViewActive()))
    {
        bDraggingTool = true;
        DragStartTile = HoveredTile;
        const FVector TileCenter = WorldActor->TileToWorldCenter(HoveredTile);
        const float TileSize = 1600.0f;
        DragStartLocalUV.X = FMath::Clamp((HoveredWorldPoint.X - (TileCenter.X - TileSize * 0.5f)) / TileSize, 0.0f, 1.0f);
        DragStartLocalUV.Y = FMath::Clamp((HoveredWorldPoint.Y - (TileCenter.Y - TileSize * 0.5f)) / TileSize, 0.0f, 1.0f);
        return;
    }

    switch (ToolMode)
    {
        case ETtdToolMode::Inspect:
        {
            SelectedDescription = WorldActor->DescribeTileEntity(HoveredTile);
            if (WorldActor->IsNativeOpenTTDViewActive())
            {
                const auto& Tiles = WorldActor->GetNativeOpenTTDSnapshot().Tiles;
                const auto* NativeTile = Tiles.FindByPredicate([this](const auto& Tile)
                {
                    return Tile.x == HoveredTile.x && Tile.y == HoveredTile.y && Tile.station_type != 0xFF;
                });
                if (NativeTile)
                {
                    if (NativeTile->station_type == 6 || NativeTile->station_type == 7 || NativeTile->station_type == 8)
                    {
                        OpenNativeWaypointDetail(NativeTile->entity_id, false);
                    }
                    else
                    {
                        CloseNativeTownDetail();
                        OpenNativeTownId = -1;
                        OpenNativeIndustryId = -1;
                        OpenNativeWaypointId = -1;
                        OpenStationId = static_cast<int32>(NativeTile->entity_id);
                        SelectedNativeEntityKind = 1;
                        SelectedNativeEntityId = NativeTile->entity_id;
                        if (!WorldActor->IsNativeEntityDirectoryComplete())
                        {
                            WorldActor->RequestNativeEntityDirectory();
                        }
                    }
                }
                else if (!WorldActor->IsNativeEntityDirectoryComplete())
                {
                    WorldActor->RequestNativeEntityDirectory();
                }
                break;
            }
            if (const int32 Dp = WorldActor->FindDepotAtTile(HoveredTile); Dp >= 0)
            {
                OpenDepotId = Dp;
            }
            else if (const int32 RDp = WorldActor->FindRoadDepotAtTile(HoveredTile); RDp >= 0)
            {
                OpenRoadDepotId = RDp;
            }
            else if (const int32 Tr = WorldActor->FindTrainNearTile(HoveredTile); Tr >= 0)
            {
                OpenTrainId = Tr;
            }
            else if (const int32 RV = WorldActor->FindRoadVehicleNearTile(HoveredTile); RV >= 0)
            {
                OpenRoadVehId = RV;
            }
            else if (const int32 St = WorldActor->FindStationAtTile(HoveredTile); St >= 0)
            {
                OpenStationId = St;
            }
            break;
        }
        case ETtdToolMode::PickOrderStation:
        {
            if (OpenTrainId >= 0 || OpenAircraftId >= 0)
            {
                if (const int32 St = WorldActor->FindStationAtTile(HoveredTile); St >= 0)
                {
                    if (OpenTrainId >= 0) WorldActor->AddStationOrderToTrain(static_cast<uint32>(OpenTrainId), static_cast<uint32>(St));
                }
            }
            break;
        }
        case ETtdToolMode::PickRoadOrder:
        {
            if (OpenRoadVehId >= 0)
            {
                WorldActor->AddRoadVehicleOrderAtTile(static_cast<uint32>(OpenRoadVehId), HoveredTile);
            }
            break;
        }
        case ETtdToolMode::RailNS:
            WorldActor->BuildSingleTrack(HoveredTile, ttd3d::sim::Direction::S, bRemoveMode);
            break;
        case ETtdToolMode::RailNE:
            WorldActor->BuildSingleTrack(HoveredTile, ttd3d::sim::Direction::NE, bRemoveMode);
            break;
        case ETtdToolMode::RailEW:
            WorldActor->BuildSingleTrack(HoveredTile, ttd3d::sim::Direction::E, bRemoveMode);
            break;
        case ETtdToolMode::RailNW:
            WorldActor->BuildSingleTrack(HoveredTile, ttd3d::sim::Direction::NW, bRemoveMode);
            break;
        case ETtdToolMode::Dynamite:
            WorldActor->DemolishAtTile(HoveredTile);
            break;
        case ETtdToolMode::Depot:
            WorldActor->BuildDepotAtTile(HoveredTile, PlacementFacing);
            break;
        case ETtdToolMode::Waypoint:
        case ETtdToolMode::Station:
            WorldActor->BuildStationAtTile(HoveredTile);
            break;
        case ETtdToolMode::Signal:
            WorldActor->CycleSignalAtTile(HoveredTile, bRemoveMode);
            break;
        case ETtdToolMode::LowerLand:
            WorldActor->LowerLandAtTile(HoveredTile);
            break;
        case ETtdToolMode::RaiseLand:
            WorldActor->RaiseLandAtTile(HoveredTile);
            break;
        case ETtdToolMode::PlantTrees:
            WorldActor->PlantTreeAtTile(HoveredTile);
            break;
        case ETtdToolMode::RoadDepot:
            if (WorldActor->IsNativeOpenTTDViewActive())
            {
                WorldActor->RequestNativeRoadDepot(HoveredTile, GetNativeDepotDirection(), SelectedNativeRoadType, bPressShift);
            }
            else WorldActor->BuildRoadDepotAtTile(HoveredTile, PlacementFacing);
            break;
        case ETtdToolMode::BusStop:
            WorldActor->BuildBusStopAtTile(HoveredTile);
            break;
        case ETtdToolMode::TruckStop:
            WorldActor->BuildTruckStopAtTile(HoveredTile);
            break;
        case ETtdToolMode::Dock:
            WorldActor->InvalidateNativeDockPreview();
            WorldActor->RequestNativeDock(HoveredTile, bPressShift);
            break;
        case ETtdToolMode::BuildLock:
            if (WorldActor->IsNativeOpenTTDViewActive())
            {
                const bool bQuoteOnly = bPressShift;
                WorldActor->BuildNativeLock(HoveredTile, bQuoteOnly);
            }
            break;
        case ETtdToolMode::ShipDepot:
            WorldActor->RequestNativeShipDepot(HoveredTile, 0, bPressShift);
            break;
        case ETtdToolMode::BuyShip:
            WorldActor->RequestNativeBuyShip(HoveredTile, SelectedNativeShipEngineId >= 0
                ? static_cast<uint32>(SelectedNativeShipEngineId) : UINT32_MAX);
            break;
        case ETtdToolMode::BuildAirport:
            WorldActor->RequestNativeAirport(HoveredTile, SelectedNativeAirportType, SelectedNativeAirportLayout,
                bPressShift);
            break;
        case ETtdToolMode::BuyAircraft:
            WorldActor->RequestNativeBuyAircraft(HoveredTile, SelectedNativeAircraftEngineId >= 0
                ? static_cast<uint32>(SelectedNativeAircraftEngineId) : UINT32_MAX);
            break;
        case ETtdToolMode::BuildHQ:
            WorldActor->BuildHqAtTile(HoveredTile);
            SetToolMode(ETtdToolMode::Inspect);
            break;
        default:
            break;
    }
}

void ATtdPlayerController::HandleLeftReleased()
{
    const FTtdNativeMouseUpModifierCapture::FModifiers DragModifiers = NativeMouseUpModifierCapture.Consume(
        IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl),
        IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift));
    if (!bDraggingTool) return;
    bDraggingTool = false;

    ATtdGameWorldActor* WorldActor = GetWorldActor();
    if (!WorldActor || !bHasHoverTile) return;

    if (ToolMode == ETtdToolMode::Signal && WorldActor->IsNativeOpenTTDViewActive())
    {
        const bool bQuoteOnly = !bRemoveMode && DragModifiers.bShift;
        if (HoveredTile.x == DragStartTile.x && HoveredTile.y == DragStartTile.y)
        {
            WorldActor->RequestNativeSignal(DragStartTile, NativeSignalType, NativeSignalVariant, bRemoveMode, bQuoteOnly);
            return;
        }

        const int32 Dx = HoveredTile.x - DragStartTile.x;
        const int32 Dy = HoveredTile.y - DragStartTile.y;
        uint8 Track = 0;
        if (Dy == 0) Track = 0; // Track::X
        else if (Dx == 0) Track = 1; // Track::Y
        else if (Dx > 0 && Dy > 0) Track = 3; // Track::Lower
        else if (Dx < 0 && Dy < 0) Track = 2; // Track::Upper
        else if (Dx > 0 && Dy < 0) Track = 4; // Track::Left
        else Track = 5; // Track::Right

        const auto& Tiles = WorldActor->GetNativeOpenTTDSnapshot().Tiles;
        const auto* StartTile = Tiles.FindByPredicate([this](const Ttd3dBridge::TileRecord& Tile)
        {
            return Tile.x == DragStartTile.x && Tile.y == DragStartTile.y;
        });
        if (!StartTile || (StartTile->rail_track_bits & (1u << Track)) == 0)
        {
            WorldActor->SetToast(TEXT("Signal drag must start on a rail segment aligned with the drag."));
            return;
        }
        const bool bAutofill = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
        WorldActor->RequestNativeSignalLine(DragStartTile, HoveredTile, Track, NativeSignalType,
            NativeSignalVariant, bAutofill, bRemoveMode, bQuoteOnly);
    }
    else if (ToolMode == ETtdToolMode::Waypoint && WorldActor->IsNativeOpenTTDViewActive())
    {
        const auto* StartTile = WorldActor->GetNativeOpenTTDSnapshot().Tiles.FindByPredicate([this](const auto& Tile)
        {
            return Tile.x == DragStartTile.x && Tile.y == DragStartTile.y;
        });
        if (!StartTile || (StartTile->rail_track_bits != 0x01 && StartTile->rail_track_bits != 0x02))
        {
            WorldActor->SetToast(TEXT("Waypoint placement requires straight rail on the starting tile."));
            return;
        }
        const uint8 Axis = StartTile->rail_track_bits == 0x01 ? 0 : 1;
        int32 Count = 0;
        ttd3d::sim::TileCoord Start = DragStartTile;
        if (Axis == 0)
        {
            if (HoveredTile.x != DragStartTile.x)
            {
                WorldActor->SetToast(TEXT("Drag across parallel tracks; the waypoint follows the rail direction."));
                return;
            }
            Count = FMath::Abs(HoveredTile.y - DragStartTile.y) + 1;
            Start.y = FMath::Min(HoveredTile.y, DragStartTile.y);
        }
        else
        {
            if (HoveredTile.y != DragStartTile.y)
            {
                WorldActor->SetToast(TEXT("Drag across parallel tracks; the waypoint follows the rail direction."));
                return;
            }
            Count = FMath::Abs(HoveredTile.x - DragStartTile.x) + 1;
            Start.x = FMath::Min(HoveredTile.x, DragStartTile.x);
        }
        if (Count < 1 || Count > 64)
        {
            WorldActor->SetToast(TEXT("Select between 1 and 64 parallel tracks."));
            return;
        }
        const bool bQuoteOnly = !bRemoveMode && DragModifiers.bShift;
        WorldActor->RequestNativeRailWaypoint(Start, Axis, static_cast<uint8>(Count), bRemoveMode, bQuoteOnly);
    }
    else if ((ToolMode == ETtdToolMode::ConvertRail || ToolMode == ETtdToolMode::ConvertRoad) && WorldActor->IsNativeOpenTTDViewActive())
    {
        const bool bDiagonal = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
        if (ToolMode == ETtdToolMode::ConvertRail)
            WorldActor->RequestNativeRailConversion(DragStartTile, HoveredTile, SelectedNativeRailType, bDiagonal);
        else
            WorldActor->RequestNativeRoadConversion(DragStartTile, HoveredTile, SelectedNativeRoadType, bDiagonal);
    }
    else if (ToolMode == ETtdToolMode::AutoRail ||
             (WorldActor->IsNativeOpenTTDViewActive() &&
              (ToolMode == ETtdToolMode::RailNS || ToolMode == ETtdToolMode::RailEW ||
               ToolMode == ETtdToolMode::RailNE || ToolMode == ETtdToolMode::RailNW ||
               ToolMode == ETtdToolMode::RailLeft || ToolMode == ETtdToolMode::RailRight)))
    {
        if (WorldActor->IsNativeOpenTTDViewActive())
        {
            if (DragStartTile.x == HoveredTile.x && DragStartTile.y == HoveredTile.y && ToolMode != ETtdToolMode::AutoRail)
            {
                uint8 SingleTrack = 0;
                switch (ToolMode)
                {
                    case ETtdToolMode::RailNS: SingleTrack = 0; break;
                    case ETtdToolMode::RailEW: SingleTrack = 1; break;
                    case ETtdToolMode::RailNE: SingleTrack = 2; break;
                    case ETtdToolMode::RailNW: SingleTrack = 3; break;
                    case ETtdToolMode::RailLeft: SingleTrack = 4; break;
                    case ETtdToolMode::RailRight: SingleTrack = 5; break;
                    default: break;
                }
                WorldActor->RequestNativeRail(HoveredTile, SingleTrack, bRemoveMode, SelectedNativeRailType, DragModifiers.bShift);
            }
            else
            {
                uint8 PrefTrack = 0xFF;
                if (ToolMode == ETtdToolMode::RailNE) PrefTrack = 2;
                else if (ToolMode == ETtdToolMode::RailNW) PrefTrack = 3;
                else if (ToolMode == ETtdToolMode::RailLeft) PrefTrack = 4;
                else if (ToolMode == ETtdToolMode::RailRight) PrefTrack = 5;
                const auto Resolved = ttd3d::presentation::ResolveNativeAutoRailDrag(
                    DragStartTile.x, DragStartTile.y, HoveredTile.x, HoveredTile.y,
                    static_cast<float>(DragStartLocalUV.X), static_cast<float>(DragStartLocalUV.Y), PrefTrack);
                const ttd3d::sim::TileCoord SnappedEnd{Resolved.end_x, Resolved.end_y, 0};
                WorldActor->RequestNativeRailLine(DragStartTile, SnappedEnd, Resolved.track, bRemoveMode, SelectedNativeRailType, DragModifiers.bShift);
            }
        }
        else
        {
            WorldActor->BuildTrackLine(DragStartTile, HoveredTile, bRemoveMode);
        }
    }
    else if ((ToolMode == ETtdToolMode::BridgeRail || ToolMode == ETtdToolMode::BridgeRoad) && WorldActor->IsNativeOpenTTDViewActive())
    {
        // OpenTTD's chooser is derived from the exact bank geometry and
        // transport selected at mouse-up. Ctrl uses the remembered bridge if
        // that type is among the native choices; otherwise it opens the picker.
        const bool bRoad = ToolMode == ETtdToolMode::BridgeRoad;
        const uint8 TransportType = bRoad
            ? WorldActor->GetNativeRoadTypeForBuild(SelectedNativeRoadType)
            : WorldActor->GetNativeRailTypeForBuild(SelectedNativeRailType);
        if (!BeginNativeBridgeChooser(WorldActor, DragStartTile, HoveredTile, bRoad, TransportType,
            DragModifiers.bControl, DragModifiers.bShift))
            WorldActor->SetToast(TEXT("OpenTTD is busy or bridge selection could not be started. Retry the drag."));
    }
    else if (ToolMode == ETtdToolMode::Station && WorldActor->IsNativeOpenTTDViewActive())
    {
        const int32 Dx = FMath::Abs(HoveredTile.x - DragStartTile.x);
        const int32 Dy = FMath::Abs(HoveredTile.y - DragStartTile.y);
        // Honor explicit Rotate (Shift+X) platform orientation (0 = Axis X / NE-SW, 1 = Axis Y / NW-SE).
        const uint8 Axis = GetNativeShipDepotAxis();
        const int32 MinX = FMath::Min(DragStartTile.x, HoveredTile.x);
        const int32 MaxX = FMath::Max(DragStartTile.x, HoveredTile.x);
        const int32 MinY = FMath::Min(DragStartTile.y, HoveredTile.y);
        const int32 MaxY = FMath::Max(DragStartTile.y, HoveredTile.y);
        const uint8 TrackCount = static_cast<uint8>(Axis == 0 ? Dy + 1 : Dx + 1);
        const bool bControlDown = DragModifiers.bControl;
        const bool bQuoteOnly = DragModifiers.bShift;
        if (bControlDown && !bRemoveMode)
        {
            if (!BeginNativeRailStationJoinPicker(WorldActor, {MinX, MinY, 0}, {MaxX, MaxY, 0},
                Axis, TrackCount, bQuoteOnly, SelectedNativeRailType))
                WorldActor->SetToast(TEXT("OpenTTD is busy; retry the station join selection."));
        }
        else
        {
            WorldActor->RequestNativeRailStation({MinX, MinY, 0}, {MaxX, MaxY, 0}, Axis, TrackCount,
                bRemoveMode, SelectedNativeRailType, bQuoteOnly, UINT32_MAX, false);
        }
    }
    else if (ToolMode == ETtdToolMode::BuildRoad)
    {
        if (WorldActor->IsNativeOpenTTDViewActive())
        {
            const uint8 EffectiveAxis = ttd3d::presentation::ResolveNativeRoadDragAxis(
                DragStartTile.x, DragStartTile.y, HoveredTile.x, HoveredTile.y, NativeRoadAxis);
            ttd3d::sim::TileCoord RoadEnd = HoveredTile;
            if (EffectiveAxis == 0) RoadEnd.y = DragStartTile.y;
            else RoadEnd.x = DragStartTile.x;
            const bool bQuoteOnly = DragModifiers.bShift;
            WorldActor->RequestNativeRoad(DragStartTile, RoadEnd, EffectiveAxis, bRemoveMode, SelectedNativeRoadType, bQuoteOnly);
        }
        else
        {
            WorldActor->BuildRoadLine(DragStartTile, HoveredTile, bRemoveMode);
        }
    }
    else if (ToolMode == ETtdToolMode::LevelLand)
    {
        const bool bDiagonal = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
        WorldActor->LevelLandArea(DragStartTile, HoveredTile, bDiagonal, DragModifiers.bShift);
    }
    else if (ToolMode == ETtdToolMode::BuyLand && WorldActor->IsNativeOpenTTDViewActive())
    {
        const bool bDiagonal = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
        const bool bQuoteOnly = DragModifiers.bShift;
        WorldActor->BuyLandArea(DragStartTile, HoveredTile, bDiagonal, bQuoteOnly);
    }
    else if (ToolMode == ETtdToolMode::PlantTrees && WorldActor->IsNativeOpenTTDViewActive())
    {
        const bool bDiagonal = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
        const bool bQuoteOnly = DragModifiers.bShift;
        WorldActor->PlantNativeTreeArea(DragStartTile, HoveredTile, GetNativeTreeTypeForPlant(), bDiagonal, bQuoteOnly);
    }
    else if ((ToolMode == ETtdToolMode::BuildCanal || ToolMode == ETtdToolMode::BuildSea || ToolMode == ETtdToolMode::BuildRiver) && WorldActor->IsNativeOpenTTDViewActive())
    {
        const bool bControlDown = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
        const bool bEditor = WorldActor->GetNativeOpenTTDSnapshot().NativeGameMode == 2;
        const bool bQuoteOnly = DragModifiers.bShift;
        const uint8 WaterKind = ToolMode == ETtdToolMode::BuildSea ||
            (ToolMode == ETtdToolMode::BuildCanal && bEditor && bControlDown) ? 1 :
            ToolMode == ETtdToolMode::BuildRiver ? 2 : 0;
        const bool bDiagonal = bControlDown && WaterKind != 1;
        WorldActor->BuildNativeWaterLine(DragStartTile, HoveredTile, WaterKind, bDiagonal, bQuoteOnly);
    }
    else if (ToolMode == ETtdToolMode::Dynamite)
    {
        const bool bDiagonal = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
        WorldActor->DemolishArea(DragStartTile, HoveredTile, bDiagonal);
    }
}

void ATtdPlayerController::HandleRightClick()
{
    if (bDraggingTool)
    {
        bDraggingTool = false;
    }
    else
    {
        SetToolMode(ETtdToolMode::Inspect);
    }
}
