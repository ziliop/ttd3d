#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "TtdNativeMouseUpModifierCapture.h"
#include "presentation_3d/NativeHotkeyPolicy.hpp"
#include "TtdNativeBridgeChooser.h"
#include "presentation_3d/NativeNewsAlertQueue.hpp"
#include "sim_core/Types.hpp"
#include "ttd3d_bridge_protocol.h"
#include "presentation_3d/NativeOrderInsertGuard.hpp"
#include "presentation_3d/NativePlacementPreview.hpp"
#include "TtdPlayerController.generated.h"

class ATtdGameWorldActor;
class FModifierKeysState;
class STtdHudWidget;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;
class SWindow;
struct FTtdOpenTTDBridgeCandidates;

struct FTtdNativeNewsAlert
{
    Ttd3dBridge::NewsRecord Item{};
    uint8 DisplayMode = 0;
};

enum class ETtdToolMode : uint8
{
    Inspect = 0,
    RailNS = 1,
    RailNE = 2,
    RailEW = 3,
    RailNW = 4,
    AutoRail = 5,
    Dynamite = 6,
    Depot = 7,
    Waypoint = 8,
    Station = 9,
    Signal = 10,
    LowerLand = 11,
    RaiseLand = 12,
    LevelLand = 13,
    PlantTrees = 14,
    PickOrderStation = 15,
    BuildRoad = 16,
    RoadDepot = 17,
    BusStop = 18,
    TruckStop = 19,
    BuildHQ = 20,
    PickRoadOrder = 21,
    RailLeft = 22,
    RailRight = 23,
    BuyTrain = 24,
    BuyRoadVehicle = 25,
    Dock = 26,
    ShipDepot = 27,
    BuyShip = 28,
    BuildAirport = 29,
    BuyAircraft = 30,
    TunnelRail = 31,
    TunnelRoad = 32,
    BridgeRail = 33,
    BridgeRoad = 34,
    FoundTown = 35,
    BuyLand = 36,
    BuildCanal = 37,
    BuildLock = 38,
    BuildSea = 39,
    BuildRiver = 40,
    ConvertRail = 41,
    ConvertRoad = 42,
    BuildIndustry = 43,
    BuildEditorObject = 44,
    PlaceMapSign = 45,
    BuildBuoy = 46,
    BuildRoadWaypoint = 47,
};

UCLASS()
class TTD3DGAME_API ATtdPlayerController : public APlayerController
{
    GENERATED_BODY()

public:
    ATtdPlayerController();

    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void PlayerTick(float DeltaTime) override;
    using APlayerController::InputKey;
    virtual void FlushPressedKeys() override;
    virtual bool InputKey(const FInputKeyEventArgs& Params) override;
    bool HandleNativeTransparencyKey(const FKey& Key, const FModifierKeysState& Modifiers, bool bIsRepeat);
    void MarkNativeEscapeConsumedBySlate();

    void SetToolMode(ETtdToolMode Mode);
    void OpenNativeSaveLoadDialog(bool bSaving);
    void OpenNativeHeightmapSaveDialog();
    void OpenNativeFileDialog(uint8 FileType, bool bEditScenario = false);
    ETtdToolMode GetToolMode() const { return ToolMode; }
    FString GetToolModeName() const;

    void ToggleRemoveMode();
    bool IsRemoveMode() const { return bRemoveMode; }

    void CycleTrainCargo();
    uint8 GetSelectedCargoSlot() const;
    FString GetSelectedCargoName() const;
    void CycleNativeTreeType(int32 Direction);
    void CycleNativeIndustryType(int32 Direction);
    void CycleNativeIndustryLayout(int32 Direction);
    FString GetNativeIndustryTypeLabel() const;
    FString GetNativeIndustryLayoutLabel() const;
    void CycleNativeEditorObject(int32 Direction);
    void CycleNativeEditorObjectView(int32 Direction);
    FString GetNativeEditorObjectLabel() const;
    uint8 GetNativeTreeTypeForPlant() const;
    FString GetNativeTreeTypeLabel() const;

    void RotatePlacementFacing();
    ttd3d::sim::Direction GetPlacementFacing() const { return PlacementFacing; }
    FString GetPlacementFacingName() const;
    uint8 GetNativeDepotDirection() const;
    uint8 GetNativeShipDepotAxis() const;
    uint8 GetNativeRoadAxis() const { return NativeRoadAxis; }
    bool HasHoveredTile() const { return bHasHoverTile; }

    bool bHasSelectedNativeDepot = false;
    ttd3d::sim::TileCoord SelectedNativeDepotTile{};
    uint8 SelectedNativeDepotVehicleType = 0; // 0=Train, 1=Road/Tram, 2=Ship, 3=Aircraft hangar
    void ClearSelectedNativeDepot();

    UFUNCTION(BlueprintCallable, Category = "TTD|Camera")
    void SetFollowNativeVehicle(int32 VehicleId) { FollowNativeVehicleId = VehicleId; }

    UFUNCTION(BlueprintCallable, Category = "TTD|Camera")
    void ClearFollowNativeVehicle() { FollowNativeVehicleId = INDEX_NONE; }

    UFUNCTION(BlueprintCallable, Category = "TTD|Camera")
    int32 GetFollowNativeVehicleId() const { return FollowNativeVehicleId; }

    int32 FollowNativeVehicleId = INDEX_NONE;

    // P3.23 Procedural audio/SFX settings
    bool bAudioMuted = false;
    float AudioVolume = 0.7f;
    void SetAudioMuted(bool bMuted) { bAudioMuted = bMuted; }
    bool IsAudioMuted() const { return bAudioMuted; }
    void SetAudioVolume(float Volume) { AudioVolume = FMath::Clamp(Volume, 0.0f, 1.0f); }
    float GetAudioVolume() const { return AudioVolume; }

    bool bNativeDriveThroughRoadStop = false;
    void ToggleNativeDriveThroughRoadStop();
    FString GetActiveModeStatusText() const;

    // Floating OpenTTD window toggles
    bool bShowGameMenu = false;
    bool bQuitConfirmationModalActive = false;
    bool bShowNativeNewGRFManager = false;
    int32 NativeNewGRFActiveSelection = 0;
    int32 NativeNewGRFInstalledSelection = 0;
    int32 NativeNewGRFParameterSelection = 0;
    int32 NativeNewGRFOnlineContentSelection = 0;
    bool bShowHighScoreTable = false;
    uint8 NativeHighScoreProfile = 3;
    bool bShowNativeSaveLoadWindow = false;
    bool bNativeSaveLoadDialogForSaving = true;
    uint8 NativeFileDialogKind = 0;
    int32 NativeSelectedSavegameIndex = INDEX_NONE;
    int32 NativeSelectedScenarioIndex = INDEX_NONE;
    int32 NativeHeightmapSizeXBits = 8;
    int32 NativeHeightmapSizeYBits = 8;
    int32 NativeHeightmapPeak = 30;
    int32 NativeHeightmapRotation = 0;
    bool bNativeScenarioEditDialog = false;
    bool bShowOptionsWindow = false;
    bool bShowTownListWindow = false;
    bool bShowIndustryListWindow = false;
    bool bShowRoadVehListWindow = false;
    bool bShowAircraftListWindow = false;
    bool bShowRailToolbar = true;
    bool bShowRoadToolbar = false;
    bool bShowLandscapeToolbar = false;
    bool bShowNativeTransparencyToolbar = false;
    bool bShowFinancesWindow = false;
    bool bShowNativeSubsidyWindow = false;
    bool bShowTrainListWindow = false;
    bool bShowNativeGroupWindow = false;
    uint16 SelectedNativeGroupId = UINT16_MAX;
    uint16 SelectedNativeGroupParentId = UINT16_MAX;
    bool bNativeFleetGroupFilter = false;
    bool bNativeFleetIncludeSubgroups = false;
    int32 NativeGroupPage = 0;
    uint8 NativeGroupVehicleType = 0;
    FString NativeGroupName;
    int32 NativeAutoReplaceFromEngineId = -1;
    int32 NativeAutoReplaceToEngineId = -1;
    bool bNativeAutoReplaceWhenOld = false;
    uint8 NativeAutoReplaceScope = 0; // 0 selected group, 1 all vehicles, 2 ungrouped vehicles.
    bool bNativeGroupFlagRecursive = false;
    bool bShowNativeMapWindow = false;
    void SetFinancesWindowVisible(bool bVisible)
    {
        bShowFinancesWindow = bVisible;
        if (bVisible) bShowNativeMapWindow = false;
    }
    void SetNativeMapWindowVisible(bool bVisible)
    {
        bShowNativeMapWindow = bVisible;
        if (bVisible) bShowFinancesWindow = false;
    }
    bool bShowNativeMapSignList = false;
    uint32 OpenNativeMapSignId = Ttd3dBridge::MAP_SIGN_NONE;
    uint32 NativeMapSignEditRevision = 0;
    uint8 NativeMapSignEditColour = UINT8_MAX;
    FString NativeMapSignEditName;
    void OpenNativeMapSignEditor(uint32 SignId);
    void CloseNativeMapSignEditor();
    bool bShowNativeNewsWindow = false;
    bool bShowNativeNewsAlert = false;
    uint8 NativeNewsAlertDisplayMode = 0;
    uint32 NativeNewsLastMapGeneration = UINT32_MAX;
    bool bNativeNewsBaselineInitialized = false;
    float NativeNewsAlertExpiresAt = 0.0f;
    const Ttd3dBridge::NewsRecord& GetActiveNativeNewsAlert() const { return NativeNewsAlertItem; }
    bool bShowNativeEntityDirectory = false;
    bool bShowNativeConstructionWindow = false;
    uint8 NativeEntityDirectoryKind = 0;
    int32 NativeEntityDirectoryPage = 0;
    int32 NativeEntityDirectorySortMode = 0;
    uint32 SelectedNativeEntityId = UINT32_MAX;
    uint8 SelectedNativeEntityKind = 0;
    FString NativeEntityDirectorySearch;
    int32 NativeMapOverlayMode = 0;
    int16 NativeTreeTypeSelection = -1; // -1 means OpenTTD random species.
    bool bShowNativeMapVehicles = true;
    int32 OpenDepotId = -1;
    int32 OpenRoadDepotId = -1;
    int32 OpenTrainId = -1;
    int32 OpenShipId = -1;
    int32 OpenAircraftId = -1;
    int32 InspectedForeignServiceId = -1;
    void OpenNativeVehicleDetails(uint32 VehicleId, uint8 VehicleType, uint8 VehicleOwner);
    int32 SelectedNativeWagonId = -1;
    int32 SelectedNativeDestinationVehicleId = -1;
    int32 SelectedNativeOrderIndex = 0;
    int32 OpenRoadVehId = -1;
    int32 SelectedNativeTrainEngineId = -1;
    int32 SelectedNativeRoadEngineId = -1;
    int32 SelectedNativeShipEngineId = -1;
    int32 SelectedNativeAircraftEngineId = -1;
    uint8 SelectedNativeAirportType = 0;
    uint8 SelectedNativeAirportLayout = 0;
    uint8 SelectedNativeBridgeType = 0;
    uint8 SelectedNativeRailType = 0;
    uint8 SelectedNativeRoadType = 0;
    uint8 SelectedNativeIndustryType = 0;
    uint8 SelectedNativeIndustryLayout = 0;
    uint16 SelectedNativeEditorObject = UINT16_MAX;
    uint8 SelectedNativeEditorObjectView = 0;
    int32 OpenStationId = -1;
    int32 OpenNativeTownId = -1;
    int32 OpenNativeIndustryId = -1;
    int32 OpenNativeWaypointId = -1;
    uint8 SelectedNativeTownAction = 0;
    bool bShowNativeTownAuthoritySection = false;

    void CloseAllWindows();
    void OpenNativeTownDetail(uint32 TownId, bool bJumpCamera = true);
    void CloseNativeTownDetail();
    void OpenNativeIndustryDetail(uint32 IndustryId, bool bJumpCamera = true);
    void OpenNativeWaypointDetail(uint32 WaypointId, bool bJumpCamera = true);
    void JumpCameraToTile(ttd3d::sim::TileCoord Tile);
    bool GetNativeMapViewportOutline(TArray<FVector2D>& OutTilePoints) const;
    FString GetEstimatedToolCostText() const;

    ttd3d::sim::TileCoord GetHoveredTile() const { return HoveredTile; }
    bool IsDragging() const { return bDraggingTool; }
    ttd3d::sim::TileCoord GetDragStartTile() const { return DragStartTile; }
    FString GetSelectedDescription() const { return SelectedDescription; }

    ATtdGameWorldActor* GetWorldActor() const;
    void SetNativeOpenTTDViewportMode(bool bEnabled);
    bool IsNativeOpenTTDViewportMode() const { return bNativeOpenTTDViewportMode; }
    bool BeginNativeRailStationJoinPicker(ATtdGameWorldActor* WorldActor,
        ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 Axis, uint8 TrackCount,
        bool bQuoteOnly, uint8 RailType);
    void ShowNativeRailStationJoinPicker(bool bPlacementValid,
        const TArray<Ttd3dBridge::NativeEntityRecord>& Candidates, bool bMapChanged = false);

protected:
    void UpdateHoverTile();
    void UpdateNativeFastForwardTabKey(float DeltaTime);
    void HandleOpenTtdHotkeys();
    void HandleLeftPressed();
    void HandleLeftReleased();
    void HandleRightClick();

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FTtdNativeHotkeyEscapeFenceTest;
#endif
    ttd3d::presentation::NativeNewsAlertQueue<FTtdNativeNewsAlert> NativeNewsAlertQueue;
    TArray<Ttd3dBridge::NewsRecord> NativeNewsKnownItems;
    Ttd3dBridge::NewsRecord NativeNewsAlertItem{};
    ETtdToolMode ToolMode = ETtdToolMode::Inspect;
    ttd3d::presentation::NativeOrderInsertGuard NativeOrderGuard;
    void TryAppendNativeStationOrder(ATtdGameWorldActor* WorldActor, uint32 VehicleId, uint32 StationId);
    bool bRemoveMode = false;
    uint8 SelectedCargoSlot = 1;  // Coal
    ttd3d::sim::Direction PlacementFacing = ttd3d::sim::Direction::E;
    void CancelNativeRailStationJoinPicker();
    bool BeginNativeBridgeChooser(ATtdGameWorldActor* WorldActor, ttd3d::sim::TileCoord Start,
        ttd3d::sim::TileCoord End, bool bRoad, uint8 TransportType, bool bControlDown, bool bShiftDown);
    void ShowNativeBridgeChooser(const TtdNativeBridgeChooser::FToken& Token,
        FTtdOpenTTDBridgeCandidates&& Response);
    void CancelNativeBridgeChooser();
    void SubmitNativeBridgeChoice(uint8 BridgeType, bool bQuoteOnly);

    ttd3d::sim::TileCoord HoveredTile{};
    FVector HoveredWorldPoint = FVector::ZeroVector;
    bool bHasHoverTile = false;
    bool bDraggingTool = false;
    ttd3d::presentation::NativeHotkeyContext BuildNativeHotkeyContext(const ATtdGameWorldActor* WorldActor) const;
    ttd3d::presentation::NativeHotkeyInputFence NativeHotkeyFence;
    FTtdNativeMouseUpModifierCapture NativeMouseUpModifierCapture;
    TSharedPtr<class FTtdPlacementPointerState> PlacementPointerState;
    bool bNativeOpenTTDViewportMode = false;
    bool bNativeFastForwardTabHoldActive = false;
    float NativeFastForwardTabRetrySeconds = 0.0f;
    bool bNativeRailStationJoinPickerPending = false;
    TWeakObjectPtr<ATtdGameWorldActor> NativeRailStationJoinPickerWorld;
    ttd3d::sim::TileCoord NativeRailStationJoinStart{};
    ttd3d::sim::TileCoord NativeRailStationJoinEnd{};
    uint32 NativeRailStationJoinMapGeneration = UINT32_MAX;
    uint8 NativeRailStationJoinAxis = 0;
    uint8 NativeRailStationJoinTrackCount = 1;
    uint8 NativeRailStationJoinRailType = 0;
    bool bNativeRailStationJoinQuoteOnly = false;
    uint32 NativeRailStationJoinServerEpoch = 0;
    double NativeRailStationJoinRequestStartedSeconds = 0.0;
    TWeakPtr<SWindow> NativeRailStationJoinPickerWindow;
    bool bNativeBridgeChooserPending = false;
    bool bNativeBridgeChooserControlDown = false;
    bool bNativeBridgeChooserQuoteOnly = false;
    uint8 NativeBridgeChooserRememberedType = 0;
    uint8 NativeBridgeChooserSelectedType = 0;
    TtdNativeBridgeChooser::FToken NativeBridgeChooserToken;
    TWeakObjectPtr<ATtdGameWorldActor> NativeBridgeChooserWorld;
    double NativeBridgeChooserStartedSeconds = 0.0;
    TWeakPtr<SWindow> NativeBridgeChooserWindow;
    uint64 NativeBridgeChooserWindowGeneration = 0;
    uint64 NativeBridgeChooserRequestId = 0;
    uint8 NativeLastRailBridgeType = 0;
    uint8 NativeLastRoadBridgeType = 0;
    TArray<uint8> NativeBridgeChooserCandidateTypes;
    TWeakPtr<SWindow> NativeWaypointWindow;
    uint64 NativeWaypointWindowGeneration = 0;
    TSharedPtr<class SVerticalBox> NativeWaypointVehicleRows;
    uint32 NativeWaypointRowsForId = UINT32_MAX;
    uint32 NativeWaypointRowsRevision = UINT32_MAX;
    uint32 NativeWaypointRowsOffset = UINT32_MAX;
    uint32 NativeWaypointRowsTotalCount = UINT32_MAX;
    int32 NativeWaypointRowsCount = INDEX_NONE;
    bool bNativeWaypointRowsPending = false;
    bool bNativeWaypointRowsDetailAvailable = false;
    uint8 NativeRoadAxis = 0;
    uint8 NativeSignalType = 0;
    uint8 NativeSignalVariant = 0;
    ttd3d::sim::TileCoord DockPreviewHover{-1, -1, 0};
    float DockPreviewElapsed = 0.0f;
    float DockPreviewRetry = 0.0f;
    float WaypointQuoteElapsed = 0.0f;
    float WaypointQuoteRetry = 0.0f;
    ttd3d::sim::TileCoord WaypointQuoteTile{};
    uint8 WaypointQuoteAxis = 0;
    uint8 WaypointQuoteCount = 0;
    float ConversionQuoteElapsed = 0.0f;
    float ConversionQuoteRetry = 0.0f;
    ttd3d::sim::TileCoord ConversionQuoteStart{};
    ttd3d::sim::TileCoord ConversionQuoteEnd{};
    uint8 ConversionQuoteType = 0;
    bool bConversionQuoteRoad = false;
    bool bConversionQuoteDiagonal = false;
    ttd3d::sim::TileCoord DragStartTile{};
    FVector2D DragStartLocalUV = FVector2D(0.5f, 0.5f);
    FVector2D RightPressMousePos = FVector2D::ZeroVector;
    FString SelectedDescription = TEXT("Click any Station, Depot, or Train to open its window.");

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> HoverCursorMesh;

    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> HoverCursorMat;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> PlacementGhostMesh;

    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> PlacementGhostMat;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> FacingArrowMesh;

    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> FacingArrowMat;

    UPROPERTY()
    TObjectPtr<UInstancedStaticMeshComponent> DragPreviewInstances;

    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> DragPreviewMat;

    mutable TWeakObjectPtr<ATtdGameWorldActor> CachedWorldActor;
    TSharedPtr<STtdHudWidget> HudWidget;
};
