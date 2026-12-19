/*
 * TTD3D/OpenTTD local snapshot protocol.
 * This header is included by both the OpenTTD process and the Unreal client.
 * It intentionally contains only fixed-width, standard-layout data.
 */
#ifndef TTD3D_BRIDGE_PROTOCOL_H
#define TTD3D_BRIDGE_PROTOCOL_H

#include <cstddef>
#include <cstdint>
#include <atomic>
#include <type_traits>

namespace Ttd3dBridge {

/** True only when an asynchronous network callback still belongs to the active join. */
constexpr bool IsCurrentMultiplayerAttempt(uint32_t callback_attempt_id, uint32_t current_attempt_id)
{
	return callback_attempt_id != 0 && callback_attempt_id == current_attempt_id;
}

static_assert(IsCurrentMultiplayerAttempt(1, 1));
static_assert(!IsCurrentMultiplayerAttempt(1, 2));
static_assert(!IsCurrentMultiplayerAttempt(0, 0));

inline constexpr char SHARED_MEMORY_NAME[] = "Local\\TTD3D.OpenTTD.16.0-RC2.v171.CommandParity1";
inline constexpr char REQUEST_MUTEX_NAME[] = "Local\\TTD3D.OpenTTD.16.0-RC2.v171.CommandParity1.RequestMutex";
inline constexpr char SERVER_MUTEX_NAME[] = "Local\\TTD3D.OpenTTD.16.0-RC2.v171.CommandParity1.ServerMutex";
inline constexpr uint32_t MAGIC = 0x33445454; // "TTD3"
inline constexpr uint32_t VERSION = 171;

/**
 * Packs a 6-bit OpenTTD IndustryType (0..63) into MapOverviewRecord's unused
 * feature_flags bits 11..15 (low 5 bits) and slope bit 7 (bit 5) without
 * changing MapOverviewRecord's size or protocol 171 binary layout.
 */
constexpr void PackOverviewIndustryType(uint16_t& feature_flags, uint8_t& slope, uint8_t industry_type) noexcept {
	feature_flags = static_cast<uint16_t>((feature_flags & 0x07FFu) | ((static_cast<uint16_t>(industry_type) & 0x1Fu) << 11));
	slope = static_cast<uint8_t>((slope & 0x7Fu) | (((industry_type >> 5) & 0x01u) << 7));
}

/**
 * Unpacks the 6-bit OpenTTD IndustryType (0..63) from MapOverviewRecord
 * (valid when (feature_flags & (1u << 8)) != 0).
 */
constexpr uint8_t UnpackOverviewIndustryType(uint16_t feature_flags, uint8_t slope) noexcept {
	return static_cast<uint8_t>(((feature_flags >> 11) & 0x1Fu) | (((slope >> 7) & 0x01u) << 5));
}
/** request_argument bit used by native build requests that should only quote QueryCost. */
inline constexpr uint32_t REQUEST_FLAG_QUOTE_ONLY = 1u << 16;
/** BuildRailStation / BuildRoadWaypoint: ctrl/distant-join placement permits selected adjacent join semantics. */
inline constexpr uint32_t REQUEST_FLAG_JOIN_ADJACENT = 1u << 17;
/** RemoveRoadStop: also remove underlying road on tile when set. */
inline constexpr uint32_t REQUEST_FLAG_REMOVE_ROAD = 1u << 18;
/** BuildObjectArea: use diagonal area drag when set. */
inline constexpr uint32_t REQUEST_FLAG_DIAGONAL = 1u << 19;
/** CloneVehicle: share orders with the source vehicle when set. */
inline constexpr uint32_t CLONE_VEHICLE_SHARE_ORDERS = 1u << 0;
/** CloneVehicle: clone into explicit (request_width, request_height) depot/hangar tile instead of source vehicle tile. */
inline constexpr uint32_t CLONE_VEHICLE_USE_EXPLICIT_TILE = 1u << 1;
/** SellTrainVehicle: sell the selected train car and every car behind it in the chain when set. */
inline constexpr uint32_t SELL_TRAIN_CHAIN = 1u << 0;
/** SendTrainToDepot: service-only flag (bit 0); mass-send flag (bit 1) with VehicleType in bits 8..15 and VehicleListType in bits 16..23. */
inline constexpr uint32_t SEND_TO_DEPOT_SERVICE = 1u << 0;
inline constexpr uint32_t SEND_TO_DEPOT_MASS = 1u << 1;
inline constexpr uint32_t SEND_TO_DEPOT_VTYPE_SHIFT = 8;
inline constexpr uint32_t SEND_TO_DEPOT_LIST_TYPE_SHIFT = 16;
/** Explicit picker choice: create a new station, with Ctrl/adjacent semantics. */
inline constexpr uint32_t RAIL_STATION_JOIN_CREATE_NEW = UINT32_MAX - 1u;
inline constexpr uint32_t REQUEST_FLAG_TOWN_AUTHORITY_OVERVIEW = 1u << 31;
inline constexpr uint32_t REQUEST_FLAG_TOWN_CATCHMENT = 1u << 30;
/** Non-depot road TileRecord::parent_id flags for OpenTTD ClosestTownFromTile authority semantics. */
inline constexpr uint8_t ROAD_STOP_DIRECTION_MASK = 0x03; // Native DiagDirection; drive-through uses SW for X, SE for Y.
inline constexpr uint8_t ROAD_STOP_DRIVE_THROUGH = 0x04; // Station bus/truck reserved byte only.
inline constexpr uint32_t ROAD_PARENT_HAS_TOWN_FLAG = 1u << 30;
inline constexpr uint32_t ROAD_PARENT_TOWN_OWNED_FLAG = 1u << 31;
inline constexpr uint32_t ROAD_PARENT_TOWN_ID_MASK = 0xFFFFu;
inline constexpr uint32_t MAX_GROUPS = 1024;
inline constexpr uint32_t MAX_GROUP_NAME_BYTES = 128;
inline constexpr uint32_t MAX_AUTOREPLACE_RULES = 4096;
inline constexpr uint32_t MAX_NEWS_ITEMS = 64;
inline constexpr uint32_t MAX_NEWS_HEADLINE_BYTES = 512;
inline constexpr uint32_t MAX_HIGHSCORES = 20;
inline constexpr uint32_t MAX_HIGHSCORE_NAME_BYTES = 96;
inline constexpr uint32_t MAX_GAME_OPTIONS = 1024;
inline constexpr uint32_t MAX_SUBSIDIES = 256;
inline constexpr uint32_t MAX_GAME_OPTION_NAME_BYTES = 96;
inline constexpr uint32_t MAX_NETWORK_CLIENT_NAME_BYTES = 25;
inline constexpr uint32_t MAX_MULTIPLAYER_SERVER_RECORDS = 64;
inline constexpr uint32_t MAX_MULTIPLAYER_COMPANIES = 15;
inline constexpr uint32_t MAX_MULTIPLAYER_CLIENTS = 256;
inline constexpr uint32_t MAX_MULTIPLAYER_CHAT_MESSAGES = 64;
inline constexpr uint32_t MAX_MULTIPLAYER_CHAT_BYTES = 900;
inline constexpr uint32_t MAX_MULTIPLAYER_COMPANY_NAME_BYTES = 128;
inline constexpr uint32_t MAX_MULTIPLAYER_PRESIDENT_NAME_BYTES = 96;
inline constexpr uint32_t MAX_MULTIPLAYER_HOST_NAME_BYTES = 80;
inline constexpr uint32_t MAX_MULTIPLAYER_HOST_PASSWORD_BYTES = 33;
inline constexpr uint32_t MAX_MULTIPLAYER_SERVER_ADDRESS_BYTES = 128;
inline constexpr uint32_t MAX_MULTIPLAYER_SERVER_QUERY_ADDRESS_BYTES = 86; // OpenTTD NETWORK_HOSTNAME_PORT_LENGTH, including NUL.
inline constexpr uint32_t MAX_MULTIPLAYER_SERVER_NAME_BYTES = 128;
inline constexpr uint32_t MAX_MULTIPLAYER_SERVER_REVISION_BYTES = 48;
inline constexpr uint32_t MAX_GAME_OPTION_TITLE_BYTES = 512;
inline constexpr uint32_t MAX_GAME_OPTION_HELP_BYTES = 1024;
inline constexpr uint32_t MAX_GAME_OPTION_CHOICES = 32;
inline constexpr uint32_t MAX_GAME_OPTION_CHOICE_LABEL_BYTES = 128;
inline constexpr uint32_t MAX_GAME_OPTION_STRINGS = 16;
inline constexpr uint32_t MAX_GAME_OPTION_STRING_TITLE_BYTES = 128;
inline constexpr uint32_t MAX_GAME_OPTION_STRING_VALUE_BYTES = 128;
inline constexpr int64_t FIOS_DIRECTORY_MTIME = (-9223372036854775807LL - 1);
enum TileSurfaceFlag : uint8_t {
	SurfaceSnow = 0x20,
	SurfaceDesert = 0x40,
	SurfaceRainforest = 0x80,
};
/** Match OpenTTD's GetTileMaxZ(tile) > GetSnowLine() for leveled structures. */
[[nodiscard]] inline constexpr bool IsTileAboveSnowLine(
	uint8_t north, uint8_t east, uint8_t south, uint8_t west, int32_t snow_line) noexcept
{
	const auto max_height = [](uint8_t a, uint8_t b) constexpr { return a > b ? a : b; };
	const uint8_t tile_max_z = max_height(max_height(north, east), max_height(south, west));
	return static_cast<int32_t>(tile_max_z) > snow_line;
}
inline constexpr uint8_t CLEAR_GROUND_MASK = 0x07;
inline constexpr uint8_t CLEAR_DENSITY_SHIFT = 3;
inline constexpr uint8_t CLEAR_DENSITY_MASK = 0x18;
inline constexpr uint8_t HOUSE_STAGE_MASK = 0x03;
inline constexpr uint8_t HOUSE_FOOTPRINT_SHIFT = 2;
inline constexpr uint8_t HOUSE_FOOTPRINT_MASK = 0x0C;
inline constexpr uint8_t HOUSE_NORTH_TILE = 0x10;
inline constexpr uint8_t HOUSE_STADIUM = 0x20;
inline constexpr uint8_t HOUSE_CHURCH = 0x40;
inline constexpr uint32_t MAX_REGION_SIDE = 128;
inline constexpr uint32_t MAX_REGION_TILES = MAX_REGION_SIDE * MAX_REGION_SIDE;
inline constexpr uint32_t MAX_VEHICLES = 16384;
inline constexpr uint32_t MAX_SAVEGAMES = 128;
inline constexpr uint32_t MAX_SAVEGAME_NAME_BYTES = 2048;
inline constexpr uint32_t MAX_REGION_ENTITIES = 8192;
inline constexpr uint32_t MAX_ENTITY_NAME_BYTES = 96;
inline constexpr uint32_t MAX_STATION_CARGO_RECORDS = 8192;
inline constexpr uint32_t MAX_VEHICLE_DETAILS = MAX_VEHICLES;
inline constexpr uint32_t MAX_VEHICLE_NAME_BYTES = 128;
inline constexpr uint32_t FINANCE_YEAR_COUNT = 3;
inline constexpr uint32_t FINANCE_CATEGORY_COUNT = 13;
inline constexpr uint32_t MAP_OVERVIEW_SIDE = 256;
inline constexpr uint32_t MAP_OVERVIEW_CELLS = MAP_OVERVIEW_SIDE * MAP_OVERVIEW_SIDE;
inline constexpr uint32_t MAX_VEHICLE_ORDERS = 131072;
inline constexpr uint32_t MAX_ENGINE_RECORDS = 4096;
inline constexpr uint32_t MAX_AUTOREPLACE_CANDIDATES = MAX_ENGINE_RECORDS;
inline constexpr uint32_t MAX_ENGINE_NAME_BYTES = 128;
inline constexpr uint32_t MAX_CARGO_RECORDS = 64;
inline constexpr uint32_t MAX_CARGO_NAME_BYTES = 128;
inline constexpr uint32_t MAX_AIRPORT_RECORDS = 128;
inline constexpr uint32_t MAX_AIRPORT_NAME_BYTES = 128;
inline constexpr uint32_t MAX_RAIL_TYPE_RECORDS = 64;
inline constexpr uint32_t MAX_RAIL_TYPE_NAME_BYTES = 128;
inline constexpr uint32_t MAX_ROAD_TYPE_RECORDS = 64;
inline constexpr uint32_t MAX_ROAD_TYPE_NAME_BYTES = 128;
inline constexpr uint32_t MAX_INDUSTRY_TYPE_RECORDS = 256;
inline constexpr uint32_t MAX_INDUSTRY_TYPE_NAME_BYTES = 128;
inline constexpr uint32_t MAX_OBJECT_SPECS = 1024;
inline constexpr uint32_t MAX_OBJECT_NAME_BYTES = 128;
inline constexpr uint32_t MAX_NEWGRF_RECORDS = 128;
inline constexpr uint32_t MAX_NEWGRF_NAME_BYTES = 128;
inline constexpr uint32_t MAX_NEWGRF_DESCRIPTION_BYTES = 256;
inline constexpr uint32_t MAX_NEWGRF_FILENAME_BYTES = 256;
inline constexpr uint32_t MAX_NEWGRF_CONTENT_RECORDS = 128;
inline constexpr uint32_t MAX_NEWGRF_CONTENT_NAME_BYTES = 128;
inline constexpr uint32_t MAX_NEWGRF_CONTENT_VERSION_BYTES = 64;
inline constexpr uint32_t MAX_NEWGRF_CONTENT_DESCRIPTION_BYTES = 256;
inline constexpr uint32_t MAX_NEWGRF_CONTENT_URL_BYTES = 256;
inline constexpr uint32_t MAX_COMMAND_ERROR_BYTES = 512;
inline constexpr uint32_t MAX_REFIT_OPTIONS = 16384;
inline constexpr uint32_t WORLD_UNITS_PER_TILE = 16;
inline constexpr uint32_t NETWORK_COMMAND_NOT_SUPPORTED = 0xFFFFFFFEu;
inline constexpr uint32_t SAVE_LOAD_FAILED = 0xFFFFFFFDu;
inline constexpr uint32_t SAVE_OVERWRITE_CONFIRM_REQUIRED = 0xFFFFFFFCu;
inline constexpr uint32_t INVALID_REQUEST = 0xFFFFFFFBu;
inline constexpr uint32_t RAIL_STATION_MAP_CHANGED = 0xFFFFFFFAu;
inline constexpr uint32_t BRIDGE_MAP_CHANGED = 0xFFFFFFF9u;
inline constexpr uint32_t VEHICLE_SERVICE_CONTEXT_CHANGED = 0xFFFFFFF8u;
inline constexpr uint16_t VEHICLE_SERVICE_CUSTOM = 1u << 0;
inline constexpr uint16_t VEHICLE_SERVICE_PERCENT = 1u << 1;
inline constexpr uint16_t VEHICLE_SERVICE_CAN_SELECT_MODE = 1u << 2;
inline constexpr uint16_t VEHICLE_SERVICE_WALLCLOCK = 1u << 3;
inline constexpr uint16_t VEHICLE_SERVICE_PRIMARY = 1u << 4;
inline constexpr uint16_t VEHICLE_SERVICE_CAN_ADJUST_INTERVAL = 1u << 5;
inline constexpr uint16_t VEHICLE_SERVICE_COMPANY_DEFAULT_PERCENT = 1u << 6;

enum class Status : uint32_t {
	Unavailable = 0,
	Ready = 1,
	InvalidRequest = 2,
	MapUnavailable = 3,
	CommandComplete = 4,
	SavegamesReady = 5,
	FleetReady = 6,
	MapOverviewReady = 7,
	RefitOptionsReady = 8,
	EntityDirectoryReady = 9,
	RuntimeStateReady = 10,
	GameOptionsReady = 11,
	ScenarioPreviewReady = 12,
	ObjectCatalogReady = 13,
	NewGRFCatalogReady = 14,
	NewGRFParametersReady = 15,
	NewGRFContentReady = 16,
	AutoReplaceCandidatesReady = 17,
	TownDetailReady = 18,
	IndustryDetailReady = 19,
	FileLoadCheckReady = 20,
	ScriptCatalogReady = 21,
	ScriptSettingsReady = 22,
	RailStationJoinCandidatesReady = 23,
	MapSignsReady = 24,
	WaypointDetailReady = 25,
	BridgeCandidatesReady = 26,
	VehicleServiceReady = 27,
};

enum class RequestKind : uint32_t {
	None = 0,
	RegionSnapshot = 1,
	BuildSingleRail = 2,
	RemoveSingleRail = 3,
	BuildSingleRoad = 4,
	RemoveSingleRoad = 5,
	BuildRailLine = 6,
	RemoveRailLine = 7,
	BuildSignal = 8,
	RemoveSignal = 9,
	BuildRailStation = 10,
	RemoveRailStation = 11,
	SetPaused = 12,
	SetFastForward = 13,
	QuickSave = 14,
	QuickLoad = 15,
	ListSavegames = 16,
	SaveNamed = 17,
	LoadNamed = 18,
	TerraformLand = 19,
	IncreaseLoan = 20,
	DecreaseLoan = 21,
	BuildRailDepot = 22,
	BuyTrain = 23,
	InsertStationOrder = 24,
	StartStopVehicle = 25,
	ReverseTrain = 26,
	ClearVehicleOrders = 27,
	BuildRoadDepot = 28,
	BuyRoadVehicle = 29,
	BuildRoadStop = 30,
	SellRoadVehicle = 31,
	FleetSnapshot = 32,
	MoveRailVehicle = 33,
	SellTrainVehicle = 34,
	MoveVehicleOrder = 35,
	DeleteVehicleOrder = 36,
	SendTrainToDepot = 37,
	RenameVehicle = 38,
	MapOverview = 39,
	BuildDock = 40,
	BuildShipDepot = 41,
	BuyShip = 42,
	SellShip = 43,
	RefitVehicle = 44,
	ListRefitOptions = 45,
	ListEntities = 46,
	BuildAirport = 47,
	BuyAircraft = 48,
	SellAircraft = 49,
	ModifyVehicleOrder = 50,
	ChangeVehicleTimetable = 51,
	SetVehicleOrderRefit = 52,
	LevelLand = 53,
	BuildCompanyHQ = 54,
	ClearArea = 55,
	StartNewGame = 56,
	BuildTunnel = 57,
	BuildBridge = 58,
	QueryBridgeSpec = 59,
	CloneVehicle = 60,
	StartScenarioEditor = 61,
	FoundTown = 62,
	ReturnToMenu = 63,
	QueryRuntimeState = 64,
	BrowseFileDirectory = 65,
	SetGameOption = 66,
	SetNativeGameOption = 67,
	BuyLandArea = 68,
	PlantTreeArea = 69,
	BuildCanalLine = 70,
	BuildLock = 71,
	CreateGroup = 72,
	RenameGroup = 73,
	DeleteGroup = 74,
	AssignVehicleGroup = 75,
	SetAutoreplace = 76,
	SetGroupFlag = 77,
	SetGroupParent = 78,
	BuildRailWaypoint = 79,
	RemoveRailWaypoint = 80,
	QueryRailWaypointCost = 81,
	ConvertRailArea = 82,
	ConvertRoadArea = 83,
	QueryConvertRailCost = 84,
	QueryConvertRoadCost = 85,
	BuildEditorIndustry = 86,
	SkipToVehicleOrder = 87,
	BulkChangeVehicleTimetable = 88,
	SetVehicleTimetableAutofill = 89,
	SetVehicleOnTime = 90,
	SetTimetableStart = 91,
	InsertConditionalOrder = 92,
	InsertNearestDepotOrder = 93,
	PreviewScenario = 94,
	BuildEditorObject = 95,
	ListObjectSpecs = 96,
	ListNewGRFs = 97,
	ModifyNewGRFs = 98,
	ListNewGRFParameters = 99,
	RefreshNewGRFContent = 100,
	ListNewGRFContent = 101,
	SelectNewGRFContent = 102,
	DownloadNewGRFContent = 103,
	CancelNewGRFContentDownload = 104,
	ConnectMultiplayer = 105,
	DisconnectMultiplayer = 106,
	ListAutoReplaceCandidates = 107,
	ReplaceVehicle = 108,
	RenameCompany = 112,
	RenamePresident = 113,
	ReplaceDepotVehicles = 109,
	BuildSignalLine = 110,
	RemoveSignalLine = 111,
	QueryTownDetail = 114,
	QueryIndustryDetail = 115,
	DoTownAction = 116,
	SubmitMultiplayerPassword = 117,
	SearchMultiplayerServers = 118,
	QueryMultiplayerServers = 119,
	MoveMultiplayerCompany = 120,
	CreateMultiplayerCompany = 121,
	SendMultiplayerChat = 122,
	StartHostedNewGame = 123,
	StopHostedGame = 124,
	RefreshMultiplayerServer = 125,
	CheckNamedLoad = 126,
	ListScriptCatalog = 127,
	SelectScript = 128,
	ListScriptSettings = 129,
	SetScriptSetting = 130,
	ConfirmedQuit = 131,
	RenameTown = 132,
	ExpandTown = 133,
	DeleteTown = 134,
	QueryRailStationJoinCandidates = 135,
	ListMapSigns = 136,
	PlaceMapSign = 137,
	RenameMapSign = 138,
	QueryWaypointDetail = 139,
	RenameWaypoint = 140,
	SetNativeSignPresentation = 141,
	QueryBridgeCandidates = 142,
	QueryVehicleService = 143,
	ChangeServiceInterval = 144,
	RemoveRoadStop = 145,
	BuildBuoy = 146,
	BuildRoadWaypoint = 147,
	RemoveRoadWaypoint = 148,
	RenameStation = 149,
	RenameDepot = 150,
	CloneOrder = 151,
	ForceTrainProceed = 152,
	TurnRoadVehicle = 153,
	OpenCloseAirport = 154,
	MassStartStop = 155,
	DepotMassSell = 156,
	BuildObjectArea = 157,
	EstimateLevelLand = 158, // Additive query-only request; older helpers reject it.
};

enum class TownCatchmentHighlight : uint8_t {
	None = 0,
	OwnedStation = 1,
	ServedHouse = 2,
	UnservedHouse = 3,
};

inline constexpr uint32_t MAX_SCRIPT_RECORDS = 64;
inline constexpr uint32_t MAX_SCRIPT_SETTINGS = 64;
inline constexpr uint32_t MAX_SCRIPT_NAME_BYTES = 128;
inline constexpr uint32_t MAX_SCRIPT_DESCRIPTION_BYTES = 256;
inline constexpr uint32_t MAX_SCRIPT_SETTING_NAME_BYTES = 128;
inline constexpr uint32_t MAX_SCRIPT_SETTING_DESCRIPTION_BYTES = 256;

struct ScriptRecord {
	int32_t version;
	uint8_t selected;
	uint8_t reserved[3];
	char name[MAX_SCRIPT_NAME_BYTES];
	char author[MAX_SCRIPT_NAME_BYTES];
	char description[MAX_SCRIPT_DESCRIPTION_BYTES];
};

struct ScriptSettingRecord {
	int32_t value;
	int32_t default_value;
	int32_t minimum;
	int32_t maximum;
	int32_t step;
	uint8_t flags; // bit 0 boolean, bit 1 in-game editable, bit 2 developer-only.
	uint8_t reserved[3];
	char name[MAX_SCRIPT_SETTING_NAME_BYTES];
	char description[MAX_SCRIPT_SETTING_DESCRIPTION_BYTES];
};

inline constexpr uint32_t MULTIPLAYER_COMPANY_FLAG_AI = 1u << 0;
inline constexpr uint32_t MULTIPLAYER_COMPANY_FLAG_CAN_JOIN = 1u << 1;
inline constexpr uint32_t MULTIPLAYER_CLIENT_FLAG_LOCAL = 1u << 0;
inline constexpr uint32_t MULTIPLAYER_CLIENT_FLAG_SPECTATOR = 1u << 1;
inline constexpr uint32_t MULTIPLAYER_CLIENT_FLAG_AI = 1u << 2;
inline constexpr uint32_t MULTIPLAYER_CLIENT_FLAG_CAN_JOIN = 1u << 3;
inline constexpr uint32_t MULTIPLAYER_CHAT_DESTINATION_BROADCAST = 0;
inline constexpr uint32_t MULTIPLAYER_CHAT_DESTINATION_TEAM = 1;
inline constexpr uint32_t MULTIPLAYER_CHAT_DESTINATION_CLIENT = 2;

inline constexpr uint32_t NATIVE_NETWORKING_FLAG = 1u << 8;

inline constexpr uint8_t CATENARY_NO_RAIL_MASTS = 1u << 0;
inline constexpr uint8_t CATENARY_UNDER_LOW_BRIDGE = 1u << 1;

struct TileRecord {
	uint16_t x;
	uint16_t y;
	uint8_t tile_type;
	uint8_t slope;
	uint8_t owner;
	uint8_t corner_north_height;
	uint8_t corner_east_height;
	uint8_t corner_south_height;
	uint8_t corner_west_height;
	uint8_t rail_track_bits;
	uint8_t rail_type;
	uint8_t road_bits;
	uint8_t road_type;
	uint8_t station_type;
	uint8_t raw_type; // Native airport type for airport tiles; otherwise native TileType.
	uint8_t feature_flags; // Tile feature bits 0..4; native surface bits 5..7.
	uint8_t reserved; // Tile-kind data; road stops use ROAD_STOP_*; clear tiles pack ClearGround/density; non-lock water packs WaterTileType[0:2] and WaterClass[3:4]; locks pack WaterTileType[0:2], part[3:4] and direction[5:6]; houses pack stage/footprint/north/stadium/church; tunnelbridge tiles pack direction[0:1], transport[2:3], tunnel[4], snow/desert[5].
	uint16_t signal_trackdirs;
	uint16_t signal_green_trackdirs;
	uint16_t signal_semaphore_trackdirs;
	uint16_t signal_reserved; // Low byte: tile-kind data (tram RoadBits in low nibble); high byte: native reserved rail TrackBits.
	uint64_t signal_type_by_trackdir; // Three bits per Trackdir, values from SignalType.
	uint32_t entity_id; // Tile-kind data: station/industry ID, house/tree type, paired tunnelbridge endpoint TileIndex, or clear-field stage[0:3].
	uint32_t parent_id; // House town ID; non-depot road town ID (bit 30 valid, bit 31 town-owned); tree state; clear fields farm/fence data; bridge tile BridgeType.
	uint8_t town_catchment; // TownCatchmentHighlight for the town selected by the RegionSnapshot request.
	uint8_t rail_catenary_track_bits; // Native visible rail TrackBits (low six bits).
	uint8_t road_catenary_bits; // Powered road edges, native RoadBits (low four bits).
	uint8_t tram_catenary_bits; // Powered tram edges, native RoadBits (low four bits).
	uint8_t catenary_flags; // CATENARY_* layout constraints for stations and low bridges.
	uint8_t catchment_reserved[3];
};

struct VehicleRecord {
	uint32_t id;
	int32_t x;
	int32_t y;
	int32_t z;
	uint16_t speed;
	uint16_t engine_id;
	uint16_t cargo_capacity;
	uint16_t cargo_type;
	uint8_t vehicle_type;
	uint8_t direction;
	uint8_t owner;
	uint8_t cargo_subtype;
	uint8_t role_flags; // bit 0: front engine; bit 1: articulated; bit 2: bus; bit 3: free wagon
	uint8_t reserved; // EngineClass for front train engines; zero for other vehicles.
	uint16_t group_id; // Native OpenTTD GroupID, including DEFAULT_GROUP for ungrouped vehicles.
	uint32_t consist_head_id; // Train head for every train part; 0xFFFFFFFF for non-trains.
	uint32_t next_vehicle_id; // Next physical consist part; 0xFFFFFFFF at chain end.
	char display_speed_text[64];
};

struct SavegameRecord {
	char name[MAX_SAVEGAME_NAME_BYTES];
	int64_t modified_time; // FIOS_DIRECTORY_MTIME for native parent/directory/drive entries.
};

struct HighScoreRecord {
	uint16_t score;
	uint8_t profile;
	uint8_t reserved;
	char name[MAX_HIGHSCORE_NAME_BYTES];
};

struct NewsRecord {
	int32_t year;
	uint8_t month;
	uint8_t day;
	uint8_t type;
	uint8_t style;
	uint32_t ref1_tile;
	uint32_t ref2_tile;
	char headline[MAX_NEWS_HEADLINE_BYTES];
};

/** Waypoint and Depot entities are published only with a region snapshot, after the other kinds. */
enum class EntityKind : uint8_t { Station = 1, Industry = 2, Town = 3, Waypoint = 4, Depot = 5 };

/** Depot entity flags published in NativeEntityRecord::reserved for EntityKind::Depot. */
inline constexpr uint16_t DEPOT_ENTITY_FLAG_CUSTOM_NAME = 1u << 0;

/** Town entity flags published in NativeEntityRecord::reserved and TownDetailRecord::flags. */
inline constexpr uint16_t TOWN_ENTITY_FLAG_IS_GROWING = 1u << 0;
inline constexpr uint16_t TOWN_ENTITY_FLAG_IS_CITY = 1u << 1;
inline constexpr uint16_t TOWN_ENTITY_FLAG_FUNDED_BUILDINGS = 1u << 2;
inline constexpr uint16_t TOWN_ENTITY_FLAG_ROAD_REBUILD = 1u << 3;
inline constexpr uint16_t TOWN_ENTITY_FLAG_HAS_LOCAL_RATING = 1u << 4;
inline constexpr uint16_t TOWN_ENTITY_FLAG_HAS_LOCAL_STATUE = 1u << 5;
inline constexpr uint16_t TOWN_ENTITY_FLAG_LOCAL_EXCLUSIVE = 1u << 6;
inline constexpr uint16_t TOWN_ENTITY_FLAG_OTHER_EXCLUSIVE = 1u << 7;
inline constexpr uint16_t TOWN_ENTITY_FLAG_LOCAL_UNWANTED = 1u << 8;
inline constexpr uint16_t TOWN_DETAIL_FLAG_NOISE_ENABLED = 1u << 9;
inline constexpr uint16_t TOWN_DETAIL_FLAG_WALLCLOCK_UNITS = 1u << 10;
inline constexpr uint16_t TOWN_DETAIL_FLAG_CUSTOM_GROWTH = 1u << 11;

/** Industry entity flags published in NativeEntityRecord::reserved and IndustryDetailRecord::flags. */
inline constexpr uint16_t INDUSTRY_ENTITY_FLAG_CLOSING = 1u << 0;
inline constexpr uint16_t INDUSTRY_ENTITY_FLAG_STOCKPILING = 1u << 1;
inline constexpr uint16_t INDUSTRY_DETAIL_FLAG_WALLCLOCK_UNITS = 1u << 2;

inline constexpr uint32_t MAX_TOWN_SUPPLIED_CARGOS = 16;
inline constexpr uint32_t MAX_CARGO_HISTORY_MONTHS = 24;
// OpenTTD 16.0-RC2 Town/Industry history: up to 24 completed months.
// Index 0 = oldest available sample, higher indices = more recent.
// production_history / transported_history match native history[].production / .transported.
// Empty when history_count == 0 (no data or invalid ID).
inline constexpr uint32_t MAX_TOWN_CARGO_GOALS = 8;
inline constexpr uint32_t MAX_TOWN_COMPANY_RATINGS = 16;
inline constexpr uint32_t MAX_TOWN_ACTIONS = 8;
inline constexpr uint32_t MAX_TOWN_ACTION_NAME_BYTES = 96;
inline constexpr uint32_t MAX_TOWN_ACTION_DESC_BYTES = 256;
inline constexpr uint32_t MAX_INDUSTRY_PRODUCED_CARGOS = 16;
inline constexpr uint32_t MAX_INDUSTRY_ACCEPTED_CARGOS = 16;

struct NativeEntityRecord {
	uint32_t id;
	uint32_t parent_id;
	uint32_t metric_a; // Station/Waypoint: facilities; Industry: summed produced rate; Town: population.
	uint32_t metric_b; // Station: total waiting; Industry: summed produced waiting; Town: num_houses; Waypoint: StationType.
	uint32_t metric_c; // Station: avg rating; Industry: prod_level[0:7] | ctlflags[8:15] | produced_cnt[16:23] | accepted_cnt[24:31]; Town: growth_rate[0:15] | grow_counter[16:31].
	uint32_t metric_d; // Station: rated_count; Industry: native industry type; Town: local_rating(int16)[0:15] | growth_days[16:31].
	uint8_t kind;
	uint8_t owner;
	uint16_t reserved; // Town: TOWN_ENTITY_FLAG_*; Industry: INDUSTRY_ENTITY_FLAG_*.
	uint64_t cargo_acceptance_mask; // Station/Industry: accepted cargo bitmask.
	uint64_t cargo_rating_mask; // Station: rated cargo bitmask; Industry: produced cargo bitmask.
	char name[MAX_ENTITY_NAME_BYTES];
	int32_t tile_x;
	int32_t tile_y;
};

struct TownSuppliedCargoRecord {
	uint8_t cargo_type;
	uint8_t pct_transported_last_month; // OpenTTD ToPercent8(history[LAST_MONTH].PctTransported()), 0..100.
	uint8_t history_count; // Number of valid monthly samples.
	uint8_t history_quarter_count; // Number of valid quarterly graph samples.
	uint8_t history_year_count; // Number of valid yearly graph samples.
	uint8_t reserved;
	uint8_t legend_r;
	uint8_t legend_g;
	uint8_t legend_b;
	uint8_t legend_a;
	uint32_t history_month_valid_mask; // Bit n marks the native graph sample at monthly array slot n.
	uint32_t history_quarter_valid_mask;
	uint32_t history_year_valid_mask;
	uint32_t production_last_month;
	uint32_t transported_last_month;
	uint32_t production_this_month;
	uint32_t transported_this_month;
	uint32_t production_last_quarter; // Latest native HISTORY_QUARTER graph point.
	uint32_t transported_last_quarter;
	uint32_t production_last_year; // Latest native HISTORY_YEAR graph point.
	uint32_t transported_last_year;
	uint32_t production_history[MAX_CARGO_HISTORY_MONTHS]; // Index 0 = oldest, higher = more recent.
	uint32_t transported_history[MAX_CARGO_HISTORY_MONTHS];
	uint32_t production_quarter_history[MAX_CARGO_HISTORY_MONTHS];
	uint32_t transported_quarter_history[MAX_CARGO_HISTORY_MONTHS];
	uint32_t production_year_history[MAX_CARGO_HISTORY_MONTHS];
	uint32_t transported_year_history[MAX_CARGO_HISTORY_MONTHS];
	char cargo_name[64];
};

struct TownCargoGoalRecord {
	uint8_t effect; // Native TownAcceptanceEffect.
	uint8_t cargo_type;
	uint8_t flags; // bit 0: general (winter/desert); bit 1: met; bit 2: winter_only.
	uint8_t reserved;
	uint32_t delivered_last_month;
	uint32_t goal;
	char cargo_name[64];
};

struct TownCompanyRatingRecord {
	uint8_t company_id;
	uint8_t flags; // bit 0: local company; bit 1: exclusive rights; bit 2: statue; bit 3: unwanted.
	int16_t rating; // OpenTTD raw rating (-1000..1000).
	char company_name[64];
	char rating_label[64];
};

struct TownActionRecord {
	uint8_t action; // Native TownAction (0..7).
	uint8_t flags; // bit 0: enabled in settings; bit 1: available via GetMaskOfTownActions; bit 2: affordable.
	uint16_t reserved;
	uint32_t reserved2;
	int64_t cost; // Native OpenTTD cost (_price[Price::TownAction] * GetTownActionCost(action) >> 8).
	char name[MAX_TOWN_ACTION_NAME_BYTES];
	char description[MAX_TOWN_ACTION_DESC_BYTES];
};

struct TownDetailRecord {
	uint32_t valid;
	uint32_t town_id;
	int32_t tile_x;
	int32_t tile_y;
	uint32_t population;
	uint32_t num_houses;
	uint16_t growth_rate; // Native Town::growth_rate (ticks; 0xFFFF = none).
	uint16_t grow_counter; // Native Town::grow_counter (ticks remaining).
	uint32_t growth_days; // RoundDivSU(growth_rate + 1, Ticks::DAY_TICKS) when growing, else 0.
	uint16_t flags; // TOWN_ENTITY_FLAG_* and TOWN_DETAIL_FLAG_*.
	uint16_t noise_reached;
	uint16_t max_noise;
	uint8_t fund_buildings_months;
	uint8_t road_build_months;
	uint8_t exclusive_company; // 0xFF when none.
	uint8_t exclusive_counter;
	uint8_t local_unwanted_months;
	uint8_t layout; // Native TownLayout.
	int16_t local_rating; // Raw rating when local company has a rating, else 0.
	uint16_t reserved; // Native economy.dist_local_authority distance in tiles.
	char name[MAX_ENTITY_NAME_BYTES];
	char local_rating_label[64];
	uint32_t supplied_count;
	TownSuppliedCargoRecord supplied[MAX_TOWN_SUPPLIED_CARGOS];
	uint32_t goal_count;
	TownCargoGoalRecord goals[MAX_TOWN_CARGO_GOALS];
	uint32_t rating_count;
	TownCompanyRatingRecord ratings[MAX_TOWN_COMPANY_RATINGS];
	uint32_t action_count;
	TownActionRecord actions[MAX_TOWN_ACTIONS];
	int32_t history_capture_calendar_year;
	int32_t history_capture_economy_year;
	uint8_t history_capture_calendar_month;
	uint8_t history_capture_economy_month;
	uint8_t history_capture_reserved[2];
};

struct IndustryProducedCargoRecord {
	uint8_t cargo_type;
	uint8_t rate; // Native ProducedCargo::rate (0..255).
	uint8_t pct_transported_last_month; // OpenTTD ToPercent8(history[LAST_MONTH].PctTransported()), 0..100.
	uint8_t history_count; // Number of valid monthly samples.
	uint8_t history_quarter_count; // Number of valid quarterly graph samples.
	uint8_t history_year_count; // Number of valid yearly graph samples.
	uint8_t legend_r;
	uint8_t legend_g;
	uint8_t legend_b;
	uint8_t legend_a;
	uint32_t history_month_valid_mask;
	uint32_t history_quarter_valid_mask;
	uint32_t history_year_valid_mask;
	uint16_t waiting;
	uint16_t production_last_month;
	uint16_t transported_last_month;
	uint16_t production_this_month;
	uint16_t transported_this_month;
	uint32_t production_last_quarter; // Latest native HISTORY_QUARTER graph point.
	uint32_t transported_last_quarter;
	uint32_t production_last_year; // Latest native HISTORY_YEAR graph point.
	uint32_t transported_last_year;
	uint32_t production_history[MAX_CARGO_HISTORY_MONTHS]; // Index 0 = oldest, higher = more recent.
	uint32_t transported_history[MAX_CARGO_HISTORY_MONTHS];
	uint32_t production_quarter_history[MAX_CARGO_HISTORY_MONTHS];
	uint32_t transported_quarter_history[MAX_CARGO_HISTORY_MONTHS];
	uint32_t production_year_history[MAX_CARGO_HISTORY_MONTHS];
	uint32_t transported_year_history[MAX_CARGO_HISTORY_MONTHS];
	char cargo_name[64];
};

struct IndustryAcceptedCargoRecord {
	uint8_t cargo_type;
	uint8_t flags; // bit 0: stockpiling; bit 1: has_history.
	uint16_t waiting;
	uint16_t accepted_last_month;
	uint16_t accepted_this_month;
	char cargo_name[64];
};

struct IndustryDetailRecord {
	uint32_t valid;
	uint32_t industry_id;
	uint32_t town_id; // 0xFFFFFFFF when none.
	int32_t tile_x;
	int32_t tile_y;
	int32_t centre_tile_x;
	int32_t centre_tile_y;
	uint16_t width;
	uint16_t height;
	uint8_t industry_type;
	uint8_t prod_level; // Native Industry::prod_level (0=closure, 16=default, 128=max).
	uint8_t ctlflags;
	uint8_t owner;
	uint8_t founder;
	uint8_t exclusive_supplier;
	uint8_t exclusive_consumer;
	uint8_t reserved_byte;
	uint16_t flags; // INDUSTRY_ENTITY_FLAG_* and INDUSTRY_DETAIL_FLAG_*.
	uint16_t prod_level_pct; // RoundDivSU(prod_level * 100, PRODLEVEL_DEFAULT).
	char name[MAX_ENTITY_NAME_BYTES];
	char type_name[MAX_INDUSTRY_TYPE_NAME_BYTES];
	char town_name[MAX_ENTITY_NAME_BYTES];
	uint32_t produced_count;
	IndustryProducedCargoRecord produced[MAX_INDUSTRY_PRODUCED_CARGOS];
	uint32_t accepted_count;
	IndustryAcceptedCargoRecord accepted[MAX_INDUSTRY_ACCEPTED_CARGOS];
	uint32_t reserved_tail;
	int32_t history_capture_calendar_year;
	int32_t history_capture_economy_year;
	uint8_t history_capture_calendar_month;
	uint8_t history_capture_economy_month;
	uint8_t history_capture_reserved[2];
};

inline constexpr uint8_t STATION_CARGO_FLAG_ACCEPTED = 1u << 0;
inline constexpr uint8_t STATION_CARGO_FLAG_RATED    = 1u << 1;
inline constexpr uint8_t STATION_CARGO_FLAG_SUPPLIED = 1u << 2; // Nearby industry/town in catchment produces this cargo.

struct StationCargoRecord {
	uint32_t station_id;
	uint32_t waiting;
	uint8_t cargo_type;
	uint8_t rating;
	uint8_t flags; // STATION_CARGO_FLAG_* (bit 0: accepted, bit 1: has rating, bit 2: supplied by catchment)
	uint8_t reserved;
};

struct VehicleDetailRecord {
	uint32_t id;
	int64_t profit_this_year;
	int64_t profit_last_year;
	uint16_t reliability;
	uint16_t order_count;
	uint16_t manual_order_count;
	uint16_t order_destination;
	uint8_t current_order_type;
	uint8_t current_order_index;
	uint8_t state_flags; // bit 0 stopped, 1 hidden, 2 crashed, 3 aircraft broken, 4 stopped in depot, 5 shared orders, 6 timetable autofill, 7 timetable started
	uint8_t reserved; // for OT_GOTO_DEPOT: depot order type bits 0..2, depot action bits 3..5
	char name[MAX_VEHICLE_NAME_BYTES]; // UTF-8 custom name; empty means use OpenTTD's localized default name
	uint64_t refit_mask; // Native engine cargo refit mask, indexed by CargoType.
	int32_t timetable_start_year; // Native economy year; -1 when no timetable start date is set.
	uint8_t timetable_start_month; // Native economy month, 0-based.
	uint8_t timetable_start_day; // Native economy day of month, 1-based.
	uint8_t timetable_start_reserved[2];
	int32_t lateness_counter; // Native timetable lateness in game ticks.
	uint32_t unit_number;
	uint32_t age_days;
	uint32_t time_to_live_days;
	uint16_t max_speed;
	uint16_t total_length;
	int64_t total_value;
	uint32_t cargo_capacity_by_type[64];
	char display_name[MAX_VEHICLE_NAME_BYTES]; // Native localized name used by the OpenTTD vehicle-list sorter.
	char display_max_speed_text[64];
};

struct GroupRecord {
	uint16_t id;
	uint16_t parent_id;
	uint8_t vehicle_type;
	uint8_t flags; // bit 0: ReplaceProtection; bit 1: ReplaceWagonRemoval.
	uint16_t vehicle_count;
	char name[MAX_GROUP_NAME_BYTES]; // Empty means use OpenTTD's localized default group name.
};

struct AutoReplaceRuleRecord {
	uint16_t group_id;
	uint16_t from_engine;
	uint16_t to_engine;
	uint8_t flags; // bit 0: replace only when old.
	uint8_t reserved;
	char from_name[MAX_ENGINE_NAME_BYTES];
	char to_name[MAX_ENGINE_NAME_BYTES];
};

struct VehicleOrderRecord {
	uint32_t vehicle_id;
	uint16_t destination;
	uint16_t max_speed;
	uint16_t wait_time;
	uint16_t travel_time;
	uint8_t order_index;
	uint8_t order_type;
	uint8_t load_type;
	uint8_t unload_type;
	uint8_t non_stop_flags;
	uint8_t stop_location;
	uint8_t flags; // bit 0: wait timetabled, bit 1: travel timetabled, bit 2: refit, bit 3: auto-refit
	uint8_t refit_cargo;
	uint8_t condition_variable;
	uint8_t condition_comparator;
	uint8_t condition_skip_to_order;
	uint8_t condition_reserved;
	uint16_t condition_value;
	uint8_t depot_order_type;
	uint8_t depot_action_type;
	uint16_t depot_reserved;
};

struct CompanyFinanceYearRecord {
	int32_t economy_year; // Offset from the current economy year: 0 is current, 1 and 2 are prior years.
	int64_t category_amounts[FINANCE_CATEGORY_COUNT]; // Indexed in OpenTTD ExpensesType order.
};

struct SubsidyRecord {
	uint16_t id;
	uint16_t remaining_months;
	uint32_t source_tile;
	uint32_t destination_tile;
	uint8_t cargo_type;
	uint8_t source_type;
	uint8_t destination_type;
	uint8_t awarded_company; // 0xFF when offered and not yet awarded.
	char cargo_name[64];
	char source_name[64];
	char destination_name[64];
	char company_name[64];
};

struct MapOverviewRecord {
	uint16_t feature_flags; // Bit n is set when any tile covered by this display cell has TileType n.
	uint16_t elevation_quarters; // Sum of the four center-tile corner heights; divide by four for tile height.
	uint8_t tile_type;
	uint8_t slope;
	uint8_t owner;
	uint8_t reserved; // 0..255: percentage coverage by the selected Local Authority zone.
	uint8_t corner_north_height;
	uint8_t corner_east_height;
	uint8_t corner_south_height;
	uint8_t corner_west_height;
};

struct EngineRecord {
	uint16_t id;
	uint8_t vehicle_type;
	uint8_t flags; // bit 0: train wagon; bit 1: carries default cargo
	int64_t purchase_cost;
	int64_t running_cost;
	uint32_t max_speed;
	uint32_t power;
	uint32_t capacity;
	uint8_t cargo_type;
	uint8_t reserved[3]; // Byte 0 is native EngineClass for trains; byte 1 is native RoadType for road vehicles.
	char name[MAX_ENGINE_NAME_BYTES];
	uint64_t refit_mask;
	char display_max_speed_text[64];
};

struct CargoRecord {
	uint8_t cargo_type;
	uint8_t reserved[3]; // Bytes 0-1 are the native 16-bit CargoClasses mask; byte 2 reserved.
	char name[MAX_CARGO_NAME_BYTES];
};

struct AirportRecord {
	uint8_t type;
	uint8_t layout_count;
	uint8_t size_x;
	uint8_t size_y;
	uint8_t flags; // bit 0 enabled, bit 1 available in the current game date/settings.
	uint8_t reserved[3];
	char name[MAX_AIRPORT_NAME_BYTES];
};

struct RailTypeRecord {
	uint8_t type;
	uint8_t flags; // bit 0 defined by loaded content, bit 1 currently available to the local company/editor.
	uint8_t reserved[2];
	char name[MAX_RAIL_TYPE_NAME_BYTES];
};

struct RoadTypeRecord {
	uint8_t type;
	uint8_t flags; // bit 0 defined by loaded content, bit 1 currently available to the local company/editor, bit 2 tram.
	uint8_t reserved[2];
	char name[MAX_ROAD_TYPE_NAME_BYTES];
};

struct IndustryTypeRecord {
	uint8_t type;
	uint8_t layout_count;
	uint8_t flags; // bit 0 enabled in loaded content, bit 1 available in the current landscape.
	uint8_t reserved;
	char name[MAX_INDUSTRY_TYPE_NAME_BYTES];
};

struct RefitOptionRecord {
	uint8_t cargo_type;
	uint8_t subtype;
	uint16_t reserved;
	uint32_t capacity;
	uint16_t mail_capacity;
	uint16_t reserved2;
	int64_t cost;
	uint32_t subtype_string_id;
	char subtype_name[MAX_CARGO_NAME_BYTES];
};

/** Settings supplied to OpenTTD's native random-map generator. */
struct NewGameSettingsRecord {
	uint16_t custom_town_number;
	uint16_t custom_industry_number;
	uint8_t land_generator;
	uint8_t tgen_smoothness;
	uint8_t variety;
	uint8_t landscape;
	uint8_t number_towns;
	uint8_t industry_density;
	uint8_t average_height;
	uint8_t amount_of_rivers;
	uint8_t terrain_type;
	uint8_t sea_lakes;
	uint8_t custom_terrain_type;
	uint8_t custom_sea_level;
	uint32_t generation_seed; // GENERATE_NEW_SEED selects a random seed.
	int32_t starting_year;
	uint8_t snow_coverage; // OpenTTD game_creation.snow_coverage, 0..100.
	uint8_t desert_coverage; // OpenTTD game_creation.desert_coverage, 0..100.
	uint8_t water_borders; // BorderFlags bits 0..3; bit 4 selects Random.
	uint8_t water_border_preset; // BorderFlagPresets: Random=0, Manual=1, InfiniteWater=2.
	uint8_t freeform_edges;
};

struct ObjectSpecRecord {
	uint16_t type;
	uint8_t width;
	uint8_t height;
	uint8_t views;
	uint8_t flags; // ObjectFlag bits; native command still validates availability and placement.
	char name[MAX_OBJECT_NAME_BYTES];
};

struct NewGRFRecord {
	uint32_t catalog_index; // Index in the selected native catalog (active set or installed files).
	uint32_t grfid; // Flattened four-character NewGRF identifier.
	uint32_t version;
	uint32_t flags; // bit 0 active, 1 invalid, 2 compatible substitute, 3 system, 4 static.
	uint16_t parameter_count;
	uint8_t status; // Native GRFStatus.
	uint8_t reserved;
	uint8_t md5sum[16];
	char name[MAX_NEWGRF_NAME_BYTES];
	char description[MAX_NEWGRF_DESCRIPTION_BYTES];
	char filename[MAX_NEWGRF_FILENAME_BYTES];
};

struct NewGRFParameterRecord {
	uint32_t index; // Display row in the selected GRF parameter window.
	uint32_t value;
	uint32_t default_value;
	uint32_t minimum;
	uint32_t maximum;
	uint8_t type; // 0 numeric/enumerated, 1 boolean.
	uint8_t flags; // bit 0 has native name, bit 1 has description, bit 2 all values have labels.
	uint16_t reserved;
	char name[128];
	char description[256];
};

struct NewGRFContentRecord {
	uint32_t content_id; // Native content-server identifier.
	uint32_t grfid; // Flattened NewGRF identifier.
	uint32_t file_size;
	uint32_t state; // Native ContentInfo::State.
	uint32_t flags; // bit 0 upgrade, bit 1 manually selected, bit 2 selected as dependency.
	uint8_t md5sum[16];
	char name[MAX_NEWGRF_CONTENT_NAME_BYTES];
	char version[MAX_NEWGRF_CONTENT_VERSION_BYTES];
	char description[MAX_NEWGRF_CONTENT_DESCRIPTION_BYTES];
	char url[MAX_NEWGRF_CONTENT_URL_BYTES];
};

/** Native OpenTTD client connection state for the Unreal multiplayer panel. */
enum class MultiplayerJoinState : uint32_t {
	Disconnected = 0,
	Connecting = 1,
	Authorizing = 2,
	WaitingForClients = 3,
	DownloadingMap = 4,
	ProcessingMap = 5,
	RegisteringCompany = 6,
	Connected = 7,
	Failed = 8,
	PasswordRequired = 9,
};

/** Stable bridge-level reasons; native localized dialogs remain OpenTTD-owned. */
enum class MultiplayerError : uint32_t {
	None = 0,
	ConnectionFailed = 1,
	ServerFull = 2,
	ServerBanned = 3,
	ServerRejected = 4,
	ConnectionLost = 5,
	Desync = 6,
	Savegame = 7,
	NewGRFMismatch = 8,
	MalformedPacket = 9,
};

struct MultiplayerStatusRecord {
	uint32_t state;
	uint32_t error;
	uint32_t waiting_clients;
	uint32_t bytes_received;
	uint32_t bytes_total;
	uint32_t attempt_id; // Incremented whenever a bridge connect command is processed; zero means none yet.
};

enum class MultiplayerServerStatus : uint32_t {
	Offline = 0,
	Online = 1,
	Full = 2,
	Banned = 3,
	TooOld = 4,
};

enum class MultiplayerServerSearchState : uint32_t {
	Idle = 0,
	Searching = 1,
	Ready = 2,
	Failed = 3,
};

enum class MultiplayerServerSource : uint32_t {
	Internet = 0,
	LAN = 1,
};

constexpr bool IsCurrentMultiplayerServerSearchCompletion(uint32_t expected_source, uint32_t expected_generation,
		uint32_t callback_source, uint32_t callback_generation)
{
	return expected_generation != 0 && expected_source == callback_source && expected_generation == callback_generation;
}

static_assert(IsCurrentMultiplayerServerSearchCompletion(0, 9, 0, 9));
static_assert(!IsCurrentMultiplayerServerSearchCompletion(0, 9, 0, 8));
static_assert(!IsCurrentMultiplayerServerSearchCompletion(1, 9, 0, 9));

constexpr bool IsTTD3DMultiplayerServerSearchGeneration(uint32_t generation)
{
	return generation != 0;
}

constexpr bool IsTTD3DListingConnectorFailure(uint32_t connector_generation, uint32_t pending_generation)
{
	return IsTTD3DMultiplayerServerSearchGeneration(connector_generation) && connector_generation == pending_generation;
}

constexpr uint32_t NextCoordinatorConnectorAttempt(uint32_t attempt)
{
	return ++attempt == 0 ? 1 : attempt;
}

constexpr bool IsCurrentCoordinatorConnectorAttempt(uint32_t current_attempt, uint32_t callback_attempt)
{
	return current_attempt != 0 && current_attempt == callback_attempt;
}

template <typename ListingQueue>
uint32_t CurrentMultiplayerServerListingGeneration(const ListingQueue &pending)
{
	return pending.empty() ? 0u : pending.front();
}

template <typename ListingQueue>
uint32_t ConsumeMultiplayerServerListingGeneration(ListingQueue &pending)
{
	if (pending.empty()) return 0;
	const uint32_t generation = pending.front();
	pending.pop_front();
	return generation;
}

template <typename ListingQueue>
size_t PendingMultiplayerServerListingRetryCount(const ListingQueue &pending)
{
	return pending.size();
}

template <typename ListingQueue>
bool ConsumeFailedNativeMultiplayerServerListing(ListingQueue &pending)
{
	if (pending.empty() || IsTTD3DMultiplayerServerSearchGeneration(pending.front())) return false;
	pending.pop_front();
	return true;
}

constexpr bool ShouldReconnectGameCoordinator(bool is_server)
{
	return is_server;
}

template <typename ListingQueue, typename OnTTD3DFailure>
void FailMultiplayerServerListings(ListingQueue &pending, OnTTD3DFailure on_failure)
{
	while (!pending.empty()) {
		const uint32_t generation = ConsumeMultiplayerServerListingGeneration(pending);
		if (IsTTD3DMultiplayerServerSearchGeneration(generation)) on_failure(generation);
	}
}

static_assert(IsTTD3DMultiplayerServerSearchGeneration(9));
static_assert(!IsTTD3DMultiplayerServerSearchGeneration(0));
static_assert(!IsTTD3DListingConnectorFailure(0, 9));
static_assert(IsTTD3DListingConnectorFailure(9, 9));
static_assert(!IsTTD3DListingConnectorFailure(8, 9));
static_assert(NextCoordinatorConnectorAttempt(0) == 1);
static_assert(NextCoordinatorConnectorAttempt(UINT32_MAX) == 1);
static_assert(IsCurrentCoordinatorConnectorAttempt(4, 4));
static_assert(!IsCurrentCoordinatorConnectorAttempt(5, 4));

inline constexpr uint32_t MULTIPLAYER_SERVER_FLAG_REFRESHING = 1u << 0;
inline constexpr uint32_t MULTIPLAYER_SERVER_FLAG_VERSION_COMPATIBLE = 1u << 1;
inline constexpr uint32_t MULTIPLAYER_SERVER_FLAG_CONTENT_COMPATIBLE = 1u << 2;
inline constexpr uint32_t MULTIPLAYER_SERVER_FLAG_PASSWORD = 1u << 3;
inline constexpr uint32_t MULTIPLAYER_SERVER_FLAG_DEDICATED = 1u << 4;

struct MultiplayerCompanyRecord {
	uint32_t flags; // MULTIPLAYER_COMPANY_FLAG_*.
	uint16_t client_count;
	uint8_t company_id;
	uint8_t reserved;
	char name[MAX_MULTIPLAYER_COMPANY_NAME_BYTES];
	char president_name[MAX_MULTIPLAYER_PRESIDENT_NAME_BYTES];
};

struct MultiplayerClientRecord {
	uint32_t client_id; // Session-scoped native client identifier.
	uint32_t flags; // MULTIPLAYER_CLIENT_FLAG_*.
	uint8_t company_id; // 0xFF when spectating.
	uint8_t reserved[3];
	char client_name[MAX_NETWORK_CLIENT_NAME_BYTES];
};

struct MultiplayerChatRecord {
	uint32_t sequence; // Monotonic within this OpenTTD process session.
	uint32_t colour; // Packed native ExtendedTextColour: colour in low byte, flags in high byte.
	uint32_t duration_seconds;
	char message[MAX_MULTIPLAYER_CHAT_BYTES]; // Formatted native message, UTF-8.
};

struct MultiplayerHostConfigRecord {
	uint32_t visibility; // ServerGameType: Local=0, Public=1, InviteOnly=2.
	uint32_t max_clients; // OpenTTD limit: 2..255.
	uint32_t max_companies; // OpenTTD limit: 1..15.
	char server_name[MAX_MULTIPLAYER_HOST_NAME_BYTES]; // UTF-8, null-terminated.
};

struct MultiplayerServerRecord {
	uint32_t status; // MultiplayerServerStatus.
	uint32_t flags; // MULTIPLAYER_SERVER_FLAG_*.
	uint16_t map_width;
	uint16_t map_height;
	uint8_t clients_on;
	uint8_t clients_max;
	uint8_t companies_on;
	uint8_t companies_max;
	uint8_t spectators_on;
	uint8_t landscape;
	uint16_t reserved;
	char address[MAX_MULTIPLAYER_SERVER_ADDRESS_BYTES];
	char server_name[MAX_MULTIPLAYER_SERVER_NAME_BYTES];
	char revision[MAX_MULTIPLAYER_SERVER_REVISION_BYTES];
	int32_t calendar_date; // OpenTTD calendar days since the native calendar epoch.
	uint64_t ticks_playing; // Native unpaused game ticks.
};

enum NewGRFContentCatalogState : uint32_t {
	NewGRFContentIdle = 0,
	NewGRFContentLoading = 1,
	NewGRFContentReadyState = 2,
	NewGRFContentFailed = 3,
	NewGRFContentDownloading = 4,
	NewGRFContentDownloadComplete = 5,
	NewGRFContentDownloadFailed = 6,
};

inline constexpr uint32_t MAX_NEWGRF_PARAMETERS = 128;
inline constexpr uint32_t MAX_COMPANY_NAME_BYTES = 128;
inline constexpr uint32_t MAX_PRESIDENT_NAME_BYTES = 128;

inline constexpr uint32_t MAX_MAP_SIGN_PAGE_RECORDS = 512;
inline constexpr uint32_t MAX_MAP_SIGN_NAME_BYTES = 128;
inline constexpr uint32_t MAP_SIGN_NONE = UINT32_MAX;
// BuildDock quote reuses command_sign_id: shore X/Y are 12 bits each,
// followed by the native water-facing DiagDirection. NONE means no footprint.
inline constexpr uint32_t DOCK_QUOTE_NONE = UINT32_MAX;
inline constexpr uint32_t DOCK_QUOTE_VALID = 1u << 30;
inline constexpr uint32_t DOCK_QUOTE_COORD_MASK = 0xFFFu;
inline constexpr uint32_t DOCK_QUOTE_Y_SHIFT = 12u;
inline constexpr uint32_t DOCK_QUOTE_DIRECTION_SHIFT = 24u;
inline constexpr uint8_t MAP_SIGN_EDITABLE = 1u << 0;
inline constexpr uint8_t MAP_SIGN_DEFAULT_NAME = 1u << 1;
inline constexpr uint8_t MAP_SIGN_DEITY = 1u << 2;
inline constexpr uint8_t MAP_SIGN_AI_OWNER = 1u << 3;

struct MapSignRecord {
	uint32_t id;
	int32_t x;
	int32_t y;
	int32_t z;
	uint8_t owner;
	uint8_t colour;
	uint8_t flags;
	uint8_t reserved;
	char name[MAX_MAP_SIGN_NAME_BYTES]; // Localized default or complete native UTF-8 name.
};

inline constexpr uint8_t LABEL_DISPLAY_TOWN = 0x01;
inline constexpr uint8_t LABEL_DISPLAY_STATION = 0x02;
inline constexpr uint8_t LABEL_DISPLAY_SIGN = 0x04;
inline constexpr uint8_t LABEL_DISPLAY_WAYPOINT = 0x40;
inline constexpr uint8_t LABEL_DISPLAY_COMPETITOR = 0x80;
inline constexpr uint8_t LABEL_DISPLAY_MASK = 0xC7;
inline constexpr uint8_t LABEL_STATION_FACILITY_GHOST = 0x40;
inline constexpr uint8_t LABEL_STATION_FACILITY_MASK = 0x5F;
inline constexpr uint32_t MAX_LABEL_COMPANIES = 15;
inline constexpr uint32_t MAX_WAYPOINT_VEHICLE_PAGE = 256;
inline constexpr uint8_t WAYPOINT_DETAIL_VALID = 0x01;
inline constexpr uint8_t WAYPOINT_DETAIL_IN_USE = 0x02;
inline constexpr uint8_t WAYPOINT_DETAIL_CAN_RENAME = 0x04;

struct NativeLabelColourRecord {
	uint32_t frame_rgba; // 0xRRGGBBAA, native label panel interior.
	uint32_t text_rgba; // 0xRRGGBBAA, native transparent label text.
};

struct NativeSignPresentationRecord {
	uint8_t display_options; // LABEL_DISPLAY_* using native DisplayOption bits.
	uint8_t facility_display_options; // Native StationFacility mask plus the ghost filter.
	uint8_t reserved[2];
	NativeLabelColourRecord company_colours[MAX_LABEL_COMPANIES];
	NativeLabelColourRecord neutral_colour;
};

struct WaypointDetailRecord {
	uint32_t id;
	uint32_t parent_id; // Native TownID, or UINT32_MAX if absent.
	int32_t anchor_x, anchor_y; // Tile under the native sign.
	int32_t center_x, center_y; // Classic Center button target.
	uint8_t station_type; // Native StationType (Buoy, RailWaypoint, RoadWaypoint).
	uint8_t vehicle_type; // Native VehicleType used by the scheduled vehicles list.
	uint8_t owner;
	uint8_t facilities;
	uint8_t flags; // WAYPOINT_DETAIL_*.
	uint8_t reserved[3];
	char name[MAX_ENTITY_NAME_BYTES];
};

inline constexpr uint32_t MAX_BRIDGE_CANDIDATES = 13; // Native MAX_BRIDGES.
inline constexpr uint8_t BRIDGE_CANDIDATE_SHOW_COST = 0x01;

struct BridgeCandidateRecord {
	int64_t cost; // Native chooser price, including terrain, material and infrastructure.
	uint16_t speed; // Native BridgeSpec speed. UINT16_MAX means unlimited.
	uint8_t bridge_type;
	uint8_t flags; // BRIDGE_CANDIDATE_*
	uint8_t reserved[4];
	char name[96]; // Localized native bridge material.
	char display_text[160]; // Localized native chooser row, including units/currency if shown.
};


/** Bounded detail for one primary vehicle. Fleet VehicleRecord is unchanged. */
struct VehicleServiceRecord {
	uint32_t valid;
	uint32_t vehicle_id;       // UINT32_MAX when no primary vehicle was read.
	uint32_t interval;
	uint32_t company_default;
	uint16_t flags;
	uint16_t reserved;
	uint32_t min_interval;
	uint32_t max_interval;
	uint32_t step;
	uint32_t ctrl_step;
	char display_label[160];   // Localized servicing interval and last-service line.
	char mode_labels[3][32];   // Localized Default, Days or Minutes, Percent.
};

struct SharedState {
	uint32_t magic;
	uint32_t version;
	int32_t request_sequence;
	int32_t response_sequence;
	uint32_t status;
	uint32_t request_kind;
	uint32_t script_count;
	uint32_t script_offset;
	uint32_t script_total_count;
	uint32_t script_settings_count;
	uint32_t script_settings_offset;
	uint32_t script_settings_total_count;
	uint32_t script_selected_version;
	uint8_t script_kind; // 0 AI, 1 GameScript.
	uint8_t script_slot; // AI company slot; ignored for GameScript.
	uint16_t script_reserved;
	ScriptRecord scripts[MAX_SCRIPT_RECORDS];
	ScriptSettingRecord script_settings[MAX_SCRIPT_SETTINGS];
	uint32_t command_result;
	int64_t command_cost;
	uint32_t command_error;
	uint32_t command_extra_error;
	uint32_t map_width;
	uint32_t map_height;
	int32_t request_x;
	int32_t request_y;
	uint32_t request_width;
	uint32_t request_height;
	uint32_t request_argument; // Signal commands: track[0:2], type[3:5], variant[6].
	uint32_t request_station_id; // BuildRailStation: selected native StationID; UINT32_MAX means normal adjacency/new station.
	char request_game_option_name[MAX_GAME_OPTION_NAME_BYTES];
	char request_network_client_name[MAX_NETWORK_CLIENT_NAME_BYTES]; // NetworkClientName, including null terminator.
	uint32_t tile_count;
	uint32_t vehicle_count;
	uint32_t vehicles_truncated;
	uint32_t server_epoch;
	uint32_t map_generation;
	TileRecord tiles[MAX_REGION_TILES];
	VehicleRecord vehicles[MAX_VEHICLES];
	int32_t calendar_year;
	uint8_t calendar_month;
	uint8_t calendar_day;
	uint8_t local_company;
	uint8_t company_valid;
	int64_t company_money;
	int64_t company_loan;
	uint32_t finance_year_count;
	CompanyFinanceYearRecord finance_years[FINANCE_YEAR_COUNT];
	uint32_t native_paused;
	uint16_t native_game_speed;
	uint8_t native_timetable_mode; // TimetableMode: days, seconds, or ticks.
	uint8_t native_landscape; // LandscapeType from current native game-creation settings.
	uint8_t native_tree_type_base; // First buildable native TreeType for the current landscape.
	uint8_t native_tree_type_count; // Number of buildable native TreeTypes for the current landscape.
	uint8_t native_land_generator; // LandscapeGenerator from current native game-creation settings.
	uint8_t native_tgen_smoothness; // TgenSmoothness from current native game-creation settings.
	uint8_t native_terrain_variety; // Variety setting from current native game-creation settings.
	uint8_t native_number_towns; // DifficultySettings::number_towns.
	uint8_t native_industry_density; // IndustryDensity from current native game settings.
	uint8_t native_average_height; // GenworldAverageHeight.
	uint8_t native_amount_of_rivers; // GameCreationSettings::amount_of_rivers.
	uint8_t native_terrain_type; // DifficultySettings::terrain_type.
	uint8_t native_sea_lakes; // DifficultySettings::quantity_sea_lakes.
	uint8_t native_custom_terrain_type; // GameCreationSettings::custom_terrain_type.
	uint8_t native_custom_sea_level; // GameCreationSettings::custom_sea_level.
	uint16_t native_custom_town_number;
	uint16_t native_custom_industry_number;
	uint32_t native_generation_seed;
	char request_filename[MAX_SAVEGAME_NAME_BYTES];
	char request_file_directory[MAX_SAVEGAME_NAME_BYTES]; // Exact FIOS directory captured with the selected file.
	uint32_t load_check_file_type; // AbstractFileType: Savegame=0, Scenario=1.
	uint32_t load_check_valid;
	uint32_t load_check_checkable;
	uint32_t load_check_allowed;
	uint32_t load_check_map_width;
	uint32_t load_check_map_height;
	int32_t load_check_starting_year;
	uint8_t load_check_landscape;
	uint8_t load_check_grf_compatibility;
	uint16_t load_check_grf_count;
	char load_check_name[MAX_SAVEGAME_NAME_BYTES];
	char load_check_directory[MAX_SAVEGAME_NAME_BYTES];
	char load_check_error[MAX_COMMAND_ERROR_BYTES];
	uint32_t savegame_count;
	uint32_t savegame_offset;
	uint32_t savegame_total_count;
	char savegame_directory[MAX_SAVEGAME_NAME_BYTES]; // FIOS directory for the current page.
	SavegameRecord savegames[MAX_SAVEGAMES];
	uint32_t entity_count;
	NativeEntityRecord entities[MAX_REGION_ENTITIES];
	uint32_t station_cargo_count;
	uint32_t station_cargo_truncated;
	StationCargoRecord station_cargo[MAX_STATION_CARGO_RECORDS];
	uint32_t vehicle_detail_count;
	uint32_t vehicle_details_truncated;
	VehicleDetailRecord vehicle_details[MAX_VEHICLE_DETAILS];
	uint32_t group_count;
	uint32_t groups_truncated;
	GroupRecord groups[MAX_GROUPS];
	uint32_t autoreplace_rule_count;
	uint32_t autoreplace_rules_truncated;
	AutoReplaceRuleRecord autoreplace_rules[MAX_AUTOREPLACE_RULES];
	uint32_t vehicle_order_count;
	uint32_t vehicle_orders_truncated;
	VehicleOrderRecord vehicle_orders[MAX_VEHICLE_ORDERS];
	uint32_t engine_count;
	uint32_t engines_truncated;
	EngineRecord engines[MAX_ENGINE_RECORDS];
	uint32_t cargo_count;
	CargoRecord cargos[MAX_CARGO_RECORDS];
	uint32_t airport_count;
	uint32_t airports_truncated;
	AirportRecord airports[MAX_AIRPORT_RECORDS];
	uint32_t rail_type_count;
	uint32_t rail_types_truncated;
	RailTypeRecord rail_types[MAX_RAIL_TYPE_RECORDS];
	uint32_t road_type_count;
	uint32_t road_types_truncated;
	RoadTypeRecord road_types[MAX_ROAD_TYPE_RECORDS];
	uint32_t industry_type_count;
	uint32_t industry_types_truncated;
	IndustryTypeRecord industry_types[MAX_INDUSTRY_TYPE_RECORDS];
	uint32_t map_overview_count;
	MapOverviewRecord map_overview[MAP_OVERVIEW_CELLS];
	uint32_t refit_options_vehicle_id;
	uint32_t refit_option_count;
	RefitOptionRecord refit_options[MAX_REFIT_OPTIONS];
	uint32_t autoreplace_candidate_from_engine;
	uint32_t autoreplace_candidate_count;
	uint32_t autoreplace_candidates_truncated;
	uint16_t autoreplace_candidates[MAX_AUTOREPLACE_CANDIDATES];
	char autoreplace_candidate_source_name[MAX_ENGINE_NAME_BYTES];
	uint32_t entity_directory_total_count;
	uint32_t entity_directory_offset;
	char command_error_text[MAX_COMMAND_ERROR_BYTES];
	char command_extra_error_text[MAX_COMMAND_ERROR_BYTES];
	NewGameSettingsRecord new_game_settings;
	uint32_t native_game_mode; // GameMode: Menu=0, Normal=1, Editor=2, Bootstrap=3.
	uint32_t highscore_count;
	HighScoreRecord highscores[MAX_HIGHSCORES];
	uint8_t native_vehicle_breakdowns; // VehicleBreakdowns setting: 0=None, 1=Reduced, 2=Normal.
	uint32_t news_count;
	NewsRecord news[MAX_NEWS_ITEMS];
	int32_t native_starting_year;
	uint8_t native_snow_coverage;
	uint8_t native_desert_coverage;
	uint8_t native_water_borders;
	uint8_t native_water_border_preset;
	uint8_t native_freeform_edges;
	uint8_t native_newgame_map_x;
	uint8_t native_newgame_map_y;
	uint8_t native_economy_inflation; // economy.inflation boolean.
	uint8_t native_difficulty_disasters; // difficulty.disasters boolean.
	uint32_t native_game_option_count;
	uint32_t native_game_option_total_count;
	uint32_t native_game_options_truncated;
	struct GameOptionRecord {
		char name[MAX_GAME_OPTION_NAME_BYTES];
		char title[MAX_GAME_OPTION_TITLE_BYTES]; // Localized title with current value, matching OpenTTD's settings list.
		char help[MAX_GAME_OPTION_HELP_BYTES]; // Localized descriptor help text.
		int32_t value;
		int32_t minimum;
		int32_t maximum;
		int32_t default_value;
		int32_t newgame_value;
		int32_t step;
		uint16_t flags; // bits 0-9: editability/type/scope; bit 10 differs from default; bit 11 differs from new-game value.
		uint8_t choice_count;
		uint8_t category; // OpenTTD SettingCategory inclusion bits: Basic=1, Advanced=2, Expert=4.
		char choice_labels[MAX_GAME_OPTION_CHOICES][MAX_GAME_OPTION_CHOICE_LABEL_BYTES]; // Localized OpenTTD dropdown value labels, indexed from minimum.
	} native_game_options[MAX_GAME_OPTIONS];
	uint32_t native_game_option_string_count;
	uint32_t native_game_option_string_total_count;
	uint32_t native_game_option_strings_truncated;
	struct GameOptionStringRecord {
		char name[MAX_GAME_OPTION_NAME_BYTES];
		char title[MAX_GAME_OPTION_STRING_TITLE_BYTES]; // Native localized UI title where one exists.
		char value[MAX_GAME_OPTION_STRING_VALUE_BYTES];
		char default_value[MAX_GAME_OPTION_STRING_VALUE_BYTES];
		uint32_t max_length; // Descriptor limit in UTF-8 bytes, including the NUL byte; 0 means unbounded.
		uint16_t flags; // bit 0 editable; bit 8 client scope; bit 10 differs from default.
		uint16_t reserved;
	} native_game_option_strings[MAX_GAME_OPTION_STRINGS];
	uint32_t scenario_preview_valid;
	uint32_t scenario_preview_checkable;
	uint32_t scenario_preview_map_width;
	uint32_t scenario_preview_map_height;
	int32_t scenario_preview_starting_year;
	uint8_t scenario_preview_landscape;
	uint8_t scenario_preview_grf_compatibility;
	uint16_t scenario_preview_grf_count;
	char scenario_preview_error[MAX_COMMAND_ERROR_BYTES];
	uint32_t object_spec_count;
	uint32_t object_spec_total_count;
	uint32_t object_specs_truncated;
	ObjectSpecRecord object_specs[MAX_OBJECT_SPECS];
	uint32_t object_spec_offset;
	uint32_t object_spec_available_count;
	uint32_t newgrf_count;
	uint32_t newgrf_total_count;
	uint32_t newgrf_offset;
	uint32_t newgrf_truncated;
	uint32_t newgrf_catalog_kind; // 0 active New Game set, 1 installed NewGRFs.
	NewGRFRecord newgrfs[MAX_NEWGRF_RECORDS];
	uint32_t newgrf_parameter_count;
	uint32_t newgrf_parameter_total_count;
	uint32_t newgrf_parameter_offset;
	uint32_t newgrf_parameter_truncated;
	uint32_t newgrf_parameter_catalog_index;
	uint32_t newgrf_parameter_flags; // bit 0: Action 14 metadata controls the row count.
	NewGRFParameterRecord newgrf_parameters[MAX_NEWGRF_PARAMETERS];
	uint32_t newgrf_content_state;
	uint32_t newgrf_content_count;
	uint32_t newgrf_content_total_count;
	uint32_t newgrf_content_offset;
	uint32_t newgrf_content_truncated;
	uint32_t newgrf_content_download_total_files;
	uint32_t newgrf_content_download_completed_files;
	uint64_t newgrf_content_download_total_bytes;
	uint64_t newgrf_content_downloaded_bytes;
	NewGRFContentRecord newgrf_content[MAX_NEWGRF_CONTENT_RECORDS];
	uint32_t subsidy_count;
	uint32_t subsidy_total_count;
	uint32_t subsidies_truncated;
	SubsidyRecord subsidies[MAX_SUBSIDIES];
	char native_company_name[MAX_COMPANY_NAME_BYTES];
	char native_president_name[MAX_PRESIDENT_NAME_BYTES];
	TownDetailRecord town_detail;
	IndustryDetailRecord industry_detail;
	MultiplayerStatusRecord multiplayer;
	uint32_t multiplayer_server_state;
	uint32_t multiplayer_server_source;
	uint32_t multiplayer_server_generation;
	uint32_t multiplayer_server_count;
	uint32_t multiplayer_server_total_count;
	uint32_t multiplayer_server_offset;
	uint32_t multiplayer_servers_truncated;
	MultiplayerServerRecord multiplayer_servers[MAX_MULTIPLAYER_SERVER_RECORDS];
	uint32_t multiplayer_local_client_id; // Session-scoped ClientID; zero if not connected.
	uint32_t multiplayer_company_count;
	uint32_t multiplayer_client_count;
	uint32_t multiplayer_chat_count;
	uint32_t multiplayer_chat_next_sequence;
	uint8_t multiplayer_can_create_company;
	uint8_t multiplayer_reserved[3];
	MultiplayerCompanyRecord multiplayer_companies[MAX_MULTIPLAYER_COMPANIES];
	MultiplayerClientRecord multiplayer_clients[MAX_MULTIPLAYER_CLIENTS];
	MultiplayerChatRecord multiplayer_chat[MAX_MULTIPLAYER_CHAT_MESSAGES];
	char request_multiplayer_chat[MAX_MULTIPLAYER_CHAT_BYTES]; // UTF-8, null-terminated.
	uint8_t multiplayer_is_server; // 1 only for an active non-dedicated network server.
	uint8_t multiplayer_host_state; // 0 idle, 1 starting, 2 active, 3 failed.
	uint8_t multiplayer_host_code_state; // 0 unavailable/not applicable, 1 pending, 2 available.
	uint8_t multiplayer_host_visibility; // ServerGameType: Local=0, Public=1, InviteOnly=2.
	char multiplayer_host_invite_code[64]; // Bounded UTF-8 invite code published by OpenTTD.
	char multiplayer_host_error[128]; // UTF-8 host-start diagnostic.
	MultiplayerHostConfigRecord request_host_config;
	char request_host_password[MAX_MULTIPLAYER_HOST_PASSWORD_BYTES]; // UTF-8, cleared by OpenTTD after submission.
	uint32_t request_expected_map_generation; // Picker-origin station, map sign, waypoint, and bridge operations.
	uint32_t sign_revision; // Nonzero version of the native sign directory associated with this response.
	uint32_t sign_count;
	uint32_t sign_next_cursor; // Next ordered directory offset, or MAP_SIGN_NONE.
	uint32_t command_sign_id; // PlaceMapSign ID, or packed BuildDock quote footprint; see DOCK_QUOTE_*.
	MapSignRecord signs[MAX_MAP_SIGN_PAGE_RECORDS];
	NativeSignPresentationRecord native_sign_presentation;
	WaypointDetailRecord waypoint_detail;
	uint32_t waypoint_vehicle_total_count;
	uint32_t waypoint_vehicle_count;
	uint32_t waypoint_vehicle_offset;
	VehicleRecord waypoint_vehicles[MAX_WAYPOINT_VEHICLE_PAGE];
	uint32_t waypoint_vehicle_revision; // Opaque fence for the ordered page membership; zero without a vehicle page.
	uint32_t bridge_candidate_count;
	uint32_t bridge_candidate_reserved;
	BridgeCandidateRecord bridge_candidates[MAX_BRIDGE_CANDIDATES];
	VehicleServiceRecord vehicle_service;
};

static_assert(sizeof(TileRecord) == 56);
static_assert(offsetof(TileRecord, rail_catenary_track_bits) == 49);
static_assert(offsetof(TileRecord, catenary_flags) == 52);
static_assert(sizeof(VehicleRecord) == 104);
static_assert(sizeof(VehicleServiceRecord) == 292);
static_assert(sizeof(MultiplayerCompanyRecord) == 232);
static_assert(sizeof(MultiplayerClientRecord) == 40);
static_assert(sizeof(MultiplayerChatRecord) == 912);
static_assert(sizeof(MultiplayerHostConfigRecord) == 92);
static_assert(sizeof(SavegameRecord) == 2056);
static_assert(sizeof(HighScoreRecord) == 100);
static_assert(sizeof(NewsRecord) == 528);
static_assert(sizeof(NativeEntityRecord) == 152);
static_assert(sizeof(StationCargoRecord) == 12);
static_assert(sizeof(VehicleDetailRecord) == 664);
static_assert(sizeof(GroupRecord) == 136);
static_assert(sizeof(AutoReplaceRuleRecord) == 264);
static_assert(sizeof(VehicleOrderRecord) == 32);
static_assert(sizeof(CompanyFinanceYearRecord) == 112);
static_assert(sizeof(SubsidyRecord) == 272);
static_assert(sizeof(MapOverviewRecord) == 12);
static_assert(sizeof(EngineRecord) == 240);
static_assert(sizeof(CargoRecord) == 132);
static_assert(sizeof(AirportRecord) == 136);
static_assert(sizeof(RailTypeRecord) == 132);
static_assert(sizeof(RoadTypeRecord) == 132);
static_assert(sizeof(IndustryTypeRecord) == 132);
static_assert(sizeof(RefitOptionRecord) == 160);
static_assert(sizeof(NewGameSettingsRecord) == 32);
static_assert(sizeof(ObjectSpecRecord) == 134);
static_assert(sizeof(NewGRFRecord) == 676);
static_assert(sizeof(NewGRFParameterRecord) == 408);
static_assert(sizeof(NewGRFContentRecord) == 740);
static_assert(sizeof(SharedState::GameOptionRecord) == 5756);
static_assert(sizeof(SharedState::GameOptionStringRecord) == 488);
static_assert(sizeof(TownSuppliedCargoRecord) == 696);
static_assert(sizeof(TownCargoGoalRecord) == 76);
static_assert(sizeof(TownCompanyRatingRecord) == 132);
static_assert(sizeof(TownActionRecord) == 368);
static_assert(sizeof(TownDetailRecord) == 17040);
static_assert(sizeof(IndustryProducedCargoRecord) == 692);
static_assert(sizeof(IndustryAcceptedCargoRecord) == 72);
static_assert(sizeof(IndustryDetailRecord) == 12612);
static_assert(sizeof(MultiplayerStatusRecord) == 24);
static_assert(sizeof(MultiplayerServerRecord) == 336);
static_assert(sizeof(ScriptRecord) == 520);
static_assert(sizeof(ScriptSettingRecord) == 408);
static_assert(std::is_standard_layout_v<TileRecord>);
static_assert(std::is_standard_layout_v<VehicleRecord>);
static_assert(std::is_standard_layout_v<TownDetailRecord>);
static_assert(std::is_standard_layout_v<IndustryDetailRecord>);
static_assert(std::is_standard_layout_v<SharedState>);
static_assert(offsetof(SharedState, request_kind) % alignof(uint32_t) == 0);
static_assert(std::atomic_ref<int32_t>::is_always_lock_free);
static_assert(offsetof(SharedState, tiles) % alignof(TileRecord) == 0);
static_assert(offsetof(SharedState, vehicles) % alignof(VehicleRecord) == 0);
static_assert(offsetof(SharedState, vehicle_details) == 4298968);
static_assert(offsetof(SharedState, groups) == 15177952);
static_assert(offsetof(SharedState, engine_count) == 20592880);
static_assert(offsetof(SharedState, request_expected_map_generation) == 31573368);
static_assert(sizeof(MapSignRecord) == 148);
static_assert(offsetof(SharedState, sign_revision) == 31573372);
static_assert(offsetof(SharedState, signs) == 31573388);
static_assert(sizeof(NativeSignPresentationRecord) == 132);
static_assert(sizeof(WaypointDetailRecord) == 128);
static_assert(offsetof(SharedState, native_sign_presentation) == 31649164);
static_assert(offsetof(SharedState, waypoint_detail) == 31649296);
static_assert(offsetof(SharedState, waypoint_vehicles) == 31649436);
static_assert(offsetof(SharedState, waypoint_vehicle_revision) == 31676060);
static_assert(sizeof(BridgeCandidateRecord) == 272);
static_assert(offsetof(SharedState, bridge_candidate_count) == 31676064);
static_assert(offsetof(SharedState, bridge_candidates) == 31676072);
static_assert(offsetof(SharedState, vehicle_service) == 31679608);
static_assert(sizeof(SharedState) == 31679904);

} // namespace Ttd3dBridge

#endif // TTD3D_BRIDGE_PROTOCOL_H
