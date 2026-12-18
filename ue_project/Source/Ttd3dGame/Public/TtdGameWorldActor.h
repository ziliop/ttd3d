#pragma once
#include "TtdNativeDockPreview.h"

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"

#include "presentation_3d/PresentationTypes.hpp"
#include "presentation_3d/NativeRegionPacing.hpp"
#include "presentation_3d/FileLoadCheckPolicy.hpp"
#include "presentation_3d/ProceduralModels.hpp"
#include "presentation_3d/StationPropRenderer.hpp"
#include "presentation_3d/TerrainMeshBuilder.hpp"
#include "presentation_3d/TrackMeshBuilder.hpp"
#include "presentation_3d/TrainViewController.hpp"
#include "sim_core/SimulationEngine.hpp"
#include "TtdOpenTTDClient.h"
#include "TtdNativePauseFeedback.h"
#include "TtdNativeFastForwardTabHold.h"
#include "TtdNativeFastForwardRequestState.h"
#include "TtdNativeFastForwardReleaseFence.h"
#include "TtdNativeTransparency.h"
#include "TtdNativeMapSignRequest.h"
#include "TtdNativeBridgeChooser.h"

#include <memory>
#include <vector>

#include "presentation_3d/NativePlacementPreview.hpp"
#include "TtdGameWorldActor.generated.h"

class UInstancedStaticMeshComponent;
class UMeshComponent;
class UProceduralMeshComponent;
class UStaticMesh;

UCLASS()
class TTD3DGAME_API ATtdGameWorldActor : public AActor
{
    GENERATED_BODY()

public:
    ATtdGameWorldActor();

    virtual void BeginPlay() override;
    virtual void Tick(float DeltaTime) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> TerrainMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> WaterMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> FarTerrainMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> FarWaterMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> TrackMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> ReservationMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> NativePreviewMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> RoadMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> StructureMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> BridgeSpanMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> BridgeTrackMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> CatenaryMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> BridgeRoadCatenaryMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> LowBridgeRailCatenaryMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UProceduralMeshComponent> LowBridgeRoadCatenaryMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> LocomotiveInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> LocomotiveDieselInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> LocomotiveElectricInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> LocomotiveMonorailInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> LocomotiveMaglevInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> WagonInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> WagonPassengerInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> WagonWoodInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> WagonGoodsInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> WagonTankInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> BusInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TruckInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TankTruckInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> BoxTruckInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> ShipInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> AircraftInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> DepotInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> RoadDepotInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> BusStopInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> DriveThroughBusStopInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TruckStopInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> DriveThroughTruckStopInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> HqInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TransmitterInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> LighthouseInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> StatueInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> NativeObjectProxyInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> StationPlatformInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> WaypointInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> DockInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> ShipDepotInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> AirportInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> AirportCityInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> AirportInternationalInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> AirportIntercontinentalInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> HeliportInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> HelidepotInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> HelistationInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> OilRigInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> StationPropInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> SignalGreenInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> SignalRedInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> PathSignalGreenInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> PathSignalRedInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> SemaphoreGreenInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> SemaphoreRedInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> BuoyInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> LevelCrossingInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouse0Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouse1Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouse2Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouse3Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouse4Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouse5Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouseSnow0Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouseSnow1Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouseSnow2Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouseSnow3Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouseSnow4Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownHouseSnow5Instances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> StadiumInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> OfficeTowerInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> ChurchInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> ShedPlotInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownFountainInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TownParkInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TallFlatsInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> IndustryCoalInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> IndustryIronInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> IndustryWoodInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> IndustryForestInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> IndustryFarmInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> IndustryFactoryInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> IndustrySteelInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> IndustryPowerInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> TreeInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> BroadleafTreeInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> DyingTreeInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> DeadTreeInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> ConiferTreeInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> PalmTreeInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TObjectPtr<UInstancedStaticMeshComponent> CactusInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|World")
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> NativeTreeVariantInstances;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTD3D|Simulation")
    int64 WorldSeed = 1337;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTD3D|Simulation")
    int32 MapSizeTiles = 48;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|Authority",
        meta = (ToolTip = "OpenTTD is mandatory unless Unreal is explicitly launched with -TTD3DDemoSimulation."))
    bool bConnectToOpenTTD = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTD3D|OpenTTD",
        meta = (FilePathFilter = "exe", ToolTip = "Path to the bridge-enabled OpenTTD 16.0-RC2 executable. TTD3D_OPENTTD_EXE can also set this at runtime."))
    FString NativeOpenTTDExecutablePath;

    void SetSimSpeed(int32 Multiplier);
    int32 GetSimSpeed() const { return SimSpeedMultiplier; }

    bool QuickSave();
    bool QuickLoad();
    bool StartNativeNewGame(const FTtdOpenTTDNewGameOptions& Options);
    bool RequestNativeScriptCatalog(bool bGameScript, uint8 CompanySlot = 1);
    bool RequestNativeScriptSettings(bool bGameScript, uint8 CompanySlot = 1, uint32 Offset = 0, uint32 Limit = 16);
    bool SelectNativeScript(bool bGameScript, uint8 CompanySlot, const FString& Name, int32 Version);
    bool SetNativeScriptSetting(bool bGameScript, uint8 CompanySlot, const FString& Name, int32 Value);
    const FTtdOpenTTDScriptCatalog& GetNativeScriptCatalog(bool bGameScript) const { return NativeScriptCatalogs[bGameScript ? 1 : 0]; }
    const FTtdOpenTTDScriptSettings& GetNativeScriptSettings(bool bGameScript) const { return NativeScriptSettings[bGameScript ? 1 : 0]; }
    bool StartNativeMultiplayerHost(const FTtdOpenTTDNewGameOptions& Options,
        const Ttd3dBridge::MultiplayerHostConfigRecord& HostConfig, const FString& Password);
    bool StopNativeMultiplayerHost();
    bool SetNativeVehicleBreakdowns(uint8 Value);
    bool SetNativeEconomyInflation(bool bEnabled);
    bool SetNativeDisastersEnabled(bool bEnabled);
    bool SetNativeGameOption(const FString& Name, int32 Value);
    bool SetNativeStringGameOption(const FString& Name, const FString& Value, bool bResetToDefault = false);
    const FString& GetNativeClientNameFeedback() const { return NativeClientNameFeedback; }
    bool WasNativeClientNameUpdateSuccessful() const { return bNativeClientNameFeedbackSucceeded; }
    bool StartNativeScenarioEditor(const FTtdOpenTTDScenarioEditorOptions& Options);
    bool ReturnNativeToMainMenu();
    bool RequestNativeQuit();
    bool IsNativeQuitRequestPending() const { return bNativeQuitRequestPending; }
    const FString& GetNativeQuitFailure() const { return NativeQuitFailure; }
    bool ConnectNativeMultiplayer(const FString& Address, const FString& ClientName, const FString& Password = FString(), bool bJoinAsSpectator = false);
    bool SubmitNativeMultiplayerPassword(const FString& Password);
    bool DisconnectNativeMultiplayer();
    bool RequestMoveNativeMultiplayerCompany(uint8 CompanyId);
    bool RequestCreateNativeMultiplayerCompany();
    bool RequestSendNativeMultiplayerChat(uint32 DestinationType, uint32 DestinationId, const FString& Message);
    bool RequestNativeMultiplayerServerSearch(bool bInternet);
    bool RequestNativeMultiplayerServerPage(uint32 Offset);
    bool RequestNativeMultiplayerServerRefresh(const FString& Address);
    bool IsNativeMainMenu() const { return NativeOpenTTDSnapshot.NativeGameMode == 0; }
    const FTtdNativeTransparency& GetNativeTransparency() const { return NativeTransparency; }
    void ChangeNativeTransparency(ETtdTransparencyCategory Category, ETtdTransparencyAction Action);
    void ToggleUnlockedNativeTransparency();
    bool RequestNativeSavegameList();
    bool RequestNativeNewGRFCatalog(uint8 Kind);
    bool ModifyNativeNewGRFs(uint8 Operation, int32 Index);
    const TArray<Ttd3dBridge::NewGRFRecord>& GetNativeNewGRFs(uint8 Kind) const;
    bool RequestNativeNewGRFParameters(uint32 ActiveGRFIndex);
    bool ModifyNativeNewGRFParameter(uint32 ActiveGRFIndex, uint32 ParameterIndex, uint32 Value);
    const TArray<Ttd3dBridge::NewGRFParameterRecord>& GetNativeNewGRFParameters() const { return NativeNewGRFParameters; }
    bool NativeNewGRFUsesAction14Parameters() const { return (NativeNewGRFParameterFlags & 1u) != 0; }
    bool RequestNativeNewGRFContentRefresh();
    bool SetNativeNewGRFContentSelected(uint32 ContentId, bool bSelected);
    bool DownloadNativeNewGRFContent();
    bool CancelNativeNewGRFContentDownload();
    const TArray<Ttd3dBridge::NewGRFContentRecord>& GetNativeNewGRFOnlineContent() const { return NativeNewGRFOnlineContent; }
    uint32 GetNativeNewGRFOnlineContentState() const { return NativeNewGRFOnlineContentState; }
    uint32 GetNativeNewGRFOnlineContentTotalCount() const { return NativeNewGRFOnlineContentTotalCount; }
    uint32 GetNativeNewGRFContentDownloadTotalFiles() const { return NativeNewGRFContentDownloadTotalFiles; }
    uint32 GetNativeNewGRFContentDownloadCompletedFiles() const { return NativeNewGRFContentDownloadCompletedFiles; }
    uint64 GetNativeNewGRFContentDownloadTotalBytes() const { return NativeNewGRFContentDownloadTotalBytes; }
    uint64 GetNativeNewGRFContentDownloadedBytes() const { return NativeNewGRFContentDownloadedBytes; }
    bool RequestNativeFileList(uint8 FileType, uint32 Offset = 0);
    bool RequestNativeScenarioPreview(const FString& FilePath);
    const FTtdOpenTTDScenarioPreview& GetNativeScenarioPreview() const { return NativeScenarioPreview; }
    const FString& GetNativeScenarioPreviewPath() const { return NativeScenarioPreviewPath; }
    bool IsNativeScenarioPreviewPending() const { return bNativeScenarioPreviewPending; }
    bool RequestNativeFileLoadCheck(uint8 FileType, int32 Index);
    bool DispatchDesiredFileLoadCheck();
    void InvalidateFileLoadCheck();
    const FTtdOpenTTDLoadCheck& GetNativeFileLoadCheck() const { return NativeFileLoadCheck; }
    bool BrowseNativeFileDirectory(uint8 FileType, int32 Index);
    bool SaveNativeSavegame(const FString& Name);
    bool SaveNativeHeightmap(const FString& Name);
    bool LoadNativeSavegame(int32 Index);
    bool LoadNativeFile(uint8 FileType, int32 Index, bool bEditScenario = false, int32 HeightmapSizeXBits = 8, int32 HeightmapSizeYBits = 8, int32 HeightmapPeak = 30, int32 HeightmapRotation = 0);
    const TArray<FTtdOpenTTDSavegame>& GetNativeSavegames() const { return NativeSavegames; }
    const TArray<FTtdOpenTTDSavegame>& GetNativeFiles(uint8 FileType) const;
    uint32 GetNativeFileOffset(uint8 FileType) const { return FileType <= 2 ? NativeFileOffsets[FileType] : 0; }
    const FString& GetNativeFileDirectory(uint8 FileType) const { return NativeFileDirectories[FileType <= 2 ? FileType : 0]; }
    uint32 GetNativeFileTotalCount(uint8 FileType) const { return FileType <= 2 ? NativeFileTotalCounts[FileType] : 0; }
    const FString& GetPendingOverwriteSavegameName() const { return PendingOverwriteSavegameName; }
    uint8 GetPendingOverwriteSavegameFileType() const { return PendingOverwriteSavegameFileType; }
    const FString& GetPendingOverwriteSavegameDirectory() const { return PendingOverwriteSavegameDirectory; }
    void NewGame(int64 NewSeed);
    bool IsNativeOpenTTDViewActive() const { return bNativeOpenTTDViewActive; }
    uint32 GetNativeOpenTTDServerEpoch() const;
    bool IsNativeBridgeConnected() const;
    bool HasNativeRuntimeStateForCurrentSession() const;
    bool RequestNativeTown(ttd3d::sim::TileCoord Tile);
    bool RequestNativeEditorIndustry(ttd3d::sim::TileCoord Tile, uint8 IndustryType, uint8 Layout = 0);
    bool RequestNativeEditorObject(ttd3d::sim::TileCoord Tile, uint16 ObjectType, uint8 View = 0);
    bool RequestNativeRail(ttd3d::sim::TileCoord Tile, uint8 Track, bool bRemoveMode, uint8 RailType = 0, bool bQuoteOnly = false);
    bool RequestNativeRailDepot(ttd3d::sim::TileCoord Tile, uint8 Direction, uint8 RailType = 0, bool bQuoteOnly = false);
    bool RequestNativeTunnel(ttd3d::sim::TileCoord Tile, bool bRoad, uint8 RailType = 0, uint8 RoadType = 0, bool bQuoteOnly = false);
    bool RequestNativeBridge(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bRoad, uint8 BridgeType = 0, uint8 RailType = 0, uint8 RoadType = 0, bool bQuoteOnly = false, uint32 ExpectedMapGeneration = 0, bool bRequireExactTransportType = false);
    bool RequestNativeBridgeCandidates(const TtdNativeBridgeChooser::FToken& Token);
    void CancelNativeBridgeCandidates(const TtdNativeBridgeChooser::FToken& Token);
    bool ConsumeNativeBridgeCandidates(TtdNativeBridgeChooser::FToken& OutToken, FTtdOpenTTDBridgeCandidates& OutResponse);
    bool RequestNativeBridgeSpec(uint8 BridgeType, bool bRoad);
    bool RequestNativeBuyTrain(ttd3d::sim::TileCoord DepotTile, uint32 EngineId = UINT32_MAX);
    bool RequestNativeAttachWagon(uint32 WagonId, uint32 TrainId);
    bool RequestNativeMoveTrainPart(uint32 VehicleId, uint32 DestinationVehicleId);
    bool RequestNativeDetachTrainPart(uint32 VehicleId);
    bool RequestNativeSellTrainPart(uint32 VehicleId);
    bool RequestNativeSellTrainChain(uint32 VehicleId);
    bool RequestNativeRoadDepot(ttd3d::sim::TileCoord Tile, uint8 Direction, uint8 RoadType = 0, bool bQuoteOnly = false);
    bool RequestNativeBuyRoadVehicle(ttd3d::sim::TileCoord DepotTile, uint32 EngineId = UINT32_MAX);
    bool RequestNativeRoadStop(ttd3d::sim::TileCoord Tile, bool bTruckStop, uint8 Direction, uint8 RoadType = 0, bool bQuoteOnly = false, bool bDriveThrough = false);
    bool RequestNativeDock(ttd3d::sim::TileCoord Tile, bool bQuoteOnly = false);
    bool RequestNativeDockPreview(ttd3d::sim::TileCoord Tile);
    const FTtdNativeDockPreview& GetNativeDockPreview() const { return NativeDockPreview; }
    void InvalidateNativeDockPreview() { NativeDockPreview.Invalidate(); }
    bool RequestNativeShipDepot(ttd3d::sim::TileCoord Tile, uint8 Axis, bool bQuoteOnly = false);
    bool RequestNativeBuyShip(ttd3d::sim::TileCoord Tile, uint32 EngineId = UINT32_MAX);
    bool RequestNativeAirport(ttd3d::sim::TileCoord Tile, uint8 AirportType = 0, uint8 Layout = 0, bool bQuoteOnly = false);
    bool RequestNativeBuyAircraft(ttd3d::sim::TileCoord Tile, uint32 EngineId = UINT32_MAX);
    bool RequestNativeSellAircraft(uint32 VehicleId);
    bool RequestNativeSellRoadVehicle(uint32 VehicleId);
    bool RequestNativeSellShip(uint32 VehicleId);
    bool RequestNativeCloneVehicle(uint32 VehicleId, bool bShareOrders);
    bool RequestNativeCloneVehicleToDepot(uint32 VehicleId, ttd3d::sim::TileCoord DepotTile, bool bShareOrders);
    bool RequestNativeRefitVehicle(uint32 VehicleId, uint8 CargoType, uint8 Subtype = 0);
    bool RequestNativeStationOrder(uint32 VehicleId, uint32 StationId, uint8 OrderIndex, uint64 CorrelationRequestId = 0);
    TFunction<void(uint64 RequestId, bool bSucceeded)> OnNativeStationOrderComplete;
    bool RequestNativeConditionalOrder(uint32 VehicleId, uint8 OrderIndex);
    bool RequestNativeNearestDepotOrder(uint32 VehicleId, uint8 OrderIndex);
    bool RequestNativeVehicleStartStop(uint32 VehicleId);
    bool RequestNativeTrainReverse(uint32 VehicleId);
    bool RequestNativeSendTrainToDepot(uint32 VehicleId, bool bService);
    bool RequestNativeMassSendToDepot(uint8 VehicleType, bool bService);
    bool RequestNativeRenameVehicle(uint32 VehicleId, const FString& Name);
    bool RequestNativeCreateVehicleGroup(uint8 VehicleType, uint16 ParentGroup = UINT16_MAX);
    bool RequestNativeRenameVehicleGroup(uint16 GroupId, const FString& Name);
    bool RequestNativeRenameCompany(const FString& Name);
    bool RequestNativeRenamePresident(const FString& Name);
    bool RequestNativeDeleteVehicleGroup(uint16 GroupId);
    bool RequestNativeAssignVehicleGroup(uint32 VehicleId, uint16 GroupId, bool bAddSharedVehicles = false);
    bool RequestNativeSetAutoReplace(uint16 GroupId, uint16 FromEngine, uint16 ToEngine, bool bWhenOld);
    bool RequestNativeReplaceVehicle(uint32 VehicleId, bool bQuoteOnly);
    bool RequestNativeReplaceDepotVehicles(uint32 VehicleId, bool bQuoteOnly);
    bool GetNativeReplaceQuote(uint32 VehicleId, bool bDepotMass, int64& OutCost) const
    {
        if (!bNativeReplaceQuoteValid || NativeReplaceQuoteVehicleId != VehicleId || NativeReplaceQuoteIsDepotMass != bDepotMass) return false;
        OutCost = NativeReplaceQuoteCost;
        return true;
    }
    bool RequestNativeSetVehicleGroupFlag(uint16 GroupId, uint8 Flag, bool bValue, bool bRecursive = false);
    bool RequestNativeSetVehicleGroupParent(uint16 GroupId, uint16 ParentGroupId);
    bool RequestNativeVehicleClearOrders(uint32 VehicleId);
    bool RequestNativeMoveVehicleOrder(uint32 VehicleId, uint16 FromIndex, uint16 ToIndex);
    bool RequestNativeDeleteVehicleOrder(uint32 VehicleId, uint16 OrderIndex);
    bool RequestNativeSkipToVehicleOrder(uint32 VehicleId, uint16 OrderIndex);
    bool RequestNativeModifyVehicleOrder(uint32 VehicleId, uint16 OrderIndex, uint8 ModifyFlag, uint16 Data);
    bool RequestNativeChangeVehicleTimetable(uint32 VehicleId, uint16 OrderIndex, uint8 TimetableFlag, uint16 Data);
    bool RequestNativeBulkChangeVehicleTimetable(uint32 VehicleId, uint8 TimetableFlag, uint16 Data);
    bool RequestNativeSetVehicleTimetableAutofill(uint32 VehicleId, bool bEnable, bool bPreserveWaitTime);
    bool RequestNativeSetVehicleOnTime(uint32 VehicleId, bool bApplyToSharedVehicles = false);
    bool RequestNativeSetTimetableStart(uint32 VehicleId, int32 Year, uint8 Month, uint8 Day, bool bApplyToSharedVehicles = false);
    bool RequestNativeSetVehicleOrderRefit(uint32 VehicleId, uint16 OrderIndex, uint8 CargoType);
    bool RequestNativeRailLine(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 Track, bool bRemoveMode, uint8 RailType = 0, bool bQuoteOnly = false);
    bool RequestNativeSignal(ttd3d::sim::TileCoord Tile, uint8 SignalType, uint8 SignalVariant, bool bRemoveMode, bool bQuoteOnly = false);
    bool RequestNativeSignalLine(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End,
        uint8 Track, uint8 SignalType, uint8 SignalVariant, bool bAutofill, bool bRemoveMode, bool bQuoteOnly = false);
    bool RequestNativePause(bool bPause);
    bool RequestNativeFastForward(bool bEnable);
    bool RequestNativeFastForwardTab(bool bHeld);
    bool IsNativeFastForwardTabActive() const { return NativeFastForwardTabHold.IsActive(); }
    bool IsNativeFastForwardTabHeld() const { return NativeFastForwardTabHold.IsHeld(); }
    void CancelNativeFastForwardTabHold();
    bool RequestNativeRailStation(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 Axis, uint8 TrackCount, bool bRemoveMode, uint8 RailType = 0, bool bQuoteOnly = false, uint32 JoinStationId = UINT32_MAX, bool bAdjacent = false, bool bQueueWhenBusy = true, bool bUseExactRailType = false, uint32 ExpectedMapGeneration = 0);
    bool RequestNativeRailStationJoinCandidates(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 Axis, uint8 TrackCount, uint8 RailType, uint32 ExpectedMapGeneration);
    bool RequestNativeRailWaypoint(ttd3d::sim::TileCoord Tile, uint8 Axis, uint8 TrackCount = 1, bool bRemoveMode = false, bool bQuoteOnly = false);
    bool RequestNativeRailWaypointPreview(ttd3d::sim::TileCoord Tile, uint8 Axis, uint8 TrackCount);
    bool GetNativeRailWaypointPreview(ttd3d::sim::TileCoord Tile, uint8 Axis, uint8 TrackCount, int64& OutCost, bool& bOutPending) const;
    bool RequestNativeRoad(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 Axis, bool bRemoveMode = false, uint8 RoadType = 0, bool bQuoteOnly = false);
    bool RequestNativeRailConversion(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 RailType, bool bDiagonal);
    bool RequestNativeRoadConversion(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 RoadType, bool bDiagonal);
    bool RequestNativeConversionPreview(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bRoad, uint8 Type, bool bDiagonal);
    bool GetNativeConversionPreview(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bRoad, uint8 Type, bool bDiagonal, int64& OutCost, bool& bOutPending, bool& bOutResolved) const;
    bool RequestNativeTerraform(ttd3d::sim::TileCoord Tile, uint8 Slope, bool bRaise);
    bool RequestNativeLevelLand(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bDiagonal, bool bQuoteOnly);
    bool RequestNativeLoan(bool bBorrow, bool bMaximum);
    bool RequestNativeRemoveRoadStop(ttd3d::sim::TileCoord Tile, uint8 Width, uint8 Height, bool bTruckStop, bool bRemoveRoad = false, bool bQuoteOnly = false);
    bool RequestNativeBuildBuoy(ttd3d::sim::TileCoord Tile, bool bQuoteOnly = false);
    bool RequestNativeBuildRoadWaypoint(ttd3d::sim::TileCoord Tile, uint8 Axis, uint8 Width = 1, uint8 Height = 1, uint32 JoinStationId = UINT32_MAX, bool bAdjacent = false, bool bQuoteOnly = false);
    bool RequestNativeRemoveRoadWaypoint(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bQuoteOnly = false);
    bool RequestNativeRenameStation(uint32 StationId, const FString& Name);
    bool RequestNativeRenameDepot(uint32 DepotId, const FString& Name);
    bool RequestNativeCloneOrder(uint32 DestVehicleId, uint32 SourceVehicleId, uint8 CloneMode);
    bool RequestNativeForceTrainProceed(uint32 VehicleId);
    bool RequestNativeTurnRoadVehicle(uint32 VehicleId);
    bool RequestNativeOpenCloseAirport(uint32 StationId);
    bool RequestNativeMassStartStop(ttd3d::sim::TileCoord DepotTile, bool bStart, bool bVehicleListWindow, uint8 VehicleType);
    bool RequestNativeDepotMassSell(ttd3d::sim::TileCoord DepotTile, uint8 VehicleType);
    bool RequestNativeBuildObjectArea(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint16 ObjectType, uint8 View = 0, bool bDiagonal = false, bool bQuoteOnly = false);
    FString GetNativeTileDescription(ttd3d::sim::TileCoord Tile) const;
    uint32 GetNativeOpenTTDMapWidth() const { return NativeMapWidth; }
    uint32 GetNativeOpenTTDMapHeight() const { return NativeMapHeight; }
    uint8 GetNativeRailTypeForBuild(uint8 PreferredType) const;
    uint8 GetNativeRoadTypeForBuild(uint8 PreferredType) const;
    bool RequestNativeMapOverview();

    bool BuildTrackLine(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB, bool bRemoveMode = false);
    bool BuildSingleTrack(ttd3d::sim::TileCoord Tile, ttd3d::sim::Direction Dir, bool bRemoveMode = false);
    bool DemolishAtTile(ttd3d::sim::TileCoord Tile);
    bool DemolishArea(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bDiagonal);
    bool CycleSignalAtTile(ttd3d::sim::TileCoord Tile, bool bRemoveMode = false);
    bool BuildStationAtTile(ttd3d::sim::TileCoord Tile);
    bool BuildDepotAtTile(ttd3d::sim::TileCoord Tile, ttd3d::sim::Direction Facing = ttd3d::sim::Direction::E);
    bool BuildHqAtTile(ttd3d::sim::TileCoord Tile);
    void SetNativeHqYawDegrees(float YawDegrees) { NativeHqYawDegrees = YawDegrees; }
    bool BuildRoadLine(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB, bool bRemoveMode = false);
    bool BuildRoadDepotAtTile(ttd3d::sim::TileCoord Tile, ttd3d::sim::Direction Facing = ttd3d::sim::Direction::E);
    bool BuildBusStopAtTile(ttd3d::sim::TileCoord Tile);
    bool BuildTruckStopAtTile(ttd3d::sim::TileCoord Tile);
    bool BuyRoadVehicleAtTile(ttd3d::sim::TileCoord Tile, bool bIsBus, uint8 CargoSlot);
    bool RaiseLandAtTile(ttd3d::sim::TileCoord Tile);
    bool LowerLandAtTile(ttd3d::sim::TileCoord Tile);
    bool LevelLandArea(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB, bool bDiagonal = false, bool bQuoteOnly = false);
    bool BuyLandArea(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB, bool bDiagonal = false, bool bQuoteOnly = false);
    bool PlantNativeTreeArea(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB, uint8 TreeType = 0xFF, bool bDiagonal = false, bool bQuoteOnly = false);
    bool BuildNativeWaterLine(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB, uint8 WaterKind = 0, bool bDiagonal = false, bool bQuoteOnly = false);
    bool BuildNativeLock(ttd3d::sim::TileCoord Tile, bool bQuoteOnly = false);
    bool PlantTreeAtTile(ttd3d::sim::TileCoord Tile);

    bool BuyLocomotiveAtDepot(uint32 DepotId, uint8 ModelId, uint8 CargoSlot);
    bool AttachWagonToTrain(uint32 TrainId, uint8 CargoSlot);
    void ToggleTrainStartStop(uint32 TrainId);
    void ReverseTrain(uint32 TrainId);
    void SendTrainToDepot(uint32 TrainId);
    void SellTrain(uint32 TrainId);
    void AddStationOrderToTrain(uint32 TrainId, uint32 StationId);
    void ClearTrainOrders(uint32 TrainId);
    void ToggleRoadVehicleStartStop(uint32 VehicleId);
    void AddRoadVehicleOrderAtTile(uint32 VehicleId, ttd3d::sim::TileCoord Tile);
    void ClearRoadVehicleOrders(uint32 VehicleId);
    void SellRoadVehicle(uint32 VehicleId);
    void BorrowOrRepayLoan(int64 Delta);

    int32 FindDepotAtTile(ttd3d::sim::TileCoord Tile) const;
    int32 FindRoadDepotAtTile(ttd3d::sim::TileCoord Tile) const;
    int32 FindStationAtTile(ttd3d::sim::TileCoord Tile) const;
    int32 FindTrainNearTile(ttd3d::sim::TileCoord Tile) const;
    int32 FindRoadVehicleNearTile(ttd3d::sim::TileCoord Tile) const;
    int32 GetNewestTrainId() const;
    int32 GetNewestRoadVehicleId() const;

    void SetSunTimePreset(int32 Preset);
    int32 GetSunTimePreset() const { return SunTimePreset; }
    bool bShowFloatingSigns = true;
    bool bRightHandTraffic = true;

    FString GetTownName(uint32 TownId) const;
    FString GetStationName(uint32 StationId) const;
    FString GetIndustryName(uint8 CargoSlot) const;
    FString DescribeTileEntity(ttd3d::sim::TileCoord Tile) const;
    FString GetLastToastMessage() const { return LastToastMessage; }

    const ttd3d::sim::RenderSnapshot& GetSnapshot() const { return CachedSnapshot; }
    const FTtdOpenTTDRegionSnapshot& GetNativeOpenTTDSnapshot() const { return NativeOpenTTDSnapshot; }
    const TArray<Ttd3dBridge::ObjectSpecRecord>& GetNativeObjectSpecCatalog() const { return NativeObjectSpecCatalog; }
    bool IsNativeObjectSpecCatalogComplete() const { return bNativeObjectSpecCatalogLoaded; }
    uint32 GetNativeFleetSnapshotSerial() const { return NativeFleetSnapshotSerial; }
    uint32 GetNativeRegionSnapshotSerial() const { return NativeRegionSnapshotSerial; }
    const TArray<Ttd3dBridge::RefitOptionRecord>& GetNativeRefitOptions(uint32 VehicleId) const { return NativeRefitOptionsVehicleId == VehicleId ? NativeRefitOptions : EmptyNativeRefitOptions; }
    const TArray<uint16>& GetNativeAutoReplaceCandidates(uint16 FromEngineId) const { return NativeAutoReplaceCandidatesFromEngine == FromEngineId ? NativeAutoReplaceCandidates : EmptyNativeAutoReplaceCandidates; }
    FString GetNativeAutoReplaceSourceName(uint16 FromEngineId) const { return NativeAutoReplaceCandidatesFromEngine == FromEngineId ? NativeAutoReplaceCandidatesSourceName : FString(); }
    bool IsNativeAutoReplaceCandidatesReady(uint16 FromEngineId) const { return NativeAutoReplaceCandidatesFromEngine == FromEngineId && !bNativeAutoReplaceCandidatesPending; }
    bool RequestNativeAutoReplaceCandidates(uint16 FromEngineId);
    const TArray<Ttd3dBridge::NativeEntityRecord>& GetNativeEntityDirectory() const { return NativeEntityDirectory; }
    bool IsNativeEntityDirectoryComplete() const { return bNativeEntityDirectoryLoaded && NativeEntityDirectory.Num() >= static_cast<int32>(NativeEntityDirectoryTotalCount); }
    uint32 GetNativeEntityDirectoryRevision() const { return NativeEntityDirectoryRevision; }
    bool RequestNativeEntityDirectory();
    const TArray<Ttd3dBridge::MapSignRecord>& GetNativeMapSigns() const { return NativeMapSigns; }
    uint32 GetNativeMapSignRevision() const { return NativeMapSignRevision; }
    bool CanPlaceNativeMapSign() const;
    bool IsNativeMapSignCommandPending() const { return NativeMapSignRequest.IsPending(); }
    bool RequestPlaceNativeMapSign(ttd3d::sim::TileCoord Tile);
    bool RequestRenameNativeMapSign(uint32 SignId, uint32 Revision, const FString& Name, uint8 Colour);
    bool RequestNativeTownDetail(uint32 TownId, bool bForceRefresh = false);
    bool RequestNativeWaypointDetail(uint32 WaypointId, uint32 VehicleOffset = 0, uint32 VehiclePageSize = 32);
    void ClearNativeWaypointDetailRequest(uint32 WaypointId);
    bool RequestNativeWaypointRename(uint32 WaypointId, const FString& Name);
    bool SetNativeSignPresentation(uint8 DisplayOptions, uint8 FacilityOptions);
    const Ttd3dBridge::WaypointDetailRecord* GetNativeWaypointDetail(uint32 WaypointId) const;
    const TArray<Ttd3dBridge::VehicleRecord>& GetNativeWaypointVehicles() const { return NativeWaypointVehicles; }
    uint32 GetNativeWaypointVehicleTotalCount() const { return NativeWaypointVehicleTotalCount; }
    uint32 GetNativeWaypointVehicleOffset() const { return NativeWaypointVehicleOffset; }
    uint32 GetNativeWaypointVehicleRevision() const { return NativeWaypointVehicleRevision; }
    bool IsNativeWaypointDetailPending() const { return bNativeWaypointDetailPending; }
    void SetNativeWaypointCatchment(uint32 WaypointId, bool bVisible);
    bool IsNativeWaypointCatchmentVisible(uint32 WaypointId) const { return NativeWaypointCatchmentId == WaypointId; }
    bool RequestNativeIndustryDetail(uint32 IndustryId, bool bForceRefresh = false);
    const TtdNativeVehicleService::FState* GetNativeVehicleService(uint32 VehicleId) const;
    bool RequestNativeVehicleServiceChange(const TtdNativeVehicleService::FSelection& Selection,
        TtdNativeVehicleService::EAction Action, bool bControl);
    bool RequestNativeTownAction(uint32 TownId, uint8 Action, bool bQuoteOnly = false);
    bool RequestNativeTownRename(uint32 TownId, const FString& Name);
    bool RequestNativeTownExpansion(uint32 TownId, uint8 Mode);
    bool RequestNativeTownDeletion(uint32 TownId);
    FString GetNativeTownRenameDisplayName(uint32 TownId) const;
    bool IsNativeTownRenamePending(uint32 TownId) const;
    void SetNativeTownAuthorityZone(uint32 TownId, bool bVisible);
    bool IsNativeTownAuthorityZoneVisible(uint32 TownId) const { return NativeTownAuthorityZoneTownId == TownId; }
    void SetNativeTownCatchment(uint32 TownId, bool bVisible);
    bool IsNativeTownCatchmentVisible(uint32 TownId) const { return NativeTownCatchmentTownId == TownId; }
    const Ttd3dBridge::TownDetailRecord* GetNativeTownDetail(uint32 TownId) const;
    bool IsNativeTownDetailLoading(uint32 TownId) const;
    const Ttd3dBridge::IndustryDetailRecord* GetNativeIndustryDetail(uint32 IndustryId) const;
    bool IsNativeIndustryDetailLoading(uint32 IndustryId) const;
    bool HasNativeTownActionQuote(uint32 TownId, uint8 Action, int64& OutCost, bool& bOutAllowed, FString& OutError) const;
    FString GetLastNativeTownActionFeedback(uint32 TownId) const;
    const ttd3d::sim::SimulationEngine* GetEngine() const { return Engine.get(); }
    const ttd3d::presentation::WorldScaleConfig& GetWorldScaleConfig() const { return TrainController.Config(); }
    ttd3d::sim::TileCoord WorldToTile(const FVector& WorldPos) const;
    FVector TileToWorldCenter(ttd3d::sim::TileCoord Tile) const;
    float GetTerrainWorldZ(ttd3d::sim::TileCoord Tile) const;
    bool IsTileBuildable(ttd3d::sim::TileCoord Tile) const;
    bool HasRoadAtTile(ttd3d::sim::TileCoord Tile) const;
    bool HasDepotAtTile(ttd3d::sim::TileCoord Tile) const;
    bool HasAnyBuildingAtTile(ttd3d::sim::TileCoord Tile) const;
    bool CanBuildRailOnTile(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB) const;
    bool CanBuildRoadOnTile(ttd3d::sim::TileCoord Tile) const;
    void SetToast(const FString& Msg);
    void SetNativeErrorToast(const FString& Msg);
    void SetNativeConnectionToast(const FString& Msg);
    bool GetNativeVehicleWorldLocation(uint32 VehicleId, FVector& OutLocation) const;

    UFUNCTION(BlueprintCallable, Category = "TTD|Native")
    FString GetNativeErrorMessage() const { return NativeErrorBannerMessage; }

    void PlayUiAudioCue(uint8 CueKind);
    FString GetNativeLatestNewsTickerText() const;
    FString GetNativeSubsidiesTableText() const;
    FString GetNativeLeagueTableText() const;
    bool HasActiveNativeErrorPresentation() const { return bLastToastIsNativeError && !NativeErrorBannerMessage.IsEmpty(); }
    bool DismissNativeErrorPresentation();

    UMaterialInterface* GetGhostMaterial() const;
    UStaticMesh* GetPreviewMeshForTool(uint8 ToolModeIndex) const;
    UStaticMesh* GetPreviewPadMesh();
    UStaticMesh* GetPreviewArrowMesh();
    void UpdateNativePreviewOverlay(
        const ttd3d::presentation::NativePlacementPreviewResult& Preview,
        const ttd3d::sim::TileCoord& HoverTile,
        bool bVisible);

    static UStaticMesh* BuildProceduralMeshForTest(UObject* Outer, const ttd3d::presentation::MeshData& Data, const ttd3d::presentation::MeshData* Ground = nullptr);
    UInstancedStaticMeshComponent* GetNativeTreeInstances(
        ttd3d::presentation::NativeTreeFamily Family,
        uint32_t Variant) const;
    int32 GetNativeTreeVariantSlotCount() const { return NativeTreeVariantInstances.Num(); }
    void SetupProceduralVisualsForTest() { SetupProceduralVisuals(); }

protected:
    void EnsureEnvironmentLighting();
    void SetupProceduralVisuals();
    void LoadNativeTransparency();
    void SaveNativeTransparency() const;
    void ApplyNativeTransparency();
    void RefreshNativeTransparencyMode();
    void RebuildTerrainMesh();
    void RebuildStaticWorldMarkers();
    void RebuildTrackMeshIfNeeded();
    void RebuildRoadMeshIfNeeded();
    void SyncDynamicEntities();
    void UpdateNativeOpenTTDViewport(float DeltaTime);
    bool RequestNativeOpenTTDRegion(int32 X, int32 Y, uint32 Width, uint32 Height);
    void RebuildNativeOpenTTDWorld();
    void RebuildNativeOverviewTerrain();
    void SyncNativeOpenTTDVehicles();
    void UpdateNativeVehiclePresentation(float DeltaTime);
    void SetNativeOpenTTDViewActive();
    void ReframeNativeOpenTTDCamera();
    bool TryLaunchNativeOpenTTD();

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FTtdNativeRoadVehiclePresentationSyncTest;
    friend class FTtdNativeWaterSeamsTest;
    friend class FTtdNativeOverviewWindingTest;
    friend class FTtdNativeHotkeyErrorPresentationTest;
    friend class FTtdNativeHotkeyEscapeFenceTest;
#endif
    void RebuildNativeReservationMesh();

    struct FPendingNativeAction
    {
        TFunction<bool()> Submit;
        FString FailureMessage;
        float WaitedSeconds = 0.0f;
        uint32 TownRenameId = UINT32_MAX;
        TFunction<void()> OnDiscard;
        bool bFastForwardState = false;
        bool bFastForwardRequestedState = false;
    };

    struct FNativeVehiclePresentation
    {
        UInstancedStaticMeshComponent* Component = nullptr;
        int32 InstanceIndex = INDEX_NONE;
        uint8 VehicleType = 0;
        uint16 EngineType = 0;
        bool bIsAirborne = false;
        FVector StartLocation = FVector::ZeroVector;
        FVector TargetLocation = FVector::ZeroVector;
        FQuat StartRotation = FQuat::Identity;
        FQuat TargetRotation = FQuat::Identity;
        float StartYawDeg = 0.0f;
        float TargetYawDeg = 0.0f;
        float StartPitchDeg = 0.0f;
        float StartRollDeg = 0.0f;
    };

    bool QueueNativeAction(TFunction<bool()>&& Submit, const FString& SuccessMessage,
        const FString& FailureMessage = TEXT("OpenTTD could not accept the queued action."), uint32 TownRenameId = UINT32_MAX,
        TFunction<void()> OnDiscard = {}, bool bFastForwardState = false, bool bFastForwardRequestedState = false);
    bool SubmitOrQueueNativeAction(TFunction<bool()>&& Submit, const FString& SuccessMessage,
        const FString& FailureMessage, uint32 TownRenameId = UINT32_MAX,
        TFunction<void()> OnDiscard = {}, bool bFastForwardState = false, bool bFastForwardRequestedState = false);
    bool DispatchPendingNativeAction(float DeltaTime);
    void InvalidateNativeOpenTTDSession(const FString& Reason);
    void ResetNativeMapSigns();
    bool SubmitNativeMapSignAction(TFunction<bool()>&& Submit, const FString& Failure);
    void ConsumeNativeMapSigns();
    void CompleteNativeMapSignCommand(const FTtdOpenTTDCommandResult& Result);

    std::unique_ptr<ttd3d::sim::SimulationEngine> Engine;
    std::unique_ptr<ttd3d::sim::SimulationRunner> Runner;
    std::unique_ptr<FTtdOpenTTDClient> NativeOpenTTDClient;
    FProcHandle NativeOpenTTDProcessHandle;
    uint32 NativeOpenTTDProcessId = 0;
    bool bNativeQuitRequestPending = false;
    bool bNativeQuitRequestAccepted = false;
    uint32 NativeQuitRequestEpoch = 0;
    bool bLastToastIsNativeConnectionStatus = false;
    bool bLastToastIsNativeError = false;
    FString NativeQuitFailure;
    float NativeOpenTTDWindowHideCheckSeconds = 0.0f;
    FTtdOpenTTDRegionSnapshot NativeOpenTTDSnapshot{};
    FString NativeClientNameFeedback;
    bool bNativeClientNameFeedbackSucceeded = false;
    int32 NativeClientNameFeedbackSequence = 0;
    TArray<FTtdOpenTTDSavegame> NativeSavegames;
    TArray<FTtdOpenTTDSavegame> NativeScenarios;
    TArray<FTtdOpenTTDSavegame> NativeHeightmaps;
    FTtdOpenTTDScenarioPreview NativeScenarioPreview{};
    FString NativeScenarioPreviewPath;
    bool bNativeScenarioPreviewPending = false;
    FTtdOpenTTDLoadCheck NativeFileLoadCheck{};
    ttd3d::presentation::FileLoadCheckPolicy<FString> NativeFileLoadCheckPolicy;
    uint32 NativeFileOffsets[3]{};
    FString NativeFileDirectories[3];
    uint32 NativeFileTotalCounts[3]{};
    TArray<Ttd3dBridge::RefitOptionRecord> NativeRefitOptions;
    TArray<Ttd3dBridge::RefitOptionRecord> EmptyNativeRefitOptions;
    TArray<uint16> NativeAutoReplaceCandidates;
    TArray<uint16> EmptyNativeAutoReplaceCandidates;
    FString NativeAutoReplaceCandidatesSourceName;
    TArray<Ttd3dBridge::NativeEntityRecord> NativeEntityDirectory;
    TArray<Ttd3dBridge::MapSignRecord> NativeMapSigns;
    TArray<Ttd3dBridge::MapSignRecord> NewNativeMapSigns;
    uint32 NativeMapSignRevision = 0;
    uint32 LatestNativeMapSignRevision = 0;
    uint32 NativeMapSignReadRevision = 0;
    uint32 NativeMapSignCursor = 0;
    uint32 PendingOpenNativeMapSignId = Ttd3dBridge::MAP_SIGN_NONE;
    FTtdNativeMapSignRequest NativeMapSignRequest;
    TArray<Ttd3dBridge::ObjectSpecRecord> NativeObjectSpecCatalog;
    TArray<Ttd3dBridge::NewGRFRecord> NativeActiveNewGRFs;
    TArray<Ttd3dBridge::NewGRFRecord> NativeInstalledNewGRFs;
    TArray<Ttd3dBridge::NewGRFParameterRecord> NativeNewGRFParameters;
    FTtdOpenTTDScriptCatalog NativeScriptCatalogs[2];
    FTtdOpenTTDScriptSettings NativeScriptSettings[2];
    TArray<Ttd3dBridge::NewGRFContentRecord> NativeNewGRFOnlineContent;
    uint32 NativeNewGRFParameterTotal = 0;
    uint32 NativeNewGRFParameterFlags = 0;
    uint32 NativeNewGRFParameterGRFIndex = UINT32_MAX;
    uint32 NativeNewGRFOnlineContentState = Ttd3dBridge::NewGRFContentIdle;
    uint32 NativeNewGRFOnlineContentTotalCount = 0;
    uint32 NativeNewGRFContentDownloadTotalFiles = 0;
    uint32 NativeNewGRFContentDownloadCompletedFiles = 0;
    uint64 NativeNewGRFContentDownloadTotalBytes = 0;
    uint64 NativeNewGRFContentDownloadedBytes = 0;
    uint32 NativeNewGRFContentNextPollOffset = 0;
    float NativeNewGRFContentPollSeconds = 0.0f;
    int32 PendingNativeNewGRFOperation = INDEX_NONE;
    uint32 NativeNewGRFTotals[2]{};
    uint8 PendingNativeNewGRFKind = UINT8_MAX;
    uint32 NativeObjectSpecCatalogTotalCount = 0;
    bool bNativeObjectSpecRequestPending = false;
    bool bNativeObjectSpecCatalogLoaded = false;
    uint32 NativeEntityDirectoryTotalCount = 0;
    bool bNativeEntityDirectoryRequestPending = false;
    float NativeEntityDirectoryPendingSeconds = 0.0f;
    bool bNativeEntityDirectoryLoaded = false;
    bool bNativeAuthorityOverviewRefreshPending = false;
    bool bNativeMapOverviewRequestTracked = false;
    uint32 NativeEntityDirectoryRevision = 0;
    Ttd3dBridge::TownDetailRecord NativeTownDetail{};
    uint32 NativeTownAuthorityZoneTownId = UINT32_MAX;
    uint32 NativeTownCatchmentTownId = UINT32_MAX;
    uint32 NativeWaypointCatchmentId = UINT32_MAX;
    Ttd3dBridge::WaypointDetailRecord NativeWaypointDetail{};
    uint32 NativeWaypointDetailId = UINT32_MAX;
    uint32 NativeWaypointDetailRequestedId = UINT32_MAX;
    uint32 NativeWaypointDetailRequestedOffset = 0;
    uint32 NativeWaypointDetailRequestedPageSize = 0;
    uint32 NativeWaypointDetailRequestedVehicleRevision = 0;
    uint32 NativeWaypointDetailExpectedMapGeneration = 0;
    uint32 NativeWaypointDetailExpectedServerEpoch = 0;
    bool bNativeWaypointDetailPending = false;
    bool bNativeWaypointDetailRequestInFlight = false;
    uint32 NativeWaypointDetailInFlightId = UINT32_MAX;
    uint32 NativeWaypointDetailInFlightOffset = 0;
    uint32 NativeWaypointDetailInFlightPageSize = 0;
    uint32 NativeWaypointDetailInFlightMapGeneration = 0;
    uint32 NativeWaypointDetailInFlightServerEpoch = 0;
    uint32 NativeWaypointDetailInFlightVehicleRevision = 0;
    TArray<Ttd3dBridge::VehicleRecord> NativeWaypointVehicles;
    uint32 NativeWaypointVehicleTotalCount = 0;
    uint32 NativeWaypointVehicleOffset = 0;
    uint32 NativeWaypointVehicleRevision = 0;
    TtdNativeBridgeChooser::FToken NativeBridgeCandidatesDesired;
    TtdNativeBridgeChooser::FToken NativeBridgeCandidatesSubmitted;
    bool bNativeBridgeCandidatesInFlight = false;
    bool bNativeBridgeCandidatesNeedsDispatch = false;
    bool bNativeBridgeCandidatesResultReady = false;
    double NativeBridgeCandidatesStartedSeconds = 0.0;
    FTtdOpenTTDBridgeCandidates NativeBridgeCandidatesResult;
    uint32 NativeMapOverviewAuthorityTownId = UINT32_MAX;
    uint32 NativeMapOverviewRequestedTownId = UINT32_MAX;
    uint32 NativeMapOverviewRequestedGeneration = 0;
    uint32 NativeMapOverviewRequestedWidth = 0;
    uint32 NativeMapOverviewRequestedHeight = 0;
    uint32 NativeTownDetailId = UINT32_MAX;
    uint32 NativeTownDetailRequestedId = UINT32_MAX;
    bool bNativeTownDetailPending = false;
    TMap<uint32, FString> NativeTownRenamePendingNames;
    uint32 ServiceMapGeneration = 0;
    uint32 ServiceServerEpoch = 0;
    uint32 ServiceFleetSerial = 0;
    void UpdateNativeVehicleServiceSelection();
    TArray<uint64> PendingStationOrderRequestIds;
    TtdNativeVehicleService::FState NativeVehicleService;
    TtdNativeVehicleService::FTarget VehicleServiceTarget(uint32 VehicleId) const;
    TSet<uint32> NativeTownRenameAwaitingReadbackIds;
    Ttd3dBridge::IndustryDetailRecord NativeIndustryDetail{};
    uint32 NativeIndustryDetailId = UINT32_MAX;
    uint32 NativeIndustryDetailRequestedId = UINT32_MAX;
    bool bNativeIndustryDetailPending = false;
    uint32 NativeTownActionQuoteTownId = UINT32_MAX;
    uint8 NativeTownActionQuoteAction = UINT8_MAX;
    int64 NativeTownActionQuoteCost = 0;
    bool bNativeTownActionQuoteValid = false;
    bool bNativeTownActionQuoteAllowed = false;
    FString NativeTownActionQuoteError;
    uint32 NativeTownActionFeedbackTownId = UINT32_MAX;
    FString NativeTownActionFeedback;
    void ResetNativeTownIndustryDetailCache();
    uint32 NativeRefitOptionsVehicleId = UINT32_MAX;
    uint32 NativeRefitOptionsRequestedVehicleId = UINT32_MAX;
    uint16 NativeAutoReplaceCandidatesFromEngine = UINT16_MAX;
    uint16 NativeAutoReplaceCandidatesRequestedFromEngine = UINT16_MAX;
    bool bNativeAutoReplaceCandidatesPending = false;
    bool bNativeAutoReplaceCandidatesTruncated = false;
    uint32 NativeReplaceQuoteVehicleId = UINT32_MAX;
    int64 NativeReplaceQuoteCost = 0;
    bool bNativeReplaceQuoteValid = false;
    bool NativeReplaceQuoteIsDepotMass = false;
    FString PendingNativeSavegameName;
    FString PendingNativeSavegameDirectory;
    FString PendingOverwriteSavegameName;
    FString PendingOverwriteSavegameDirectory;
    uint8 PendingNativeSavegameFileType = UINT8_MAX;
    uint8 PendingOverwriteSavegameFileType = UINT8_MAX;
    TMap<FIntPoint, FTtdOpenTTDRegionSnapshot> NativeChunkCache;
    TSet<FIntPoint> NativeDirtyChunks;
    TArray<FPendingNativeAction> PendingNativeActions;
    FTtdNativeFastForwardRequestState NativeFastForwardRequestState;
    FTtdNativeFastForwardTabHold NativeFastForwardTabHold;
    FTtdNativeFastForwardReleaseFence NativeFastForwardReleaseFence;
    FTtdNativeDockPreview NativeDockPreview;
    ttd3d::sim::TileCoord NativeWaypointPreviewTile{};
    uint8 NativeWaypointPreviewAxis = 0;
    uint8 NativeWaypointPreviewTrackCount = 0;
    int64 NativeWaypointPreviewCost = 0;
    bool bNativeWaypointPreviewPending = false;
    bool bNativeWaypointPreviewValid = false;
    ttd3d::sim::TileCoord NativeConversionPreviewStart{};
    ttd3d::sim::TileCoord NativeConversionPreviewEnd{};
    uint8 NativeConversionPreviewType = 0;
    bool bNativeConversionPreviewRoad = false;
    bool bNativeConversionPreviewDiagonal = false;
    int64 NativeConversionPreviewCost = 0;
    bool bNativeConversionPreviewPending = false;
    bool bNativeConversionPreviewValid = false;
    bool bNativeConversionPreviewResolved = false;

    ttd3d::presentation::TerrainMeshBuilder TerrainBuilder{};
    ttd3d::presentation::TrackMeshBuilder TrackBuilder{};
    ttd3d::presentation::TrainViewController TrainController{};
    ttd3d::presentation::StationPropRenderer PropRenderer{};

    ttd3d::sim::RenderSnapshot CachedSnapshot{};
    ttd3d::presentation::MeshData CachedTerrainMesh{};
    ttd3d::presentation::MeshData CachedTrackMesh{};
    ttd3d::presentation::MeshData CachedRoadMesh{};
    ttd3d::presentation::MeshData NativeTerrainMesh{};
    ttd3d::presentation::MeshData NativeWaterMesh{};
    ttd3d::presentation::MeshData NativeFarTerrainMesh{};
    ttd3d::presentation::MeshData NativeFarWaterMesh{};
    ttd3d::presentation::MeshData NativeTrackMesh{};
    ttd3d::presentation::MeshData NativeReservationMesh{};
    ttd3d::presentation::MeshData NativeRoadMesh{};
    ttd3d::presentation::MeshData NativeStructureMesh{};
    ttd3d::presentation::MeshData NativeBridgeSpanMesh{};
    ttd3d::presentation::MeshData NativeBridgeTrackMesh{};
    TOptional<uint32> NativeCatenaryLayoutHash;
    bool bNativeCatenaryDetailed = true;
    std::vector<ttd3d::presentation::TrainVisualState> CachedTrainPoses{};
    std::vector<ttd3d::presentation::PropInstanceData> CachedProps{};

    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> GeneratedMeshes;

    UPROPERTY()
    TObjectPtr<class UMaterialInterface> CookedVertexColorMat;

    UPROPERTY()
    TObjectPtr<class UMaterialInterface> CookedTerrainMat;

    UPROPERTY()
    TObjectPtr<class UMaterialInterface> CookedWaterMat;

    UPROPERTY()
    TObjectPtr<class UMaterialInterface> CookedRoadMat;

    UPROPERTY()
    TObjectPtr<class UMaterialInterface> CookedBuildingMat;

    UPROPERTY()
    TObjectPtr<class UMaterialInterface> CookedVehicleMat;

    UPROPERTY()
    TObjectPtr<class UStaticMesh> PreviewPadMesh;

    UPROPERTY()
    TObjectPtr<class UStaticMesh> PreviewArrowMesh;

    UPROPERTY()
    TObjectPtr<class UMaterialInterface> CookedGhostMat;

    UPROPERTY()
    TObjectPtr<class UMaterialInterface> CookedTransparencyMat;

    UPROPERTY(Transient)
    TObjectPtr<class UMaterialInstanceDynamic> InvisibleSceneMat;

    UPROPERTY(Transient)
    TMap<TObjectPtr<UMeshComponent>, TObjectPtr<UMaterialInterface>> NativeSolidMaterials;

    FTtdNativeTransparency NativeTransparency;
    bool bNativeTransparencyAppliedInGame = false;

    int32 SimSpeedMultiplier = 1;
    bool bNativeOpenTTDViewActive = false;
    bool bLoggedNativeOpenTTDSnapshot = false;
    int32 NativeRegionX = -1;
    int32 NativeRegionY = -1;
    int32 NativeFocusChunkX = 0;
    int32 NativeFocusChunkY = 0;
    uint32 NativeRegionWidth = 0;
    uint32 NativeRegionHeight = 0;
    uint32 NativeMapWidth = 0;
    uint32 NativeMapHeight = 0;
    uint32 NativeMapGeneration = 0;
    uint32 NativeSessionEpoch = 0;
    bool bNativeRuntimeStateSeen = false;
    bool bPendingNativeMapReframe = false;
    bool bNativeInitialOverviewRequested = false;
    bool bNativeOverviewReframePending = false;
    bool bNativeInitialOverviewAttemptLogged = false;
    uint32 NativeTileHash = 0;
    uint32 NativeReservationHash = UINT32_MAX;
    float NativeConnectRetrySeconds = 0.0f;
    float NativeConnectElapsedSeconds = 0.0f;
    float NativeOpenTTDLaunchWaitSeconds = 0.0f;
    bool bNativeOpenTTDLaunchAttempted = false;
    bool bNativeOpenTTDConnectedOnce = false;
    bool bNativeOpenTTDLaunchTimeoutReported = false;
    float NativeRequestIntervalSeconds = 0.0f;
    int32 NativeFastFleetPollCounter = 0;
    float NativeHqYawDegrees = 0.0f;
    float NativeMultiplayerServerPollSeconds = -1.0f;
    float NativeVehicleInterpolationElapsed = 0.0f;
    float NativeVehicleInterpolationDuration = 1.0f;
    TMap<uint32, FNativeVehiclePresentation> NativeVehiclePresentations;
    bool bHasNativeFleetSnapshot = false;
    ttd3d::presentation::NativeRegionPacing NativeRegionPacing;
    uint32 NativeFleetSnapshotSerial = 0;
    uint32 NativeRegionSnapshotSerial = 0;
    int32 PendingNativeFileListType = -1;
    uint32 PendingNativeFileListOffset = 0;
    float NativeMapRetrySeconds = 0.0f;
    int32 SunTimePreset = 1;  // 0=Morning, 1=Midday, 2=Golden Hour
    uint64 LastTopologyVersion = UINT64_MAX;
    uint64 LastRoadVersion = UINT64_MAX;
    uint64 LastMapVersion = UINT64_MAX;
    TSet<FIntPoint> OccupiedTownBuildingTiles;
    TSet<FIntPoint> BusStopTiles;
    TSet<FIntPoint> TruckStopTiles;
    FTtdNativePauseFeedback NativeSubmissionToast;
    FString LastToastMessage = TEXT("Welcome to TTD3D! Right-drag to pan, Wheel to zoom, A=AutoRail, Q/W/E=Land.");
    FString NativeErrorBannerMessage;
    double NativeErrorBannerTimestampSeconds = 0.0;
    uint32 PendingNewGameSessionEpoch = 0;
    uint32 PendingNewGamePreviousMapGeneration = 0;
    bool bNativeGenerationToastPending = false;
    uint8 PendingNewGameMapX = 8;
    uint8 PendingNewGameMapY = 8;
    uint8 PendingNewGameLandscape = 0;
};
