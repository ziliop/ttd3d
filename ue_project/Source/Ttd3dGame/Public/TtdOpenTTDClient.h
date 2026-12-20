#pragma once

#include "CoreMinimal.h"

#include "ttd3d_bridge_protocol.h"
#include "TtdNativeCommandTimeout.h"
#include "TtdNativeVehicleServiceState.h"

/** Format OpenTTD's host invite-code lifecycle for the multiplayer HUD. */
FText Ttd3dNativeHostInviteCodeStatusText(uint8 CodeState, const FString& InviteCode);
uint32 Ttd3dNativeCommandTargetEntityId(Ttd3dBridge::RequestKind Kind, int32 RequestX,
	uint32 RequestStationId = UINT32_MAX, uint32 RequestArgument = UINT32_MAX);

struct FTtdOpenTTDNewGameOptions
{
	uint8 MapX = 8;
	uint8 MapY = 8;
	uint8 Landscape = 0;
	uint8 LandGenerator = 1;
	uint8 Smoothness = 1;
	uint8 Variety = 2;
	uint8 NumberTowns = 2;
	uint8 IndustryDensity = 4;
	uint8 AverageHeight = 0;
	uint8 AmountOfRivers = 2;
	uint8 TerrainType = 1;
	uint8 SeaLakes = 2;
	uint8 CustomTerrainType = 30;
	uint8 CustomSeaLevel = 1;
	uint16 CustomTownNumber = 15;
	uint16 CustomIndustryNumber = 25;
	uint32 GenerationSeed = MAX_uint32;
	int32 StartingYear = 1950;
	uint8 SnowCoverage = 50;
	uint8 DesertCoverage = 50;
	uint8 WaterBorders = 16;
	uint8 WaterBorderPreset = 0;
	uint8 FreeformEdges = 1;
};

struct FTtdOpenTTDScenarioEditorOptions
{
	uint8 MapX = 8;
	uint8 MapY = 8;
	uint8 Landscape = 0;
	uint8 LandGenerator = 1;
	uint8 Smoothness = 1;
	uint8 Variety = 2;
	int32 StartingYear = 1950;
	uint8 FlatHeight = 1;
	bool bRandomTerrain = false;
};

struct FTtdOpenTTDRegionSnapshot
{
	Ttd3dBridge::Status Status = Ttd3dBridge::Status::Unavailable;
	uint32 TownCatchmentId = UINT32_MAX;
	uint32 MapWidth = 0;
	uint32 MapHeight = 0;
	uint32 MapGeneration = 0;
	uint32 MapSignRevision = 0;
	int32 CalendarYear = 1950;
	int32 StartingYear = 1950;
	uint8 SnowCoverage = 50;
	uint8 DesertCoverage = 50;
	uint8 WaterBorders = 16;
	uint8 WaterBorderPreset = 0;
	bool bFreeformEdges = true;
	uint8 NewGameMapX = 8;
	uint8 NewGameMapY = 8;
	uint8 CalendarMonth = 0;
	uint8 CalendarDay = 1;
	uint8 TimetableMode = 0;
	uint8 Landscape = 0;
	uint8 LandGenerator = 1;
	uint8 TerrainSmoothness = 1;
	uint8 TerrainVariety = 2;
	uint8 NumberTowns = 2;
	uint8 IndustryDensity = 4;
	uint8 AverageHeight = 0;
	uint8 AmountOfRivers = 2;
	uint8 TerrainType = 1;
	uint8 SeaLakes = 2;
	uint8 CustomTerrainType = 30;
	uint8 CustomSeaLevel = 1;
	uint16 CustomTownNumber = 15;
	uint16 CustomIndustryNumber = 25;
	uint32 GenerationSeed = 0;
	uint8 NativeGameMode = 0; // OpenTTD GameMode: Menu, Normal, Editor, Bootstrap.
	Ttd3dBridge::NativeSignPresentationRecord NativeSignPresentation{};
	bool bNativeNetworking = false;
	bool bNativeNetworkServer = false;
	uint8 NativeHostState = 0;
	uint8 NativeHostInviteCodeState = 0;
	uint8 NativeHostVisibility = 0;
	FString NativeHostInviteCode;
	FString NativeHostError;
	Ttd3dBridge::MultiplayerStatusRecord Multiplayer{};
	uint32 MultiplayerLocalClientId = UINT32_MAX;
	bool bMultiplayerCanCreateCompany = false;
	TArray<Ttd3dBridge::MultiplayerCompanyRecord> MultiplayerCompanies;
	TArray<Ttd3dBridge::MultiplayerClientRecord> MultiplayerClients;
	TArray<Ttd3dBridge::MultiplayerChatRecord> MultiplayerChat;
	uint32 MultiplayerChatNextSequence = 0;
	uint32 MultiplayerServerSearchState = 0;
	uint32 MultiplayerServerSource = 0;
	uint32 MultiplayerServerGeneration = 0;
	uint32 MultiplayerServerTotalCount = 0;
	uint32 MultiplayerServerOffset = 0;
	bool bMultiplayerServersTruncated = false;
	TArray<Ttd3dBridge::MultiplayerServerRecord> MultiplayerServers;
	uint8 NativeTreeTypeBase = 0;
	uint8 NativeTreeTypeCount = 0;
	uint8 VehicleBreakdowns = 1; // OpenTTD difficulty.vehicle_breakdowns: None, Reduced, Normal.
	bool bEconomyInflation = false; // OpenTTD economy.inflation.
	bool bDisastersEnabled = false; // OpenTTD difficulty.disasters.
	TArray<Ttd3dBridge::SharedState::GameOptionRecord> GameOptions;
	uint32 GameOptionsTotalCount = 0;
	bool bGameOptionsTruncated = false;
	TArray<Ttd3dBridge::SharedState::GameOptionStringRecord> GameOptionStrings;
	uint32 GameOptionStringsTotalCount = 0;
	bool bGameOptionStringsTruncated = false;
	uint8 LocalCompany = 0xFF;
	bool bCompanyValid = false;
	bool bPaused = false;
	bool bFastForward = false;
	int64 CompanyMoney = 0;
	int64 CompanyLoan = 0;
	FString NativeCompanyName;
	FString NativePresidentName;
	TArray<Ttd3dBridge::TileRecord> Tiles;
	TArray<Ttd3dBridge::VehicleRecord> Vehicles;
	TArray<Ttd3dBridge::VehicleRecord> TrainFleetVehicles;
	TArray<Ttd3dBridge::VehicleRecord> RoadFleetVehicles;
	TArray<Ttd3dBridge::VehicleRecord> ShipFleetVehicles;
	TArray<Ttd3dBridge::VehicleRecord> AircraftFleetVehicles;
	TArray<Ttd3dBridge::NativeEntityRecord> Entities;
	TArray<Ttd3dBridge::StationCargoRecord> StationCargo;
	TArray<Ttd3dBridge::VehicleDetailRecord> VehicleDetails;
	TArray<Ttd3dBridge::GroupRecord> Groups;
	TArray<Ttd3dBridge::AutoReplaceRuleRecord> AutoReplaceRules;
	TArray<Ttd3dBridge::CompanyFinanceYearRecord> FinanceYears;
	TArray<Ttd3dBridge::SubsidyRecord> Subsidies;
	uint32 SubsidiesTotalCount = 0;
	bool bSubsidiesTruncated = false;
	TArray<Ttd3dBridge::MapOverviewRecord> MapOverview;
	TArray<Ttd3dBridge::VehicleOrderRecord> VehicleOrders;
	TArray<Ttd3dBridge::EngineRecord> Engines;
	TArray<Ttd3dBridge::EngineRecord> TrainEngines;
	TArray<Ttd3dBridge::EngineRecord> RoadEngines;
	TArray<Ttd3dBridge::EngineRecord> ShipEngines;
	TArray<Ttd3dBridge::EngineRecord> AircraftEngines;
	TArray<Ttd3dBridge::CargoRecord> Cargos;
	TArray<Ttd3dBridge::AirportRecord> Airports;
	TArray<Ttd3dBridge::RailTypeRecord> RailTypes;
	TArray<Ttd3dBridge::RoadTypeRecord> RoadTypes;
	TArray<Ttd3dBridge::IndustryTypeRecord> IndustryTypes;
	TArray<Ttd3dBridge::ObjectSpecRecord> ObjectSpecs;
	uint32 ObjectSpecsTotalCount = 0;
	uint32 ObjectSpecsAvailableCount = 0;
	uint32 ObjectSpecsOffset = 0;
	bool bObjectSpecsTruncated = false;
	TArray<Ttd3dBridge::HighScoreRecord> HighScores;
	TArray<Ttd3dBridge::NewsRecord> News;
	bool bVehiclesTruncated = false;
	bool bStationCargoTruncated = false;
	bool bVehicleDetailsTruncated = false;
	bool bGroupsTruncated = false;
	bool bAutoReplaceRulesTruncated = false;
	bool bVehicleOrdersTruncated = false;
	bool bEnginesTruncated = false;
	bool bAirportsTruncated = false;
	bool bRailTypesTruncated = false;
	bool bRoadTypesTruncated = false;
};

struct FTtdOpenTTDBridgeSpec
{
	FString Name;
	uint32 SpeedKmh = 0;
	uint32 AvailabilityYear = 0;
	uint16 MinLength = 0;
	uint16 MaxLength = 0;
	bool bAvailable = false;
};

struct FTtdOpenTTDBridgeCandidates
{
	int32 Sequence = 0;
	uint32 ExpectedMapGeneration = 0;
	uint32 ResponseMapGeneration = 0;
	bool bSucceeded = false;
	bool bTimedOut = false;
	uint32 ErrorStringId = 0xFFFFFFFFu;
	uint32 ExtraErrorStringId = 0xFFFFFFFFu;
	int64 Cost = 0;
	FString ErrorMessage;
	FString ExtraErrorMessage;
	TArray<Ttd3dBridge::BridgeCandidateRecord> Candidates;
};

struct FTtdOpenTTDCommandResult
{
	int32 Sequence = 0;
	Ttd3dBridge::RequestKind Kind = Ttd3dBridge::RequestKind::None;
	bool bSucceeded = false;
	bool bQuoteOnly = false;
	bool bStringGameOption = false;
	bool bStringGameOptionResetToDefault = false;
	uint8 NativeWaterClass = 1; // WaterClass: Sea=0, Canal=1, River=2.
	uint32 VehicleId = UINT32_MAX;
	uint32 TargetEntityId = UINT32_MAX;
	uint32 DockQuoteFootprint = Ttd3dBridge::DOCK_QUOTE_NONE;
	uint32 MapGeneration = 0;
	TtdNativeVehicleService::FTarget ServiceTarget;
	uint32 MapSignRevision = 0;
	uint8 ActionIndex = UINT8_MAX;
	uint8 ScriptKind = 0;
	uint8 ScriptSlot = 0;
	int64 Cost = 0;
	uint32 ErrorStringId = 0xFFFFFFFFu;
	uint32 ExtraErrorStringId = 0xFFFFFFFFu;
	FString StringGameOptionName;
	FString ErrorMessage;
	FString ExtraErrorMessage;
	FTtdOpenTTDBridgeSpec BridgeSpec;
};

struct FTtdOpenTTDMapSignPage
{
	uint32 MapGeneration = 0;
	uint32 Revision = 0;
	uint32 NextCursor = Ttd3dBridge::MAP_SIGN_NONE;
	bool bValid = false;
	TArray<Ttd3dBridge::MapSignRecord> Records;
};

struct FTtdOpenTTDSavegame
{
	FString Name;
	FString Directory;
	int64 ModifiedTime = 0;
};

struct FTtdOpenTTDScenarioPreview
{
	bool bValid = false;
	bool bCheckable = false;
	uint32 MapWidth = 0;
	uint32 MapHeight = 0;
	int32 StartingYear = 0;
	uint8 Landscape = 0;
	uint8 GrfCompatibility = 0;
	uint16 GrfCount = 0;
	FString Error;
};

struct FTtdOpenTTDLoadCheck
{
	FString Name;
	FString Directory;
	FString Error;
	uint8 FileType = 0;
	bool bValid = false;
	bool bCheckable = false;
	bool bAllowed = false;
	uint32 MapWidth = 0;
	uint32 MapHeight = 0;
	int32 StartingYear = 0;
	uint8 Landscape = 0;
	uint8 GrfCompatibility = 2;
	uint16 GrfCount = 0;
};

struct FTtdOpenTTDScriptCatalog
{
	TArray<Ttd3dBridge::ScriptRecord> Records;
	uint32 TotalCount = 0;
	uint32 Offset = 0;
	uint8 Kind = 0;
	uint8 CompanySlot = 0;
};

struct FTtdOpenTTDScriptSettings
{
	TArray<Ttd3dBridge::ScriptSettingRecord> Records;
	uint32 TotalCount = 0;
	uint32 Offset = 0;
	uint8 Kind = 0;
	uint8 CompanySlot = 0;
};

/** Local read/request client for the OpenTTD game-thread snapshot bridge. */
class FTtdOpenTTDClient final
{
public:
	FTtdOpenTTDClient() = default;
	~FTtdOpenTTDClient();

	FTtdOpenTTDClient(const FTtdOpenTTDClient&) = delete;
	FTtdOpenTTDClient& operator=(const FTtdOpenTTDClient&) = delete;

	bool Connect();
	void Disconnect();
	bool IsConnected() const;
	uint32 GetConnectedServerEpoch() const { return IsConnected() ? ConnectedServerEpoch : 0; }
	bool IsServerEpochPresent(uint32 ServerEpoch) const;
	bool HasOutstandingRequest() const { return OutstandingSequence != 0; }
	int32 GetOutstandingSequence() const { return OutstandingSequence; }

	/** Submit one bounded tile-region request. Only one request may be in flight. */
	bool RequestRegion(int32 X, int32 Y, uint32 Width, uint32 Height, uint32 TownCatchmentId = UINT32_MAX);
	bool RequestFleetSnapshot();
	bool RequestMapOverview(uint32 AuthorityTownId = UINT32_MAX);
	bool RequestRuntimeState();
	bool RequestPause(bool bPause);
	bool RequestFastForward(bool bEnable);
	bool RequestQuickSave();
	bool RequestQuickLoad();
	bool RequestConfirmedQuit();
	bool RequestStartNewGame(const FTtdOpenTTDNewGameOptions& Options);
	bool RequestStartHostedNewGame(const FTtdOpenTTDNewGameOptions& Options,
		const Ttd3dBridge::MultiplayerHostConfigRecord& HostConfig, const FString& Password);
	bool RequestStopHostedGame();
	bool RequestStartScenarioEditor(const FTtdOpenTTDScenarioEditorOptions& Options);
	bool RequestReturnToMenu();
	bool RequestConnectMultiplayer(const FString& Address, const FString& ClientName, const FString& Password = FString(), bool bJoinAsSpectator = false);
	bool RequestMultiplayerPassword(const FString& Password);
	bool RequestDisconnectMultiplayer();
	bool RequestMoveMultiplayerCompany(uint8 CompanyId);
	bool RequestCreateMultiplayerCompany();
	bool RequestSendMultiplayerChat(uint32 DestinationType, uint32 DestinationId, const FString& Message);
	bool RequestSetVehicleBreakdowns(uint8 Value);
	bool RequestSetEconomyInflation(bool bEnabled);
	bool RequestSetDisastersEnabled(bool bEnabled);
	bool RequestSetNativeGameOption(const FString& Name, int32 Value);
	bool RequestSetNativeStringGameOption(const FString& Name, const FString& Value, bool bResetToDefault = false);
	bool RequestFoundTown(int32 X, int32 Y);
	bool RequestBuildEditorIndustry(int32 X, int32 Y, uint8 IndustryType, uint8 Layout = 0);
	bool RequestBuildEditorObject(int32 X, int32 Y, uint16 ObjectType, uint8 View = 0);
	bool RequestSavegameList(uint8 FileType = 0, uint32 Offset = 0);
	bool RequestScenarioPreview(const FString& FilePath);
	bool RequestBrowseFileDirectory(uint8 FileType, const FString& DirectoryEntryName);
	bool RequestNamedSavegame(const FString& Name, bool bLoad, bool bConfirmOverwrite = false, uint8 FileType = 0, bool bEditScenario = false, const FString& Directory = FString(), int32 HeightmapSizeXBits = 8, int32 HeightmapSizeYBits = 8, int32 HeightmapPeak = 30, int32 HeightmapRotation = 0);
	bool RequestFileLoadCheck(uint8 FileType, const FString& Name, const FString& Directory);

	/** Ask the authoritative OpenTTD process to build one rail track through its native command system. */
	bool RequestBuildSingleRail(int32 X, int32 Y, uint8 Track, uint8 RailType = 0, bool bQuoteOnly = false);
	bool RequestRemoveSingleRail(int32 X, int32 Y, uint8 Track, bool bQuoteOnly = false);
	bool RequestRailLine(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Track, bool bRemove, uint8 RailType = 0, bool bQuoteOnly = false);
	bool RequestSignal(int32 X, int32 Y, uint8 Track, uint8 SignalType, uint8 SignalVariant, bool bRemove, bool bQuoteOnly = false);
	bool RequestSignalLine(int32 StartX, int32 StartY, int32 EndX, int32 EndY,
		uint8 Track, uint8 SignalType, uint8 SignalVariant, bool bAutofill, bool bRemove, bool bQuoteOnly = false);
	bool RequestRailStation(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Axis, uint8 TrackCount, bool bRemove, uint8 RailType = 0, bool bQuoteOnly = false, uint32 JoinStationId = UINT32_MAX, bool bAdjacent = false, uint32 ExpectedMapGeneration = 0);
	bool RequestBuildRailWaypoint(int32 X, int32 Y, uint8 Axis, uint8 TrackCount = 1, bool bQuoteOnly = false);
	bool RequestQueryRailWaypointCost(int32 X, int32 Y, uint8 Axis, uint8 TrackCount = 1);
	bool RequestRemoveRailWaypoint(int32 X, int32 Y, uint8 Axis = 0, uint8 TrackCount = 1, bool bQuoteOnly = false);
	bool RequestBuildSingleRoad(int32 X, int32 Y, uint8 Axis, uint8 RoadType = 0);
	bool RequestRemoveSingleRoad(int32 X, int32 Y, uint8 Axis, uint8 RoadType = 0, bool bQuoteOnly = false);
	bool RequestRoadLine(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Axis, bool bRemove, uint8 RoadType = 0, bool bQuoteOnly = false);
	bool RequestConvertRailArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 RailType, bool bDiagonal);
	bool RequestConvertRoadArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 RoadType, bool bDiagonal);
	bool RequestQueryRailConversionCost(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 RailType, bool bDiagonal);
	bool RequestQueryRoadConversionCost(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 RoadType, bool bDiagonal);
	bool RequestTerraform(int32 X, int32 Y, uint8 Slope, bool bRaise);
	bool RequestLevelLand(int32 StartX, int32 StartY, int32 EndX, int32 EndY, bool bDiagonal, bool bQuoteOnly);
	bool RequestBuyLandArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, bool bDiagonal, bool bQuoteOnly = false);
	bool RequestPlantTreeArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 TreeType, bool bDiagonal, bool bQuoteOnly = false);
	bool RequestBuildWaterLine(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 WaterKind, bool bDiagonal, bool bQuoteOnly = false);
	bool RequestBuildLock(int32 X, int32 Y, bool bQuoteOnly = false);
	bool RequestBuildCompanyHQ(int32 X, int32 Y);
	bool RequestClearArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, bool bDiagonal);
	bool RequestLoan(bool bBorrow, bool bMaximum);
	bool RequestBuildRailDepot(int32 X, int32 Y, uint8 Direction, uint8 RailType = 0, bool bQuoteOnly = false);
	bool RequestBuildTunnel(int32 X, int32 Y, bool bRoad, uint8 TransportTypeId = 0, bool bQuoteOnly = false);
	bool RequestBuildBridge(int32 StartX, int32 StartY, int32 EndX, int32 EndY, bool bRoad, uint8 BridgeType = 0, uint8 TransportTypeId = 0, bool bQuoteOnly = false, uint32 ExpectedMapGeneration = 0);
	bool RequestBridgeCandidates(int32 StartX, int32 StartY, int32 EndX, int32 EndY,
		bool bRoad, uint8 TransportTypeId, uint32 ExpectedMapGeneration);
	bool TryConsumeBridgeCandidates(FTtdOpenTTDBridgeCandidates& OutCandidates);
	bool RequestBridgeSpec(uint8 BridgeType, bool bRoad);
	bool RequestBuyTrain(int32 DepotX, int32 DepotY, uint32 EngineId = UINT32_MAX);
	bool RequestMoveRailVehicle(uint32 SourceId, uint32 DestinationId, bool bMoveChain = false, bool bDetach = false);
	bool RequestSellTrainVehicle(uint32 VehicleId, bool bSellChain = false);
	bool RequestCloneVehicle(uint32 VehicleId, bool bShareOrders);
	bool RequestCloneVehicleToDepot(uint32 VehicleId, int32 DepotX, int32 DepotY, bool bShareOrders);
	bool RequestBuildRoadDepot(int32 X, int32 Y, uint8 Direction, uint8 RoadType = 0, bool bQuoteOnly = false);
	bool RequestBuyRoadVehicle(int32 DepotX, int32 DepotY, uint32 EngineId = UINT32_MAX);
	bool RequestBuildRoadStop(int32 X, int32 Y, bool bTruckStop, uint8 Direction, uint8 RoadType = 0, bool bQuoteOnly = false, bool bDriveThrough = false);
	bool RequestBuildDock(int32 X, int32 Y, bool bQuoteOnly = false);
	bool RequestBuildShipDepot(int32 X, int32 Y, uint8 Axis, bool bQuoteOnly = false);
	bool RequestBuyShip(int32 DepotX, int32 DepotY, uint32 EngineId = UINT32_MAX);
	bool RequestBuildAirport(int32 X, int32 Y, uint8 AirportType = 0, uint8 Layout = 0, bool bQuoteOnly = false);
	bool RequestBuyAircraft(int32 AirportX, int32 AirportY, uint32 EngineId = UINT32_MAX);
	bool RequestSellAircraft(uint32 VehicleId);
	bool RequestSellRoadVehicle(uint32 VehicleId);
	bool RequestSellShip(uint32 VehicleId);
	bool RequestRefitVehicle(uint32 VehicleId, uint8 CargoType, uint8 Subtype = 0);
	bool RequestRefitOptions(uint32 VehicleId);
	bool RequestAutoReplaceCandidates(uint16 FromEngineId);
	bool RequestReplaceVehicle(uint32 VehicleId, bool bQuoteOnly);
	bool RequestReplaceDepotVehicles(uint32 VehicleId, bool bQuoteOnly);
	bool RequestEntityDirectory(uint8 Kind, uint32 Offset = 0, uint32 Limit = Ttd3dBridge::MAX_REGION_ENTITIES);
	bool RequestRailStationJoinCandidates(int32 StartX, int32 StartY, int32 EndX, int32 EndY,
		uint8 Axis, uint8 TrackCount, uint8 RailType, uint32 ExpectedMapGeneration);
	bool RequestMapSignPage(uint32 Cursor, uint32 Revision, uint32 ExpectedMapGeneration);
	bool RequestPlaceMapSign(int32 X, int32 Y, uint32 ExpectedMapGeneration);
	bool RequestRenameMapSign(uint32 SignId, const FString& Name, uint8 Colour, uint32 Revision, uint32 ExpectedMapGeneration);
	bool RequestTownDetail(uint32 TownId);
	bool RequestWaypointDetail(uint32 WaypointId, uint32 VehicleOffset, uint32 VehiclePageSize,
		uint32 VehicleRevision, uint32 ExpectedMapGeneration);
	bool RequestRenameWaypoint(uint32 WaypointId, const FString& Name, uint32 ExpectedMapGeneration);
	bool RequestNativeSignPresentation(uint8 DisplayOptions, uint8 FacilityOptions, uint32 ExpectedMapGeneration);
	bool RequestIndustryDetail(uint32 IndustryId);
	bool RequestVehicleService(const TtdNativeVehicleService::FTarget& Target,
		const TtdNativeVehicleService::FChange* Change = nullptr);
	bool RequestDoTownAction(uint32 TownId, uint8 Action, bool bQuoteOnly = false);
	bool RequestRenameTown(uint32 TownId, const FString& Name);
	bool RequestExpandTown(uint32 TownId, uint8 Mode);
	bool RequestDeleteTown(uint32 TownId);
	bool RequestObjectSpecs(uint32 Offset = 0, uint32 Limit = Ttd3dBridge::MAX_OBJECT_SPECS);
	bool RequestNewGRFCatalog(uint8 Kind, uint32 Offset = 0, uint32 Limit = Ttd3dBridge::MAX_NEWGRF_RECORDS);
	bool RequestNewGRFParameters(uint32 ActiveGRFIndex, uint32 Offset = 0, uint32 Limit = Ttd3dBridge::MAX_NEWGRF_PARAMETERS);
	bool RequestRefreshNewGRFContent();
	bool RequestNewGRFContentCatalog(uint32 Offset = 0, uint32 Limit = Ttd3dBridge::MAX_NEWGRF_CONTENT_RECORDS);
	bool RequestScriptCatalog(bool bGameScript, uint8 CompanySlot = 1, uint32 Offset = 0);
	bool RequestScriptSettings(bool bGameScript, uint8 CompanySlot = 1, uint32 Offset = 0, uint32 Limit = 16);
	bool RequestSelectScript(bool bGameScript, uint8 CompanySlot, const FString& Name, int32 Version);
	bool RequestSetScriptSetting(bool bGameScript, uint8 CompanySlot, const FString& Name, int32 Value);
	bool RequestSelectNewGRFContent(uint32 ContentId, bool bSelected);
	bool RequestDownloadNewGRFContent();
	bool RequestCancelNewGRFContentDownload();
	bool RequestSearchMultiplayerServers(bool bInternet);
	bool RequestQueryMultiplayerServers(uint32 Offset, uint32 Limit = Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS);
	bool RequestRefreshMultiplayerServer(const FString& Address, uint32 PageOffset);
	bool RequestModifyNewGRFs(uint8 Operation, int32 Index = 0);
	bool RequestSetNewGRFParameter(uint32 ActiveGRFIndex, uint32 ParameterIndex, uint32 Value);
	bool RequestInsertStationOrder(uint32 VehicleId, uint32 StationId, uint8 OrderIndex = 0);
	bool RequestInsertConditionalOrder(uint32 VehicleId, uint8 OrderIndex = 0);
	bool RequestInsertNearestDepotOrder(uint32 VehicleId, uint8 OrderIndex = 0);
	bool RequestStartStopVehicle(uint32 VehicleId);
	bool RequestReverseTrain(uint32 VehicleId);
	bool RequestSendTrainToDepot(uint32 VehicleId, bool bService);
	bool RequestMassSendToDepot(uint8 VehicleType, bool bService);
	bool RequestRenameVehicle(uint32 VehicleId, const FString& Name);
	bool RequestClearVehicleOrders(uint32 VehicleId);
	bool RequestMoveVehicleOrder(uint32 VehicleId, uint16 FromIndex, uint16 ToIndex);
	bool RequestDeleteVehicleOrder(uint32 VehicleId, uint16 OrderIndex);
	bool RequestSkipToVehicleOrder(uint32 VehicleId, uint16 OrderIndex);
	bool RequestModifyVehicleOrder(uint32 VehicleId, uint16 OrderIndex, uint8 ModifyFlag, uint16 Data);
	bool RequestChangeVehicleTimetable(uint32 VehicleId, uint16 OrderIndex, uint8 TimetableFlag, uint16 Data);
	bool RequestBulkChangeVehicleTimetable(uint32 VehicleId, uint8 TimetableFlag, uint16 Data);
	bool RequestSetVehicleTimetableAutofill(uint32 VehicleId, bool bEnable, bool bPreserveWaitTime);
	bool RequestSetVehicleOnTime(uint32 VehicleId, bool bApplyToSharedVehicles = false);
	bool RequestSetTimetableStart(uint32 VehicleId, int32 Year, uint8 Month, uint8 Day, bool bApplyToSharedVehicles = false);
	bool RequestSetVehicleOrderRefit(uint32 VehicleId, uint16 OrderIndex, uint8 CargoType);
	bool RequestCreateVehicleGroup(uint8 VehicleType, uint16 ParentGroup = UINT16_MAX);
	bool RequestRenameVehicleGroup(uint16 GroupId, const FString& Name);
	bool RequestRenameCompany(const FString& Name);
	bool RequestRenamePresident(const FString& Name);
	bool RequestDeleteVehicleGroup(uint16 GroupId);
	bool RequestAssignVehicleGroup(uint32 VehicleId, uint16 GroupId, bool bAddSharedVehicles = false);
	bool RequestSetAutoReplace(uint16 GroupId, uint16 FromEngine, uint16 ToEngine, bool bWhenOld);
	bool RequestSetVehicleGroupFlag(uint16 GroupId, uint8 Flag, bool bValue, bool bRecursive = false);
	bool RequestSetVehicleGroupParent(uint16 GroupId, uint16 ParentGroupId);
	bool RequestRemoveRoadStop(int32 X, int32 Y, uint8 Width, uint8 Height, bool bTruckStop, bool bRemoveRoad = false, bool bQuoteOnly = false);
	bool RequestBuildBuoy(int32 X, int32 Y, bool bQuoteOnly = false);
	bool RequestBuildRoadWaypoint(int32 X, int32 Y, uint8 Axis, uint8 Width = 1, uint8 Height = 1, uint32 JoinStationId = UINT32_MAX, bool bAdjacent = false, bool bQuoteOnly = false);
	bool RequestRemoveRoadWaypoint(int32 StartX, int32 StartY, int32 EndX, int32 EndY, bool bQuoteOnly = false);
	bool RequestRenameStation(uint32 StationId, const FString& Name);
	bool RequestRenameDepot(uint32 DepotId, const FString& Name);
	bool RequestCloneOrder(uint32 DestVehicleId, uint32 SourceVehicleId, uint8 CloneMode);
	bool RequestForceTrainProceed(uint32 VehicleId);
	bool RequestTurnRoadVehicle(uint32 VehicleId);
	bool RequestOpenCloseAirport(uint32 StationId);
	bool RequestMassStartStop(int32 DepotX, int32 DepotY, bool bStart, bool bVehicleListWindow, uint8 VehicleType);
	bool RequestDepotMassSell(int32 DepotX, int32 DepotY, uint8 VehicleType);
	bool RequestBuildObjectArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint16 ObjectType, uint8 View = 0, bool bDiagonal = false, bool bQuoteOnly = false);

	/** Copy a completed response into OutSnapshot. Returns false until it is ready. */
	bool TryConsume(FTtdOpenTTDRegionSnapshot& OutSnapshot);
	bool TryConsumeSavegames(TArray<FTtdOpenTTDSavegame>& OutSavegames, uint8& OutFileType,
		uint32& OutOffset, uint32& OutTotalCount, FString& OutDirectory);
	bool TryConsumeFileLoadCheck(FTtdOpenTTDLoadCheck& OutCheck);
	bool TryConsumeScenarioPreview(FTtdOpenTTDScenarioPreview& OutPreview);
	bool TryConsumeScriptCatalog(FTtdOpenTTDScriptCatalog& OutCatalog);
	bool TryConsumeScriptSettings(FTtdOpenTTDScriptSettings& OutSettings);
	bool TryConsumeRefitOptions(uint32& OutVehicleId, TArray<Ttd3dBridge::RefitOptionRecord>& OutOptions);
	bool TryConsumeAutoReplaceCandidates(uint32& OutFromEngineId, FString& OutFromEngineName,
		TArray<uint16>& OutCandidates, bool& bOutTruncated);
	bool TryConsumeEntityDirectory(uint32& OutTotalCount, uint32& OutOffset, TArray<Ttd3dBridge::NativeEntityRecord>& OutEntities);
	bool TryConsumeRailStationJoinCandidates(bool& bOutPlacementValid, bool& bOutMapChanged,
		TArray<Ttd3dBridge::NativeEntityRecord>& OutCandidates);
	bool TryConsumeMapSignPage(FTtdOpenTTDMapSignPage& OutPage);
	bool TryConsumeTownDetail(Ttd3dBridge::TownDetailRecord& OutDetail);
	bool TryConsumeWaypointDetail(Ttd3dBridge::WaypointDetailRecord& OutDetail,
		uint32& OutVehicleTotalCount, uint32& OutVehicleOffset, uint32& OutVehicleRevision,
		TArray<Ttd3dBridge::VehicleRecord>& OutVehicles);
	bool TryConsumeIndustryDetail(Ttd3dBridge::IndustryDetailRecord& OutDetail);
	bool TryConsumeVehicleService(Ttd3dBridge::VehicleServiceRecord& OutRecord,
		TtdNativeVehicleService::FTarget& OutTarget, int32& OutSequence);
	bool TryConsumeObjectSpecs(uint32& OutRegisteredCount, uint32& OutAvailableCount, uint32& OutOffset,
		bool& bOutTruncated, TArray<Ttd3dBridge::ObjectSpecRecord>& OutSpecs);
	bool TryConsumeNewGRFCatalog(uint8& OutKind, uint32& OutTotalCount, uint32& OutOffset,
		bool& bOutTruncated, TArray<Ttd3dBridge::NewGRFRecord>& OutRecords);
	bool TryConsumeNewGRFParameters(uint32& OutGRFIndex, uint32& OutTotalCount, uint32& OutOffset,
		uint32& OutFlags, bool& bOutTruncated, TArray<Ttd3dBridge::NewGRFParameterRecord>& OutRecords);
	bool TryConsumeNewGRFContent(uint32& OutState, uint32& OutTotalCount, uint32& OutOffset,
		uint32& OutDownloadTotalFiles, uint32& OutDownloadCompletedFiles, uint64& OutDownloadTotalBytes,
		uint64& OutDownloadedBytes, bool& bOutTruncated, TArray<Ttd3dBridge::NewGRFContentRecord>& OutRecords);
	bool TryConsumeMultiplayerServers(uint32& OutSearchState, uint32& OutSource, uint32& OutGeneration, uint32& OutTotalCount,
		uint32& OutOffset, bool& bOutTruncated, TArray<Ttd3dBridge::MultiplayerServerRecord>& OutRecords);

	/** Consume the result of a completed native command. */
	bool TryConsumeCommand(FTtdOpenTTDCommandResult& OutResult);
	/** Consume the exact speed command that expired without an authoritative response. */
	bool TryConsumeTimedOutCommand(Ttd3dBridge::RequestKind& OutKind, int32& OutSequence, uint32& OutServerEpoch);
	/** Consume only a completed ConfirmedQuit acknowledgement after the helper exits. */
	bool TryConsumeConfirmedQuitResultAfterServerExit(bool& bOutSucceeded);

private:
	bool IsServerPresent(bool bForceProbe) const;
	bool AcquireRequestMutex();
	void ReleaseRequestMutex();
	int32 AllocateSequence();
	bool RequestRailTrack(int32 X, int32 Y, uint8 Track, Ttd3dBridge::RequestKind Kind, uint8 RailType = 0, bool bQuoteOnly = false);
	bool RequestRail(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Track, bool bRemove, uint8 RailType = 0, bool bQuoteOnly = false);
	bool RequestRoad(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Axis, bool bRemove, uint8 RoadType = 0, bool bQuoteOnly = false);
	bool RequestTransportConversion(Ttd3dBridge::RequestKind Kind, int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Type, bool bDiagonal);
	bool RequestSimpleCommand(Ttd3dBridge::RequestKind Kind, uint32 Argument = 0);
	bool RequestCoordinateCommand(Ttd3dBridge::RequestKind Kind, int32 X, int32 Y, uint32 Argument, uint32 ExpectedMapGeneration = 0);
	bool RequestScriptMutation(bool bGameScript, uint8 CompanySlot, const FString& Name, int32 Value, Ttd3dBridge::RequestKind Kind);

	void* MappingHandle = nullptr;
	void* RequestMutexHandle = nullptr;
	Ttd3dBridge::SharedState* SharedState = nullptr;
	int32 NextSequence = 1;
	int32 OutstandingSequence = 0;
	uint32 ConnectedServerEpoch = 0;
	double OutstandingSinceSeconds = 0.0;
	bool bOwnsRequestMutex = false;
	mutable double LastServerPresenceCheckSeconds = -1.0;
	mutable bool bServerPresenceCached = false;
	Ttd3dBridge::RequestKind OutstandingKind = Ttd3dBridge::RequestKind::None;
	FTtdNativeCommandTimeoutEvent TimedOutFastForwardCommand;
	uint32 MultiplayerServerSearchGeneration = 0;
	uint32 OutstandingTownCatchmentId = UINT32_MAX;
	TtdNativeVehicleService::FTarget OutstandingVehicleService;
};
