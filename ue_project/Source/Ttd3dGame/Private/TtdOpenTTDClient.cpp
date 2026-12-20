#include "TtdOpenTTDClient.h"
#include "Containers/StringConv.h"
#include "presentation_3d/NativeHeightmapOptions.hpp"
#include "presentation_3d/ScenarioPreviewDecision.hpp"

#include <atomic>
#include <cstring>

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

FText Ttd3dNativeHostInviteCodeStatusText(uint8 CodeState, const FString& InviteCode)
{
	switch (CodeState) {
		case 1: return FText::FromString(TEXT("Waiting for OpenTTD to assign an invite code…"));
		case 2: return InviteCode.IsEmpty()
			? FText::FromString(TEXT("OpenTTD reported an invite code but did not publish its value."))
			: FText::FromString(FString::Printf(TEXT("Invite code: %s"), *InviteCode));
		case 3: return FText::FromString(TEXT("OpenTTD could not obtain an invite code. Invite-only access is unavailable."));
		default: return FText::FromString(TEXT("Invite code is unavailable."));
	}
}

uint32 Ttd3dNativeCommandTargetEntityId(Ttd3dBridge::RequestKind Kind, int32 RequestX,
	uint32 RequestStationId, uint32 RequestArgument)
{
	if (Kind == Ttd3dBridge::RequestKind::ChangeServiceInterval) return RequestArgument;
	if (Kind == Ttd3dBridge::RequestKind::RenameWaypoint) return RequestStationId;
	if (Kind != Ttd3dBridge::RequestKind::DoTownAction && Kind != Ttd3dBridge::RequestKind::RenameTown &&
		Kind != Ttd3dBridge::RequestKind::ExpandTown && Kind != Ttd3dBridge::RequestKind::DeleteTown)
		return UINT32_MAX;
	return RequestX >= 0 ? static_cast<uint32>(RequestX) : UINT32_MAX;
}

static bool IsAllowedNativeGameOptionName(const FString& Name)
{
	static constexpr const TCHAR* Prefixes[] = {
		TEXT("difficulty."), TEXT("game_creation."), TEXT("construction."), TEXT("ai."),
		TEXT("script."), TEXT("pf."), TEXT("order."), TEXT("vehicle."), TEXT("economy."),
		TEXT("linkgraph."), TEXT("station."), TEXT("locale."), TEXT("company."),
	};
	for (const TCHAR* Prefix : Prefixes)
	{
		if (Name.StartsWith(Prefix, ESearchCase::CaseSensitive)) return true;
	}
	return false;
}

static bool IsNativeOpenTTDServerPresent()
{
#if PLATFORM_WINDOWS
	// OpenTTD owns this mutex for the lifetime of its bridge. Probe it without
	// creating or retaining a handle: any client handle would keep the named
	// object alive after the server exits and make this check report a false positive.
	HANDLE ServerMutex = OpenMutexA(SYNCHRONIZE, 0, Ttd3dBridge::SERVER_MUTEX_NAME);
	if (ServerMutex == nullptr) return false;
	CloseHandle(ServerMutex);
	return true;
#else
	return false;
#endif
}

bool FTtdOpenTTDClient::IsServerPresent(bool bForceProbe) const
{
#if PLATFORM_WINDOWS
	const double Now = FPlatformTime::Seconds();
	if (!bForceProbe && LastServerPresenceCheckSeconds >= 0.0 &&
		Now - LastServerPresenceCheckSeconds < 0.15)
	{
		return bServerPresenceCached;
	}
	LastServerPresenceCheckSeconds = Now;
	bServerPresenceCached = IsNativeOpenTTDServerPresent();
	return bServerPresenceCached;
#else
	return false;
#endif
}

static bool IsAllowedNativeStringGameOptionName(const FString& Name)
{
	/* Keep this first string slice intentionally narrow: other native strings
	 * include passwords, keys, invite tokens and server addresses. */
	return Name == TEXT("network.client_name");
}

FTtdOpenTTDClient::~FTtdOpenTTDClient()
{
	Disconnect();
}

bool FTtdOpenTTDClient::Connect()
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState != nullptr && IsConnected())
	{
		return true;
	}
	if (SharedState != nullptr) Disconnect();
	if (!IsServerPresent(true)) return false;

	HANDLE Handle = OpenFileMappingA(FILE_MAP_ALL_ACCESS, 0, Ttd3dBridge::SHARED_MEMORY_NAME);
	if (Handle == nullptr)
	{
		return false;
	}

	void* View = MapViewOfFile(Handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Ttd3dBridge::SharedState));
	if (View == nullptr)
	{
		CloseHandle(Handle);
		return false;
	}

	Ttd3dBridge::SharedState* Candidate = static_cast<Ttd3dBridge::SharedState*>(View);
	if (Candidate->magic != Ttd3dBridge::MAGIC || Candidate->version != Ttd3dBridge::VERSION)
	{
		UnmapViewOfFile(View);
		CloseHandle(Handle);
		return false;
	}

	MappingHandle = Handle;
	SharedState = Candidate;
	RequestMutexHandle = CreateMutexA(nullptr, 0, Ttd3dBridge::REQUEST_MUTEX_NAME);
	if (RequestMutexHandle == nullptr)
	{
		UnmapViewOfFile(View);
		CloseHandle(Handle);
		SharedState = nullptr;
		MappingHandle = nullptr;
		return false;
	}
	const int32 LastRequest = std::atomic_ref<int32>(SharedState->request_sequence).load(std::memory_order_acquire);
	const int32 LastResponse = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	NextSequence = FMath::Max(LastRequest, LastResponse) + 1;
	if (NextSequence <= 0) NextSequence = 1;
	OutstandingSequence = 0;
	OutstandingKind = Ttd3dBridge::RequestKind::None;
	TimedOutFastForwardCommand.Reset();
	ConnectedServerEpoch = Candidate->server_epoch;
	if (ConnectedServerEpoch == 0) { Disconnect(); return false; }
	return true;
#endif
}

void FTtdOpenTTDClient::Disconnect()
{
#if PLATFORM_WINDOWS
	ReleaseRequestMutex();
	if (SharedState != nullptr)
	{
		UnmapViewOfFile(SharedState);
		SharedState = nullptr;
	}
	if (MappingHandle != nullptr)
	{
		CloseHandle(static_cast<HANDLE>(MappingHandle));
		MappingHandle = nullptr;
	}
	if (RequestMutexHandle != nullptr)
	{
		CloseHandle(static_cast<HANDLE>(RequestMutexHandle));
		RequestMutexHandle = nullptr;
	}
#endif
	OutstandingSequence = 0;
	OutstandingKind = Ttd3dBridge::RequestKind::None;
	TimedOutFastForwardCommand.Reset();
	OutstandingVehicleService = {};
	ConnectedServerEpoch = 0;
	OutstandingSinceSeconds = 0.0;
	LastServerPresenceCheckSeconds = -1.0;
	bServerPresenceCached = false;
}

bool FTtdOpenTTDClient::IsConnected() const
{
	return SharedState != nullptr && IsServerPresent(false) &&
		SharedState->magic == Ttd3dBridge::MAGIC &&
		SharedState->version == Ttd3dBridge::VERSION && ConnectedServerEpoch != 0 &&
		SharedState->server_epoch == ConnectedServerEpoch;
}

bool FTtdOpenTTDClient::IsServerEpochPresent(uint32 ServerEpoch) const
{
#if !PLATFORM_WINDOWS
	return false;
#else
	return ServerEpoch != 0 && SharedState != nullptr && IsServerPresent(false) &&
		SharedState->magic == Ttd3dBridge::MAGIC && SharedState->version == Ttd3dBridge::VERSION &&
		SharedState->server_epoch == ServerEpoch;
#endif
}

bool FTtdOpenTTDClient::TryConsumeConfirmedQuitResultAfterServerExit(bool& bOutSucceeded)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 ||
		OutstandingKind != Ttd3dBridge::RequestKind::ConfirmedQuit || IsServerPresent(true) ||
		SharedState->magic != Ttd3dBridge::MAGIC || SharedState->version != Ttd3dBridge::VERSION ||
		ConnectedServerEpoch == 0 || SharedState->server_epoch != ConnectedServerEpoch ||
		SharedState->request_kind != static_cast<uint32>(Ttd3dBridge::RequestKind::ConfirmedQuit) ||
		std::atomic_ref<int32>(SharedState->request_sequence).load(std::memory_order_acquire) != OutstandingSequence)
	{
		return false;
	}
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence ||
		SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::CommandComplete))
	{
		return false;
	}
	bOutSucceeded = SharedState->command_result != 0;
	if (std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire) != ResponseSequence)
	{
		return false;
	}
	OutstandingSequence = 0;
	OutstandingKind = Ttd3dBridge::RequestKind::None;
	OutstandingSinceSeconds = 0.0;
	ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::AcquireRequestMutex()
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (RequestMutexHandle == nullptr || bOwnsRequestMutex) return false;
	const DWORD WaitResult = WaitForSingleObject(static_cast<HANDLE>(RequestMutexHandle), 0);
	if (WaitResult != WAIT_OBJECT_0 && WaitResult != WAIT_ABANDONED) return false;
	bOwnsRequestMutex = true;

	const int32 RequestSequence = std::atomic_ref<int32>(SharedState->request_sequence).load(std::memory_order_acquire);
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (RequestSequence != 0 && RequestSequence != ResponseSequence)
	{
		// A previous client died in flight. Let OpenTTD finish that request before reusing the slot.
		ReleaseRequestMutex();
		return false;
	}
	return true;
#endif
}

void FTtdOpenTTDClient::ReleaseRequestMutex()
{
#if PLATFORM_WINDOWS
	if (bOwnsRequestMutex && RequestMutexHandle != nullptr)
	{
		ReleaseMutex(static_cast<HANDLE>(RequestMutexHandle));
		bOwnsRequestMutex = false;
	}
#endif
}

int32 FTtdOpenTTDClient::AllocateSequence()
{
	int32 Sequence = NextSequence++;
	if (Sequence <= 0)
	{
		NextSequence = 2;
		Sequence = 1;
	}
	return Sequence;
}

bool FTtdOpenTTDClient::RequestRegion(int32 X, int32 Y, uint32 Width, uint32 Height, uint32 TownCatchmentId)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || X < 0 || Y < 0 ||
		Width == 0 || Height == 0 || Width > Ttd3dBridge::MAX_REGION_SIDE ||
		Height > Ttd3dBridge::MAX_REGION_SIDE ||
		static_cast<uint64>(Width) * Height > Ttd3dBridge::MAX_REGION_TILES)
	{
		return false;
	}
	if (!AcquireRequestMutex()) return false;

	const int32 Sequence = AllocateSequence();

	SharedState->request_x = X;
	SharedState->request_y = Y;
	SharedState->request_width = Width;
	SharedState->request_height = Height;
	SharedState->request_argument = TownCatchmentId <= UINT16_MAX
		? Ttd3dBridge::REQUEST_FLAG_TOWN_CATCHMENT | TownCatchmentId : 0;
	OutstandingTownCatchmentId = TownCatchmentId;
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::RegionSnapshot);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::RegionSnapshot;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestFleetSnapshot()
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::FleetSnapshot);
	OutstandingTownCatchmentId = UINT32_MAX;
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::FleetSnapshot;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestMapOverview(uint32 AuthorityTownId)
{
	if (AuthorityTownId != UINT32_MAX && AuthorityTownId > UINT16_MAX) return false;
	const uint32 Argument = AuthorityTownId == UINT32_MAX ? 0u :
		(Ttd3dBridge::REQUEST_FLAG_TOWN_AUTHORITY_OVERVIEW | AuthorityTownId);
	return RequestSimpleCommand(Ttd3dBridge::RequestKind::MapOverview, Argument);
}

bool FTtdOpenTTDClient::RequestRuntimeState()
{
	return RequestSimpleCommand(Ttd3dBridge::RequestKind::QueryRuntimeState);
}

bool FTtdOpenTTDClient::RequestPause(bool bPause)
{
	return RequestSimpleCommand(Ttd3dBridge::RequestKind::SetPaused, bPause ? 1u : 0u);
}

bool FTtdOpenTTDClient::RequestFastForward(bool bEnable)
{
    return RequestSimpleCommand(Ttd3dBridge::RequestKind::SetFastForward, bEnable ? 1u : 0u);
}

bool FTtdOpenTTDClient::RequestQuickSave()
{
    return RequestSimpleCommand(Ttd3dBridge::RequestKind::QuickSave);
}

bool FTtdOpenTTDClient::RequestQuickLoad()
{
    return RequestSimpleCommand(Ttd3dBridge::RequestKind::QuickLoad);
}

bool FTtdOpenTTDClient::RequestConfirmedQuit()
{
	return RequestSimpleCommand(Ttd3dBridge::RequestKind::ConfirmedQuit);
}

bool FTtdOpenTTDClient::RequestStartScenarioEditor(const FTtdOpenTTDScenarioEditorOptions& Options)
{
	if (Options.MapX < 6 || Options.MapX > 12 || Options.MapY < 6 || Options.MapY > 12 ||
		Options.Landscape > 3 || Options.LandGenerator > 1 || Options.Smoothness > 3 || Options.Variety > 5 ||
		Options.StartingYear < 0 || Options.StartingYear > 5000000) return false;
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = Options.MapX;
	SharedState->request_y = Options.MapY;
	SharedState->request_width = Options.FlatHeight;
	SharedState->request_height = 0;
	SharedState->request_argument = Options.bRandomTerrain ? 1u : 0u;
	SharedState->new_game_settings = {};
	SharedState->new_game_settings.landscape = Options.Landscape;
	SharedState->new_game_settings.land_generator = Options.LandGenerator;
	SharedState->new_game_settings.tgen_smoothness = Options.Smoothness;
	SharedState->new_game_settings.variety = Options.Variety;
	SharedState->new_game_settings.starting_year = Options.StartingYear;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::StartScenarioEditor);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::StartScenarioEditor;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestReturnToMenu()
{
	return RequestSimpleCommand(Ttd3dBridge::RequestKind::ReturnToMenu);
}

bool FTtdOpenTTDClient::RequestConnectMultiplayer(const FString& Address, const FString& ClientName, const FString& Password, bool bJoinAsSpectator)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || Address.IsEmpty() || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 AddressUtf8(*Address);
	FTCHARToUTF8 ClientNameUtf8(*ClientName);
	FTCHARToUTF8 PasswordUtf8(*Password);
	const int32 AddressBytes = AddressUtf8.Length();
	const int32 ClientNameBytes = ClientNameUtf8.Length();
	const int32 PasswordBytes = PasswordUtf8.Length();
	if (AddressBytes <= 0 || AddressBytes >= static_cast<int32>(sizeof(SharedState->request_filename)) ||
		ClientNameBytes <= 0 || ClientNameBytes >= static_cast<int32>(sizeof(SharedState->request_network_client_name)) ||
		PasswordBytes >= static_cast<int32>(sizeof(SharedState->request_game_option_name))) {
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = bJoinAsSpectator ? 1u : 0u;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	FMemory::Memcpy(SharedState->request_filename, AddressUtf8.Get(), AddressBytes);
	FMemory::Memzero(SharedState->request_game_option_name, sizeof(SharedState->request_game_option_name));
	if (PasswordBytes > 0) FMemory::Memcpy(SharedState->request_game_option_name, PasswordUtf8.Get(), PasswordBytes);
	FMemory::Memzero(SharedState->request_network_client_name, sizeof(SharedState->request_network_client_name));
	FMemory::Memcpy(SharedState->request_network_client_name, ClientNameUtf8.Get(), ClientNameBytes);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::ConnectMultiplayer);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::ConnectMultiplayer;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestDisconnectMultiplayer()
{
	return RequestSimpleCommand(Ttd3dBridge::RequestKind::DisconnectMultiplayer);
}

bool FTtdOpenTTDClient::RequestMoveMultiplayerCompany(uint8 CompanyId)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = CompanyId;
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::MoveMultiplayerCompany);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::MoveMultiplayerCompany;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestCreateMultiplayerCompany()
{
	return RequestSimpleCommand(Ttd3dBridge::RequestKind::CreateMultiplayerCompany);
}

bool FTtdOpenTTDClient::RequestSendMultiplayerChat(uint32 DestinationType, uint32 DestinationId, const FString& Message)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || Message.IsEmpty() || DestinationType > 2 || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 MessageUtf8(*Message);
	const int32 MessageBytes = MessageUtf8.Length();
	if (MessageBytes <= 0 || MessageBytes >= static_cast<int32>(sizeof(SharedState->request_multiplayer_chat)))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = DestinationId;
	SharedState->request_height = 0;
	SharedState->request_argument = DestinationType;
	FMemory::Memzero(SharedState->request_multiplayer_chat, sizeof(SharedState->request_multiplayer_chat));
	FMemory::Memcpy(SharedState->request_multiplayer_chat, MessageUtf8.Get(), MessageBytes);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::SendMultiplayerChat);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::SendMultiplayerChat;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestMultiplayerPassword(const FString& Password)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || Password.IsEmpty() || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 PasswordUtf8(*Password);
	const int32 PasswordBytes = PasswordUtf8.Length();
	if (PasswordBytes <= 0 || PasswordBytes >= static_cast<int32>(sizeof(SharedState->request_game_option_name)))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_game_option_name, sizeof(SharedState->request_game_option_name));
	FMemory::Memcpy(SharedState->request_game_option_name, PasswordUtf8.Get(), PasswordBytes);
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::SubmitMultiplayerPassword);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::SubmitMultiplayerPassword;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestSetVehicleBreakdowns(uint8 Value)
{
	if (Value > 2) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SetGameOption, Value, 0, 1);
}

bool FTtdOpenTTDClient::RequestSetEconomyInflation(bool bEnabled)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SetGameOption, bEnabled ? 1 : 0, 0, 2);
}

bool FTtdOpenTTDClient::RequestSetDisastersEnabled(bool bEnabled)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SetGameOption, bEnabled ? 1 : 0, 0, 3);
}

bool FTtdOpenTTDClient::RequestSetNativeGameOption(const FString& Name, int32 Value)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !IsAllowedNativeGameOptionName(Name)) return false;
	FTCHARToUTF8 Utf8Name(*Name);
	const int32 NameLength = Utf8Name.Length();
	if (NameLength <= 0 || NameLength >= static_cast<int32>(Ttd3dBridge::MAX_GAME_OPTION_NAME_BYTES)) return false;
	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = Value;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 4;
	FMemory::Memzero(SharedState->request_game_option_name, sizeof(SharedState->request_game_option_name));
	FMemory::Memcpy(SharedState->request_game_option_name, Utf8Name.Get(), NameLength);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::SetNativeGameOption);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::SetNativeGameOption;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestSetNativeStringGameOption(const FString& Name, const FString& Value, bool bResetToDefault)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !IsAllowedNativeStringGameOptionName(Name)) return false;
	FTCHARToUTF8 Utf8Name(*Name);
	const int32 NameLength = Utf8Name.Length();
	if (NameLength <= 0 || NameLength >= static_cast<int32>(sizeof(SharedState->request_game_option_name))) return false;

	const Ttd3dBridge::SharedState::GameOptionStringRecord* Descriptor = nullptr;
	for (uint32 Index = 0; Index < SharedState->native_game_option_string_count && Index < Ttd3dBridge::MAX_GAME_OPTION_STRINGS; ++Index)
	{
		if (std::strcmp(SharedState->native_game_option_strings[Index].name, "network.client_name") == 0)
		{
			Descriptor = &SharedState->native_game_option_strings[Index];
			break;
		}
	}
	if (Descriptor == nullptr || (Descriptor->flags & (1u << 0)) == 0 || Descriptor->max_length == 0 ||
		Descriptor->max_length > sizeof(SharedState->request_network_client_name)) return false;

	int32 ValueLength = 0;
	if (bResetToDefault)
	{
		if ((SharedState->native_game_mode & Ttd3dBridge::NATIVE_NETWORKING_FLAG) != 0) return false;
	}
	else
	{
		FTCHARToUTF8 Utf8Value(*Value);
		ValueLength = Utf8Value.Length();
		if (ValueLength <= 0 || ValueLength >= static_cast<int32>(sizeof(SharedState->request_network_client_name)) ||
			ValueLength >= static_cast<int32>(Descriptor->max_length) ||
			std::memchr(Utf8Value.Get(), 0, ValueLength) != nullptr) return false;
	}

	FTCHARToUTF8 Utf8Value(*Value);
	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = bResetToDefault ? 1 : 0;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 5;
	FMemory::Memzero(SharedState->request_game_option_name, sizeof(SharedState->request_game_option_name));
	FMemory::Memcpy(SharedState->request_game_option_name, Utf8Name.Get(), NameLength);
	FMemory::Memzero(SharedState->request_network_client_name, sizeof(SharedState->request_network_client_name));
	if (!bResetToDefault && ValueLength > 0)
		FMemory::Memcpy(SharedState->request_network_client_name, Utf8Value.Get(), ValueLength);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::SetNativeGameOption);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::SetNativeGameOption;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestStartNewGame(const FTtdOpenTTDNewGameOptions& Options)
{
	if (Options.MapX < 6 || Options.MapX > 12 || Options.MapY < 6 || Options.MapY > 12 || Options.Landscape > 3 ||
		Options.LandGenerator > 1 || Options.Smoothness > 3 || Options.Variety > 3 || Options.NumberTowns > 4 ||
		Options.IndustryDensity > 6 || Options.AverageHeight > 3 || Options.AmountOfRivers > 3 || Options.TerrainType > 5 ||
		Options.SeaLakes > 4 || Options.StartingYear < 0 || Options.StartingYear > 5000000 ||
		Options.SnowCoverage > 100 || Options.DesertCoverage > 100 || Options.WaterBorders > 31 ||
		Options.WaterBorderPreset > 2 || Options.FreeformEdges > 1 ||
		Options.CustomTownNumber < 1 || Options.CustomTownNumber > 5000 ||
		Options.CustomIndustryNumber < 1 || Options.CustomIndustryNumber > 64000 || Options.CustomTerrainType < 1 ||
		Options.CustomSeaLevel < 1 || Options.CustomSeaLevel > 90) return false;
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = Options.MapX;
	SharedState->request_y = Options.MapY;
	SharedState->new_game_settings = Ttd3dBridge::NewGameSettingsRecord{
		Options.CustomTownNumber, Options.CustomIndustryNumber, Options.LandGenerator, Options.Smoothness, Options.Variety,
		Options.Landscape, Options.NumberTowns, Options.IndustryDensity, Options.AverageHeight, Options.AmountOfRivers,
		Options.TerrainType, Options.SeaLakes, Options.CustomTerrainType, Options.CustomSeaLevel, Options.GenerationSeed,
		Options.StartingYear, Options.SnowCoverage, Options.DesertCoverage, Options.WaterBorders,
		Options.WaterBorderPreset, Options.FreeformEdges};
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::StartNewGame);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::StartNewGame;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestStartHostedNewGame(const FTtdOpenTTDNewGameOptions& Options,
	const Ttd3dBridge::MultiplayerHostConfigRecord& HostConfig, const FString& Password)
{
	if (Options.MapX < 6 || Options.MapX > 12 || Options.MapY < 6 || Options.MapY > 12 || Options.Landscape > 3 ||
		Options.LandGenerator > 1 || Options.Smoothness > 3 || Options.Variety > 3 || Options.NumberTowns > 4 ||
		Options.IndustryDensity > 6 || Options.AverageHeight > 3 || Options.AmountOfRivers > 3 || Options.TerrainType > 5 ||
		Options.SeaLakes > 4 || Options.StartingYear < 0 || Options.StartingYear > 5000000 ||
		Options.SnowCoverage > 100 || Options.DesertCoverage > 100 || Options.WaterBorders > 31 ||
		Options.WaterBorderPreset > 2 || Options.FreeformEdges > 1 ||
		Options.CustomTownNumber < 1 || Options.CustomTownNumber > 5000 ||
		Options.CustomIndustryNumber < 1 || Options.CustomIndustryNumber > 64000 || Options.CustomTerrainType < 1 ||
		Options.CustomSeaLevel < 1 || Options.CustomSeaLevel > 90 || HostConfig.visibility > 2 ||
		HostConfig.max_clients < 2 || HostConfig.max_clients > 255 ||
		HostConfig.max_companies < 1 || HostConfig.max_companies > 15 ||
		std::memchr(HostConfig.server_name, '\0', sizeof(HostConfig.server_name)) == nullptr) return false;
	const size_t NameBytes = std::strlen(HostConfig.server_name);
	if (NameBytes == 0) return false;
	for (const TCHAR Character : Password)
	{
		const bool bAlphanumeric = (Character >= TEXT('A') && Character <= TEXT('Z')) ||
			(Character >= TEXT('a') && Character <= TEXT('z')) ||
			(Character >= TEXT('0') && Character <= TEXT('9'));
		if (!bAlphanumeric) return false;
	}
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 PasswordUtf8(*Password);
	const int32 PasswordBytes = PasswordUtf8.Length();
	if (PasswordBytes < 0 || PasswordBytes >= static_cast<int32>(sizeof(SharedState->request_host_password)))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = Options.MapX;
	SharedState->request_y = Options.MapY;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	SharedState->new_game_settings = Ttd3dBridge::NewGameSettingsRecord{
		Options.CustomTownNumber, Options.CustomIndustryNumber, Options.LandGenerator, Options.Smoothness, Options.Variety,
		Options.Landscape, Options.NumberTowns, Options.IndustryDensity, Options.AverageHeight, Options.AmountOfRivers,
		Options.TerrainType, Options.SeaLakes, Options.CustomTerrainType, Options.CustomSeaLevel, Options.GenerationSeed,
		Options.StartingYear, Options.SnowCoverage, Options.DesertCoverage, Options.WaterBorders,
		Options.WaterBorderPreset, Options.FreeformEdges};
	SharedState->request_host_config = HostConfig;
	FMemory::Memzero(SharedState->request_host_password, sizeof(SharedState->request_host_password));
	if (PasswordBytes > 0) FMemory::Memcpy(SharedState->request_host_password, PasswordUtf8.Get(), PasswordBytes);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::StartHostedNewGame);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::StartHostedNewGame;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestStopHostedGame()
{
	return RequestSimpleCommand(Ttd3dBridge::RequestKind::StopHostedGame);
}

bool FTtdOpenTTDClient::RequestSavegameList(uint8 FileType, uint32 Offset)
{
	if (FileType > 2 || Offset > static_cast<uint32>(MAX_int32)) return false;
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = static_cast<int32>(Offset);
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = FileType;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::ListSavegames);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::ListSavegames;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestScenarioPreview(const FString& FilePath)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || FilePath.IsEmpty() || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8(*FilePath);
	const int32 ByteCount = Utf8.Length();
	if (ByteCount <= 0 || ByteCount >= static_cast<int32>(Ttd3dBridge::MAX_SAVEGAME_NAME_BYTES)) {
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 1;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	FMemory::Memcpy(SharedState->request_filename, Utf8.Get(), ByteCount);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::PreviewScenario);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::PreviewScenario;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestBrowseFileDirectory(uint8 FileType, const FString& DirectoryEntryName)
{
	if (FileType > 2) return false;
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8(*DirectoryEntryName);
	const int32 ByteCount = Utf8.Length();
	if (ByteCount <= 0 || ByteCount >= static_cast<int32>(sizeof(SharedState->request_filename)))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_argument = FileType;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	FMemory::Memcpy(SharedState->request_filename, Utf8.Get(), ByteCount);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::BrowseFileDirectory);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::BrowseFileDirectory;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestNamedSavegame(const FString& Name, bool bLoad, bool bConfirmOverwrite, uint8 FileType, bool bEditScenario, const FString& Directory, int32 HeightmapSizeXBits, int32 HeightmapSizeYBits, int32 HeightmapPeak, int32 HeightmapRotation)
{
	if (FileType > 2 || (bEditScenario && (!bLoad || FileType != 1))) return false;
	if (bLoad && FileType == 2 && !ttd3d::presentation::IsValidNativeHeightmapOptions(HeightmapSizeXBits, HeightmapSizeYBits, HeightmapPeak, HeightmapRotation)) return false;
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8(*Name);
	const int32 ByteCount = Utf8.Length();
	if (ByteCount <= 0 || ByteCount >= static_cast<int32>(Ttd3dBridge::MAX_SAVEGAME_NAME_BYTES))
	{
		ReleaseRequestMutex();
		return false;
	}
	FTCHARToUTF8 DirectoryUtf8(*Directory);
	const int32 DirectoryBytes = DirectoryUtf8.Length();
	if ((bLoad || (!bLoad && FileType == 2)) && (DirectoryBytes <= 0 || DirectoryBytes >= static_cast<int32>(sizeof(SharedState->request_file_directory))))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = bLoad && FileType == 2 ? HeightmapSizeXBits : 0;
	SharedState->request_y = bLoad && FileType == 2 ? HeightmapSizeYBits : 0;
	SharedState->request_width = bLoad && FileType == 2 ? HeightmapPeak : 0;
	SharedState->request_height = bLoad && FileType == 2 ? HeightmapRotation : 0;
	SharedState->request_argument = bLoad
		? (bEditScenario ? 0x101u : FileType)
		: (FileType == 2 ? (bConfirmOverwrite ? 0x201u : 0x200u)
			: FileType == 1 ? (bConfirmOverwrite ? 0x101u : 0x100u) : (bConfirmOverwrite ? 1u : 0u));
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	FMemory::Memcpy(SharedState->request_filename, Utf8.Get(), ByteCount);
	FMemory::Memzero(SharedState->request_file_directory, sizeof(SharedState->request_file_directory));
	if (DirectoryBytes > 0)
		FMemory::Memcpy(SharedState->request_file_directory, DirectoryUtf8.Get(), DirectoryBytes);
	const Ttd3dBridge::RequestKind Kind = bLoad
		? Ttd3dBridge::RequestKind::LoadNamed
		: Ttd3dBridge::RequestKind::SaveNamed;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestFileLoadCheck(uint8 FileType, const FString& Name, const FString& Directory)
{
	if (FileType > 1 || Name.IsEmpty() || Directory.IsEmpty()) return false;
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 NameUtf8(*Name);
	FTCHARToUTF8 DirectoryUtf8(*Directory);
	const int32 NameBytes = NameUtf8.Length();
	const int32 DirectoryBytes = DirectoryUtf8.Length();
	if (NameBytes <= 0 || NameBytes >= static_cast<int32>(sizeof(SharedState->request_filename)) ||
		DirectoryBytes <= 0 || DirectoryBytes >= static_cast<int32>(sizeof(SharedState->request_file_directory)))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = FileType;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	FMemory::Memcpy(SharedState->request_filename, NameUtf8.Get(), NameBytes);
	FMemory::Memzero(SharedState->request_file_directory, sizeof(SharedState->request_file_directory));
	FMemory::Memcpy(SharedState->request_file_directory, DirectoryUtf8.Get(), DirectoryBytes);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::CheckNamedLoad);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::CheckNamedLoad;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestSimpleCommand(Ttd3dBridge::RequestKind Kind, uint32 Argument)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = Argument;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestCoordinateCommand(Ttd3dBridge::RequestKind Kind, int32 X, int32 Y, uint32 Argument,
	uint32 ExpectedMapGeneration)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || X < 0 || Y < 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = X;
	SharedState->request_y = Y;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = Argument;
	SharedState->request_expected_map_generation = ExpectedMapGeneration;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestFoundTown(int32 X, int32 Y)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::FoundTown, X, Y, 0);
}

bool FTtdOpenTTDClient::RequestBuildEditorIndustry(int32 X, int32 Y, uint8 IndustryType, uint8 Layout)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildEditorIndustry, X, Y,
		static_cast<uint32>(IndustryType) | (static_cast<uint32>(Layout) << 8));
}

bool FTtdOpenTTDClient::RequestBuildEditorObject(int32 X, int32 Y, uint16 ObjectType, uint8 View)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildEditorObject, X, Y,
		static_cast<uint32>(ObjectType) | (static_cast<uint32>(View) << 16));
}

bool FTtdOpenTTDClient::RequestBuildRailDepot(int32 X, int32 Y, uint8 Direction, uint8 RailType, bool bQuoteOnly)
{
	if (Direction >= 4 || RailType >= Ttd3dBridge::MAX_RAIL_TYPE_RECORDS) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildRailDepot, X, Y, Direction | (static_cast<uint32>(RailType) << 8) | (bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u));
}

bool FTtdOpenTTDClient::RequestBuildTunnel(int32 X, int32 Y, bool bRoad, uint8 TransportTypeId, bool bQuoteOnly)
{
	if (TransportTypeId >= Ttd3dBridge::MAX_RAIL_TYPE_RECORDS) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildTunnel, X, Y, (bRoad ? 1u : 0u) | (static_cast<uint32>(TransportTypeId) << 8) | (bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u));
}

bool FTtdOpenTTDClient::RequestBuildBridge(int32 StartX, int32 StartY, int32 EndX, int32 EndY, bool bRoad, uint8 BridgeType, uint8 TransportTypeId, bool bQuoteOnly, uint32 ExpectedMapGeneration)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 || BridgeType >= Ttd3dBridge::MAX_BRIDGE_CANDIDATES || TransportTypeId >= (bRoad ? Ttd3dBridge::MAX_ROAD_TYPE_RECORDS : Ttd3dBridge::MAX_RAIL_TYPE_RECORDS) || ExpectedMapGeneration == 0)
		return false;
	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = (static_cast<uint32>(TransportTypeId) << 8) | (static_cast<uint32>(BridgeType) << 1) | (bRoad ? 1u : 0u) | (bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	SharedState->request_expected_map_generation = ExpectedMapGeneration;
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::BuildBridge);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::BuildBridge;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestBridgeCandidates(int32 StartX, int32 StartY, int32 EndX, int32 EndY,
	bool bRoad, uint8 TransportTypeId, uint32 ExpectedMapGeneration)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 ||
		ExpectedMapGeneration == 0 || TransportTypeId >= (bRoad ? Ttd3dBridge::MAX_ROAD_TYPE_RECORDS : Ttd3dBridge::MAX_RAIL_TYPE_RECORDS)) return false;
	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = (static_cast<uint32>(TransportTypeId) << 8) | (bRoad ? 1u : 0u);
	SharedState->request_expected_map_generation = ExpectedMapGeneration;
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::QueryBridgeCandidates);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::QueryBridgeCandidates;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestBridgeSpec(uint8 BridgeType, bool bRoad)
{
	if (BridgeType >= 16) return false;
	return RequestSimpleCommand(Ttd3dBridge::RequestKind::QueryBridgeSpec,
		static_cast<uint32>(BridgeType) | (bRoad ? 0x100u : 0u));
}

bool FTtdOpenTTDClient::RequestBuyTrain(int32 DepotX, int32 DepotY, uint32 EngineId)
{
	if (EngineId > UINT16_MAX && EngineId != UINT32_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuyTrain, DepotX, DepotY, EngineId);
}

bool FTtdOpenTTDClient::RequestMoveRailVehicle(uint32 SourceId, uint32 DestinationId, bool bMoveChain, bool bDetach)
{
	if (SourceId > UINT16_MAX || DestinationId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::MoveRailVehicle,
		static_cast<int32>(SourceId), static_cast<int32>(DestinationId), (bMoveChain ? 1u : 0u) | (bDetach ? 2u : 0u));
}

bool FTtdOpenTTDClient::RequestSellTrainVehicle(uint32 VehicleId, bool bSellChain)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SellTrainVehicle,
		static_cast<int32>(VehicleId), 0, bSellChain ? Ttd3dBridge::SELL_TRAIN_CHAIN : 0u);
}

bool FTtdOpenTTDClient::RequestCloneVehicle(uint32 VehicleId, bool bShareOrders)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::CloneVehicle,
		static_cast<int32>(VehicleId), 0, bShareOrders ? Ttd3dBridge::CLONE_VEHICLE_SHARE_ORDERS : 0u);
}

bool FTtdOpenTTDClient::RequestCloneVehicleToDepot(uint32 VehicleId, int32 DepotX, int32 DepotY, bool bShareOrders)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || VehicleId > UINT16_MAX || DepotX < 0 || DepotY < 0 || !AcquireRequestMutex()) return false;
	const uint32 Flags = (bShareOrders ? Ttd3dBridge::CLONE_VEHICLE_SHARE_ORDERS : 0u) |
		Ttd3dBridge::CLONE_VEHICLE_USE_EXPLICIT_TILE;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = static_cast<int32>(VehicleId);
	SharedState->request_y = 0;
	SharedState->request_width = static_cast<uint32>(DepotX);
	SharedState->request_height = static_cast<uint32>(DepotY);
	SharedState->request_argument = Flags;
	SharedState->request_expected_map_generation = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::CloneVehicle);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::CloneVehicle;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestBuildRoadDepot(int32 X, int32 Y, uint8 Direction, uint8 RoadType, bool bQuoteOnly)
{
	if (Direction >= 4 || RoadType >= Ttd3dBridge::MAX_ROAD_TYPE_RECORDS) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildRoadDepot, X, Y, Direction | (static_cast<uint32>(RoadType) << 8) | (bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u));
}

bool FTtdOpenTTDClient::RequestBuyRoadVehicle(int32 DepotX, int32 DepotY, uint32 EngineId)
{
	if (EngineId > UINT16_MAX && EngineId != UINT32_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuyRoadVehicle, DepotX, DepotY, EngineId);
}

bool FTtdOpenTTDClient::RequestBuildDock(int32 X, int32 Y, bool bQuoteOnly)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildDock, X, Y, bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
}

bool FTtdOpenTTDClient::RequestBuildShipDepot(int32 X, int32 Y, uint8 Axis, bool bQuoteOnly)
{
	if (Axis >= 2) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildShipDepot, X, Y, Axis | (bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u));
}

bool FTtdOpenTTDClient::RequestBuyShip(int32 DepotX, int32 DepotY, uint32 EngineId)
{
	if (EngineId > UINT16_MAX && EngineId != UINT32_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuyShip, DepotX, DepotY, EngineId);
}

bool FTtdOpenTTDClient::RequestBuildAirport(int32 X, int32 Y, uint8 AirportType, uint8 Layout, bool bQuoteOnly)
{
	const uint32 PackedAirport = static_cast<uint32>(AirportType) | (static_cast<uint32>(Layout) << 8) | (bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildAirport, X, Y, PackedAirport);
}

bool FTtdOpenTTDClient::RequestBuyAircraft(int32 AirportX, int32 AirportY, uint32 EngineId)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuyAircraft, AirportX, AirportY, EngineId);
}

bool FTtdOpenTTDClient::RequestSellAircraft(uint32 VehicleId)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SellAircraft,
		VehicleId <= INT32_MAX ? static_cast<int32>(VehicleId) : -1, 0, 0);
}

bool FTtdOpenTTDClient::RequestBuildRoadStop(int32 X, int32 Y, bool bTruckStop, uint8 Direction, uint8 RoadType, bool bQuoteOnly, bool bDriveThrough)
{
	if (Direction >= 4 || RoadType >= Ttd3dBridge::MAX_ROAD_TYPE_RECORDS) return false;
	const uint32 Packed = (static_cast<uint32>(RoadType) << 8) | (static_cast<uint32>(Direction) << 1) |
		(bTruckStop ? 1u : 0u) | (bDriveThrough ? (1u << 3) : 0u) | (bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildRoadStop, X, Y, Packed);
}

bool FTtdOpenTTDClient::RequestSellRoadVehicle(uint32 VehicleId)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SellRoadVehicle,
		static_cast<int32>(VehicleId), 0, 0);
}

bool FTtdOpenTTDClient::RequestSellShip(uint32 VehicleId)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SellShip,
		static_cast<int32>(VehicleId), 0, 0);
}

bool FTtdOpenTTDClient::RequestRefitVehicle(uint32 VehicleId, uint8 CargoType, uint8 Subtype)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::RefitVehicle,
		static_cast<int32>(VehicleId), static_cast<int32>(CargoType), Subtype);
}

bool FTtdOpenTTDClient::RequestRefitOptions(uint32 VehicleId)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ListRefitOptions,
		static_cast<int32>(VehicleId), 0, 0);
}

bool FTtdOpenTTDClient::RequestAutoReplaceCandidates(uint16 FromEngineId)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ListAutoReplaceCandidates,
		static_cast<int32>(FromEngineId), 0, 0);
}

bool FTtdOpenTTDClient::RequestReplaceVehicle(uint32 VehicleId, bool bQuoteOnly)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ReplaceVehicle,
		static_cast<int32>(VehicleId), 0, bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0);
}

bool FTtdOpenTTDClient::RequestReplaceDepotVehicles(uint32 VehicleId, bool bQuoteOnly)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ReplaceDepotVehicles,
		static_cast<int32>(VehicleId), 0, bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0);
}

bool FTtdOpenTTDClient::RequestEntityDirectory(uint8 Kind, uint32 Offset, uint32 Limit)
{
	if (Kind > static_cast<uint8>(Ttd3dBridge::EntityKind::Town) || Offset > INT32_MAX || Limit == 0 || Limit > Ttd3dBridge::MAX_REGION_ENTITIES) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ListEntities,
		static_cast<int32>(Kind), static_cast<int32>(Offset), Limit);
}

bool FTtdOpenTTDClient::RequestRailStationJoinCandidates(int32 StartX, int32 StartY, int32 EndX, int32 EndY,
	uint8 Axis, uint8 TrackCount, uint8 RailType, uint32 ExpectedMapGeneration)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 ||
		Axis > 1 || TrackCount == 0 || TrackCount > 64 || ExpectedMapGeneration == 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = static_cast<uint32>(RailType) << 8 |
		static_cast<uint32>(TrackCount) << 1 | Axis | Ttd3dBridge::REQUEST_FLAG_JOIN_ADJACENT;
	SharedState->request_station_id = UINT32_MAX;
	SharedState->request_expected_map_generation = ExpectedMapGeneration;
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::QueryRailStationJoinCandidates);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::QueryRailStationJoinCandidates;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestMapSignPage(uint32 Cursor, uint32 Revision, uint32 ExpectedMapGeneration)
{
	if (Cursor > UINT16_MAX || ExpectedMapGeneration == 0) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ListMapSigns, static_cast<int32>(Cursor),
		Ttd3dBridge::MAX_MAP_SIGN_PAGE_RECORDS, Revision, ExpectedMapGeneration);
}

bool FTtdOpenTTDClient::RequestPlaceMapSign(int32 X, int32 Y, uint32 ExpectedMapGeneration)
{
	return ExpectedMapGeneration != 0 &&
		RequestCoordinateCommand(Ttd3dBridge::RequestKind::PlaceMapSign, X, Y, 0, ExpectedMapGeneration);
}

bool FTtdOpenTTDClient::RequestRenameMapSign(uint32 SignId, const FString& Name, uint8 Colour, uint32 Revision,
	uint32 ExpectedMapGeneration)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || SignId > UINT16_MAX || Revision == 0 || ExpectedMapGeneration == 0) return false;
	const FTCHARToUTF8 Utf8Name(*Name);
	const int32 NameLength = Utf8Name.Length();
	if (NameLength >= static_cast<int32>(Ttd3dBridge::MAX_MAP_SIGN_NAME_BYTES) ||
		std::memchr(Utf8Name.Get(), 0, NameLength) != nullptr || !AcquireRequestMutex()) return false;

	const int32 Sequence = AllocateSequence();
	SharedState->request_x = static_cast<int32>(SignId);
	SharedState->request_y = Colour;
	SharedState->request_argument = Revision;
	SharedState->request_expected_map_generation = ExpectedMapGeneration;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	if (NameLength > 0) FMemory::Memcpy(SharedState->request_filename, Utf8Name.Get(), NameLength);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::RenameMapSign);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::RenameMapSign;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestTownDetail(uint32 TownId)
{
	if (TownId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::QueryTownDetail,
		static_cast<int32>(TownId), 0, 0);
}

bool FTtdOpenTTDClient::RequestVehicleService(const TtdNativeVehicleService::FTarget& Target,
	const TtdNativeVehicleService::FChange* Change)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (!Target.IsValid() || !IsConnected() || Target.ServerEpoch != ConnectedServerEpoch ||
		OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	if (SharedState->map_generation != Target.MapGeneration || SharedState->local_company != Target.Company)
	{
		ReleaseRequestMutex();
		return false;
	}
	const auto Kind = Change ? Ttd3dBridge::RequestKind::ChangeServiceInterval : Ttd3dBridge::RequestKind::QueryVehicleService;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = Change ? Change->Interval : 0;
	SharedState->request_y = Change ? (Change->bCustom ? 1 : 0) | (Change->bPercent ? 2 : 0) : 0;
	SharedState->request_argument = Target.VehicleId;
	SharedState->request_expected_map_generation = Target.MapGeneration;
	SharedState->request_height = Target.ServerEpoch;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	OutstandingVehicleService = Target;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestWaypointDetail(uint32 WaypointId, uint32 VehicleOffset,
	uint32 VehiclePageSize, uint32 VehicleRevision, uint32 ExpectedMapGeneration)
{
	if (WaypointId > UINT16_MAX || ExpectedMapGeneration == 0 || VehiclePageSize > Ttd3dBridge::MAX_WAYPOINT_VEHICLE_PAGE ||
		(VehiclePageSize == 0 && (VehicleOffset != 0 || VehicleRevision != 0)) ||
		(VehiclePageSize != 0 && VehicleOffset != 0 && VehicleRevision == 0)) return false;
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_station_id = WaypointId;
	SharedState->request_x = static_cast<int32>(VehicleOffset);
	SharedState->request_y = static_cast<int32>(VehicleRevision);
	SharedState->request_argument = VehiclePageSize;
	SharedState->request_expected_map_generation = ExpectedMapGeneration;
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::QueryWaypointDetail);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::QueryWaypointDetail;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRenameWaypoint(uint32 WaypointId, const FString& Name, uint32 ExpectedMapGeneration)
{
	if (WaypointId > UINT16_MAX || ExpectedMapGeneration == 0) return false;
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8Name(*Name);
	const int32 NameLength = Utf8Name.Length();
	if (NameLength < 0 || NameLength >= static_cast<int32>(sizeof(SharedState->request_filename)) ||
		(NameLength > 0 && std::memchr(Utf8Name.Get(), 0, NameLength) != nullptr))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_station_id = WaypointId;
	SharedState->request_expected_map_generation = ExpectedMapGeneration;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	FMemory::Memcpy(SharedState->request_filename, Utf8Name.Get(), NameLength);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::RenameWaypoint);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::RenameWaypoint;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestNativeSignPresentation(uint8 DisplayOptions, uint8 FacilityOptions,
	uint32 ExpectedMapGeneration)
{
	if ((DisplayOptions & ~Ttd3dBridge::LABEL_DISPLAY_MASK) != 0 ||
		(FacilityOptions & ~Ttd3dBridge::LABEL_STATION_FACILITY_MASK) != 0 || ExpectedMapGeneration == 0) return false;
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = DisplayOptions;
	SharedState->request_y = FacilityOptions;
	SharedState->request_expected_map_generation = ExpectedMapGeneration;
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::SetNativeSignPresentation);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::SetNativeSignPresentation;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestIndustryDetail(uint32 IndustryId)
{
	if (IndustryId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::QueryIndustryDetail,
		static_cast<int32>(IndustryId), 0, 0);
}

bool FTtdOpenTTDClient::RequestDoTownAction(uint32 TownId, uint8 Action, bool bQuoteOnly)
{
	if (TownId > UINT16_MAX || Action >= Ttd3dBridge::MAX_TOWN_ACTIONS) return false;
	const uint32 Arg = static_cast<uint32>(Action) | (bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::DoTownAction,
		static_cast<int32>(TownId), 0, Arg);
}

bool FTtdOpenTTDClient::RequestExpandTown(uint32 TownId, uint8 Mode)
{
	if (TownId > UINT16_MAX || Mode > 2) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ExpandTown, static_cast<int32>(TownId), 0, Mode);
}

bool FTtdOpenTTDClient::RequestDeleteTown(uint32 TownId)
{
	if (TownId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::DeleteTown, static_cast<int32>(TownId), 0, 0);
}

bool FTtdOpenTTDClient::RequestRenameTown(uint32 TownId, const FString& Name)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || TownId > UINT16_MAX) return false;
	FTCHARToUTF8 Utf8Name(*Name);
	const int32 NameLength = Utf8Name.Length();
	if (NameLength < 0 || NameLength >= static_cast<int32>(sizeof(SharedState->request_filename)) ||
		std::memchr(Utf8Name.Get(), 0, NameLength) != nullptr) return false;
	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = static_cast<int32>(TownId);
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	if (NameLength > 0) FMemory::Memcpy(SharedState->request_filename, Utf8Name.Get(), NameLength);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::RenameTown);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::RenameTown;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestObjectSpecs(uint32 Offset, uint32 Limit)
{
	if (Offset > INT32_MAX || Limit == 0 || Limit > Ttd3dBridge::MAX_OBJECT_SPECS) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ListObjectSpecs,
		static_cast<int32>(Offset), 0, Limit);
}

bool FTtdOpenTTDClient::RequestNewGRFCatalog(uint8 Kind, uint32 Offset, uint32 Limit)
{
	if (Kind > 1 || Offset > INT32_MAX || Limit == 0 || Limit > Ttd3dBridge::MAX_NEWGRF_RECORDS) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ListNewGRFs,
		static_cast<int32>(Offset), static_cast<int32>(Kind), Limit);
}

bool FTtdOpenTTDClient::RequestNewGRFParameters(uint32 ActiveGRFIndex, uint32 Offset, uint32 Limit)
{
	if (ActiveGRFIndex > INT32_MAX || Offset > INT32_MAX || Limit == 0 || Limit > Ttd3dBridge::MAX_NEWGRF_PARAMETERS) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ListNewGRFParameters,
		static_cast<int32>(ActiveGRFIndex), static_cast<int32>(Offset), Limit);
}

bool FTtdOpenTTDClient::RequestRefreshNewGRFContent()
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::RefreshNewGRFContent, 0, 0, 0);
}

bool FTtdOpenTTDClient::RequestNewGRFContentCatalog(uint32 Offset, uint32 Limit)
{
	if (Offset > INT32_MAX || Limit == 0 || Limit > Ttd3dBridge::MAX_NEWGRF_CONTENT_RECORDS) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ListNewGRFContent,
		static_cast<int32>(Offset), 0, Limit);
}

bool FTtdOpenTTDClient::RequestScriptCatalog(bool bGameScript, uint8 CompanySlot, uint32 Offset)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || Offset > INT32_MAX ||
		(!bGameScript && (CompanySlot == 0 || CompanySlot >= 15)) || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = bGameScript ? 0 : CompanySlot;
	SharedState->request_y = 0;
	SharedState->request_width = Offset;
	SharedState->request_height = Ttd3dBridge::MAX_SCRIPT_RECORDS;
	SharedState->request_argument = bGameScript ? 1u : 0u;
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::ListScriptCatalog);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::ListScriptCatalog;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestScriptSettings(bool bGameScript, uint8 CompanySlot, uint32 Offset, uint32 Limit)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || Offset > INT32_MAX || Limit == 0 || Limit > Ttd3dBridge::MAX_SCRIPT_SETTINGS ||
		(!bGameScript && (CompanySlot == 0 || CompanySlot >= 15)) || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = bGameScript ? 0 : CompanySlot;
	SharedState->request_y = 0;
	SharedState->request_width = Offset;
	SharedState->request_height = Limit;
	SharedState->request_argument = bGameScript ? 1u : 0u;
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::ListScriptSettings);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::ListScriptSettings;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestScriptMutation(bool bGameScript, uint8 CompanySlot, const FString& Name, int32 Value,
	Ttd3dBridge::RequestKind Kind)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || (!bGameScript && (CompanySlot == 0 || CompanySlot >= 15)) || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8(*Name);
	const int32 MaxNameBytes = Kind == Ttd3dBridge::RequestKind::SelectScript
		? static_cast<int32>(Ttd3dBridge::MAX_SCRIPT_NAME_BYTES)
		: static_cast<int32>(Ttd3dBridge::MAX_SCRIPT_SETTING_NAME_BYTES);
	if (Utf8.Length() >= MaxNameBytes) { ReleaseRequestMutex(); return false; }
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = bGameScript ? 0 : CompanySlot;
	SharedState->request_y = Value;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = bGameScript ? 1u : 0u;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	if (Utf8.Length() > 0) FMemory::Memcpy(SharedState->request_filename, Utf8.Get(), Utf8.Length());
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestSelectScript(bool bGameScript, uint8 CompanySlot, const FString& Name, int32 Version)
{
	return RequestScriptMutation(bGameScript, CompanySlot, Name, Version, Ttd3dBridge::RequestKind::SelectScript);
}

bool FTtdOpenTTDClient::RequestSetScriptSetting(bool bGameScript, uint8 CompanySlot, const FString& Name, int32 Value)
{
	return RequestScriptMutation(bGameScript, CompanySlot, Name, Value, Ttd3dBridge::RequestKind::SetScriptSetting);
}

bool FTtdOpenTTDClient::RequestSearchMultiplayerServers(bool bInternet)
{
	if (!RequestSimpleCommand(Ttd3dBridge::RequestKind::SearchMultiplayerServers, bInternet ? 0u : 1u)) return false;
	MultiplayerServerSearchGeneration = static_cast<uint32>(OutstandingSequence);
	return true;
}

bool FTtdOpenTTDClient::RequestQueryMultiplayerServers(uint32 Offset, uint32 Limit)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || Offset > INT32_MAX || Limit == 0 ||
		Limit > Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	MultiplayerServerSearchGeneration = SharedState->multiplayer_server_generation;
	SharedState->request_x = static_cast<int32>(Offset);
	SharedState->request_y = static_cast<int32>(MultiplayerServerSearchGeneration);
	SharedState->request_width = Limit;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::QueryMultiplayerServers);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::QueryMultiplayerServers;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRefreshMultiplayerServer(const FString& Address, uint32 PageOffset)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || Address.IsEmpty() ||
		PageOffset > INT32_MAX || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 AddressUtf8(*Address);
	const int32 AddressBytes = AddressUtf8.Length();
	if (AddressBytes <= 0 || AddressBytes >= static_cast<int32>(Ttd3dBridge::MAX_MULTIPLAYER_SERVER_QUERY_ADDRESS_BYTES) ||
		std::memchr(AddressUtf8.Get(), '\0', AddressBytes) != nullptr)
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = static_cast<int32>(PageOffset);
	SharedState->request_y = 0;
	SharedState->request_width = Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	FMemory::Memcpy(SharedState->request_filename, AddressUtf8.Get(), AddressBytes);
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::RefreshMultiplayerServer);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::RefreshMultiplayerServer;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestSelectNewGRFContent(uint32 ContentId, bool bSelected)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = bSelected ? 1u : 0u;
	SharedState->request_height = 0;
	SharedState->request_argument = ContentId;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::SelectNewGRFContent);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::SelectNewGRFContent;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestDownloadNewGRFContent()
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::DownloadNewGRFContent, 0, 0, 0);
}

bool FTtdOpenTTDClient::RequestCancelNewGRFContentDownload()
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::CancelNewGRFContentDownload, 0, 0, 0);
}

bool FTtdOpenTTDClient::RequestModifyNewGRFs(uint8 Operation, int32 Index)
{
	if (Operation > 8 || Index < 0) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ModifyNewGRFs,
		Operation, Index, 0);
}

bool FTtdOpenTTDClient::RequestSetNewGRFParameter(uint32 ActiveGRFIndex, uint32 ParameterIndex, uint32 Value)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || ActiveGRFIndex > INT32_MAX || ParameterIndex >= Ttd3dBridge::MAX_NEWGRF_PARAMETERS ||
		!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 6;
	SharedState->request_y = static_cast<int32>(ActiveGRFIndex);
	SharedState->request_width = ParameterIndex;
	SharedState->request_height = 0;
	SharedState->request_argument = Value;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::ModifyNewGRFs);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::ModifyNewGRFs;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestInsertStationOrder(uint32 VehicleId, uint32 StationId, uint8 OrderIndex)
{
	if (VehicleId > UINT16_MAX || StationId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::InsertStationOrder,
		static_cast<int32>(VehicleId), static_cast<int32>(StationId), OrderIndex);
}

bool FTtdOpenTTDClient::RequestInsertConditionalOrder(uint32 VehicleId, uint8 OrderIndex)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::InsertConditionalOrder,
		static_cast<int32>(VehicleId), 0, OrderIndex);
}

bool FTtdOpenTTDClient::RequestInsertNearestDepotOrder(uint32 VehicleId, uint8 OrderIndex)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::InsertNearestDepotOrder,
		static_cast<int32>(VehicleId), 0, OrderIndex);
}

bool FTtdOpenTTDClient::RequestStartStopVehicle(uint32 VehicleId)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::StartStopVehicle,
		static_cast<int32>(VehicleId), 0, 0);
}

bool FTtdOpenTTDClient::RequestReverseTrain(uint32 VehicleId)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ReverseTrain,
		static_cast<int32>(VehicleId), 0, 0);
}

bool FTtdOpenTTDClient::RequestSendTrainToDepot(uint32 VehicleId, bool bService)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SendTrainToDepot,
		static_cast<int32>(VehicleId), 0, bService ? Ttd3dBridge::SEND_TO_DEPOT_SERVICE : 0u);
}

bool FTtdOpenTTDClient::RequestMassSendToDepot(uint8 VehicleType, bool bService)
{
	if (VehicleType >= 4) return false;
	const uint32 Arg = Ttd3dBridge::SEND_TO_DEPOT_MASS |
		(bService ? Ttd3dBridge::SEND_TO_DEPOT_SERVICE : 0u) |
		(static_cast<uint32>(VehicleType) << Ttd3dBridge::SEND_TO_DEPOT_VTYPE_SHIFT);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SendTrainToDepot, 0, 0, Arg);
}

bool FTtdOpenTTDClient::RequestRenameVehicle(uint32 VehicleId, const FString& Name)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || VehicleId > UINT16_MAX || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8(*Name);
	const int32 ByteCount = Utf8.Length();
	if (ByteCount >= static_cast<int32>(Ttd3dBridge::MAX_VEHICLE_NAME_BYTES))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = static_cast<int32>(VehicleId);
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	if (ByteCount > 0) FMemory::Memcpy(SharedState->request_filename, Utf8.Get(), ByteCount);
	const auto Kind = Ttd3dBridge::RequestKind::RenameVehicle;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRemoveRoadStop(int32 X, int32 Y, uint8 Width, uint8 Height, bool bTruckStop, bool bRemoveRoad, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || X < 0 || Y < 0 || Width == 0 || Height == 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = X;
	SharedState->request_y = Y;
	SharedState->request_width = Width;
	SharedState->request_height = Height;
	SharedState->request_argument = (bTruckStop ? 1u : 0u) |
		(bRemoveRoad ? Ttd3dBridge::REQUEST_FLAG_REMOVE_ROAD : 0u) |
		(bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	const auto Kind = Ttd3dBridge::RequestKind::RemoveRoadStop;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestBuildBuoy(int32 X, int32 Y, bool bQuoteOnly)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildBuoy, X, Y,
		bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
}

bool FTtdOpenTTDClient::RequestBuildRoadWaypoint(int32 X, int32 Y, uint8 Axis, uint8 Width, uint8 Height, uint32 JoinStationId, bool bAdjacent, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || X < 0 || Y < 0 || Axis >= 2 || Width == 0 || Height == 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = X;
	SharedState->request_y = Y;
	SharedState->request_width = Width;
	SharedState->request_height = Height;
	SharedState->request_station_id = JoinStationId;
	SharedState->request_argument = static_cast<uint32>(Axis) |
		(bAdjacent ? Ttd3dBridge::REQUEST_FLAG_JOIN_ADJACENT : 0u) |
		(bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	const auto Kind = Ttd3dBridge::RequestKind::BuildRoadWaypoint;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRemoveRoadWaypoint(int32 StartX, int32 StartY, int32 EndX, int32 EndY, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u;
	const auto Kind = Ttd3dBridge::RequestKind::RemoveRoadWaypoint;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRenameStation(uint32 StationId, const FString& Name)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StationId > UINT16_MAX || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8(*Name);
	const int32 ByteCount = Utf8.Length();
	if (ByteCount >= static_cast<int32>(Ttd3dBridge::MAX_ENTITY_NAME_BYTES))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = static_cast<int32>(StationId);
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	if (ByteCount > 0) FMemory::Memcpy(SharedState->request_filename, Utf8.Get(), ByteCount);
	const auto Kind = Ttd3dBridge::RequestKind::RenameStation;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRenameDepot(uint32 DepotId, const FString& Name)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || DepotId > UINT16_MAX || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8(*Name);
	const int32 ByteCount = Utf8.Length();
	if (ByteCount >= static_cast<int32>(Ttd3dBridge::MAX_ENTITY_NAME_BYTES))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = static_cast<int32>(DepotId);
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	if (ByteCount > 0) FMemory::Memcpy(SharedState->request_filename, Utf8.Get(), ByteCount);
	const auto Kind = Ttd3dBridge::RequestKind::RenameDepot;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestCloneOrder(uint32 DestVehicleId, uint32 SourceVehicleId, uint8 CloneMode)
{
	if (DestVehicleId > UINT16_MAX || SourceVehicleId > UINT16_MAX || CloneMode > 2) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::CloneOrder,
		static_cast<int32>(DestVehicleId), 0,
		(SourceVehicleId & 0xFFFFu) | (static_cast<uint32>(CloneMode) << 16));
}

bool FTtdOpenTTDClient::RequestForceTrainProceed(uint32 VehicleId)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ForceTrainProceed, static_cast<int32>(VehicleId), 0, 0);
}

bool FTtdOpenTTDClient::RequestTurnRoadVehicle(uint32 VehicleId)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::TurnRoadVehicle, static_cast<int32>(VehicleId), 0, 0);
}

bool FTtdOpenTTDClient::RequestOpenCloseAirport(uint32 StationId)
{
	if (StationId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::OpenCloseAirport, static_cast<int32>(StationId), 0, 0);
}

bool FTtdOpenTTDClient::RequestMassStartStop(int32 DepotX, int32 DepotY, bool bStart, bool bVehicleListWindow, uint8 VehicleType)
{
	if (VehicleType >= 4) return false;
	const uint32 Packed = (bStart ? 1u : 0u) | (bVehicleListWindow ? 2u : 0u) | (static_cast<uint32>(VehicleType) << 8);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::MassStartStop,
		bVehicleListWindow ? 0 : DepotX, bVehicleListWindow ? 0 : DepotY, Packed);
}

bool FTtdOpenTTDClient::RequestDepotMassSell(int32 DepotX, int32 DepotY, uint8 VehicleType)
{
	if (VehicleType >= 4) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::DepotMassSell, DepotX, DepotY, static_cast<uint32>(VehicleType));
}

bool FTtdOpenTTDClient::RequestBuildObjectArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint16 ObjectType, uint8 View, bool bDiagonal, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = static_cast<uint32>(ObjectType) |
		(static_cast<uint32>(View & 0x0Fu) << 20) |
		(bDiagonal ? Ttd3dBridge::REQUEST_FLAG_DIAGONAL : 0u) |
		(bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	const auto Kind = Ttd3dBridge::RequestKind::BuildObjectArea;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestCreateVehicleGroup(uint8 VehicleType, uint16 ParentGroup)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || VehicleType >= 4 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = VehicleType;
	SharedState->request_y = ParentGroup;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	const auto Kind = Ttd3dBridge::RequestKind::CreateGroup;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRenameVehicleGroup(uint16 GroupId, const FString& Name)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8(*Name);
	const int32 ByteCount = Utf8.Length();
	if (ByteCount >= static_cast<int32>(Ttd3dBridge::MAX_GROUP_NAME_BYTES))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = GroupId;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	if (ByteCount > 0) FMemory::Memcpy(SharedState->request_filename, Utf8.Get(), ByteCount);
	const auto Kind = Ttd3dBridge::RequestKind::RenameGroup;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRenameCompany(const FString& Name)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8(*Name);
	const int32 ByteCount = Utf8.Length();
	if (ByteCount >= static_cast<int32>(Ttd3dBridge::MAX_COMPANY_NAME_BYTES))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	if (ByteCount > 0) FMemory::Memcpy(SharedState->request_filename, Utf8.Get(), ByteCount);
	const auto Kind = Ttd3dBridge::RequestKind::RenameCompany;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRenamePresident(const FString& Name)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	FTCHARToUTF8 Utf8(*Name);
	const int32 ByteCount = Utf8.Length();
	if (ByteCount >= static_cast<int32>(Ttd3dBridge::MAX_PRESIDENT_NAME_BYTES))
	{
		ReleaseRequestMutex();
		return false;
	}
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = 0;
	SharedState->request_y = 0;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	if (ByteCount > 0) FMemory::Memcpy(SharedState->request_filename, Utf8.Get(), ByteCount);
	const auto Kind = Ttd3dBridge::RequestKind::RenamePresident;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestDeleteVehicleGroup(uint16 GroupId)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::DeleteGroup, GroupId, 0, 0);
}

bool FTtdOpenTTDClient::RequestAssignVehicleGroup(uint32 VehicleId, uint16 GroupId, bool bAddSharedVehicles)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::AssignVehicleGroup,
		static_cast<int32>(VehicleId), GroupId, bAddSharedVehicles ? 1u : 0u);
}

bool FTtdOpenTTDClient::RequestSetAutoReplace(uint16 GroupId, uint16 FromEngine, uint16 ToEngine, bool bWhenOld)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = GroupId;
	SharedState->request_y = FromEngine;
	SharedState->request_width = ToEngine;
	SharedState->request_height = 0;
	SharedState->request_argument = bWhenOld ? 1u : 0u;
	const auto Kind = Ttd3dBridge::RequestKind::SetAutoreplace;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestSetVehicleGroupFlag(uint16 GroupId, uint8 Flag, bool bValue, bool bRecursive)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || Flag > 1 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = GroupId;
	SharedState->request_y = Flag;
	SharedState->request_width = bRecursive ? 1u : 0u;
	SharedState->request_height = 0;
	SharedState->request_argument = bValue ? 1u : 0u;
	const auto Kind = Ttd3dBridge::RequestKind::SetGroupFlag;
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestSetVehicleGroupParent(uint16 GroupId, uint16 ParentGroupId)
{
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SetGroupParent, GroupId, ParentGroupId, 0);
}

bool FTtdOpenTTDClient::RequestClearVehicleOrders(uint32 VehicleId)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ClearVehicleOrders,
		static_cast<int32>(VehicleId), 0, 0);
}

bool FTtdOpenTTDClient::RequestMoveVehicleOrder(uint32 VehicleId, uint16 FromIndex, uint16 ToIndex)
{
	if (VehicleId > UINT16_MAX || FromIndex > UINT8_MAX || ToIndex > UINT8_MAX) return false;
	const uint32 PackedIndices = static_cast<uint32>(FromIndex) | (static_cast<uint32>(ToIndex) << 16);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::MoveVehicleOrder,
		static_cast<int32>(VehicleId), 0, PackedIndices);
}

bool FTtdOpenTTDClient::RequestDeleteVehicleOrder(uint32 VehicleId, uint16 OrderIndex)
{
	if (VehicleId > UINT16_MAX || OrderIndex > UINT8_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::DeleteVehicleOrder,
		static_cast<int32>(VehicleId), static_cast<int32>(OrderIndex), 0);
}

bool FTtdOpenTTDClient::RequestSkipToVehicleOrder(uint32 VehicleId, uint16 OrderIndex)
{
	if (VehicleId > UINT16_MAX || OrderIndex > UINT8_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SkipToVehicleOrder,
		static_cast<int32>(VehicleId), static_cast<int32>(OrderIndex), 0);
}

bool FTtdOpenTTDClient::RequestModifyVehicleOrder(uint32 VehicleId, uint16 OrderIndex, uint8 ModifyFlag, uint16 Data)
{
	if (VehicleId > UINT16_MAX || OrderIndex > UINT8_MAX) return false;
	const uint32 PackedModify = static_cast<uint32>(ModifyFlag) | (static_cast<uint32>(Data) << 8);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ModifyVehicleOrder,
		static_cast<int32>(VehicleId), static_cast<int32>(OrderIndex), PackedModify);
}

bool FTtdOpenTTDClient::RequestChangeVehicleTimetable(uint32 VehicleId, uint16 OrderIndex, uint8 TimetableFlag, uint16 Data)
{
	if (VehicleId > UINT16_MAX || OrderIndex > UINT8_MAX || TimetableFlag > 1) return false;
	const uint32 PackedChange = static_cast<uint32>(TimetableFlag) | (static_cast<uint32>(Data) << 8);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::ChangeVehicleTimetable,
		static_cast<int32>(VehicleId), static_cast<int32>(OrderIndex), PackedChange);
}

bool FTtdOpenTTDClient::RequestBulkChangeVehicleTimetable(uint32 VehicleId, uint8 TimetableFlag, uint16 Data)
{
	if (VehicleId > UINT16_MAX || TimetableFlag > 1) return false;
	const uint32 PackedChange = static_cast<uint32>(TimetableFlag) | (static_cast<uint32>(Data) << 8);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BulkChangeVehicleTimetable,
		static_cast<int32>(VehicleId), 0, PackedChange);
}

bool FTtdOpenTTDClient::RequestSetVehicleTimetableAutofill(uint32 VehicleId, bool bEnable, bool bPreserveWaitTime)
{
	if (VehicleId > UINT16_MAX) return false;
	const uint32 Flags = (bEnable ? 1u : 0u) | (bPreserveWaitTime ? 2u : 0u);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SetVehicleTimetableAutofill,
		static_cast<int32>(VehicleId), 0, Flags);
}

bool FTtdOpenTTDClient::RequestSetVehicleOnTime(uint32 VehicleId, bool bApplyToSharedVehicles)
{
	if (VehicleId > UINT16_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SetVehicleOnTime,
		static_cast<int32>(VehicleId), 0, bApplyToSharedVehicles ? 1u : 0u);
}

bool FTtdOpenTTDClient::RequestSetTimetableStart(uint32 VehicleId, int32 Year, uint8 Month, uint8 Day, bool bApplyToSharedVehicles)
{
	if (VehicleId > UINT16_MAX || Year < 0 || Month >= 12 || Day == 0 || Day > 31) return false;
	const uint32 Arguments = Month | (static_cast<uint32>(Day) << 8) | (bApplyToSharedVehicles ? (1u << 16) : 0u);
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SetTimetableStart,
		static_cast<int32>(VehicleId), Year, Arguments);
}

bool FTtdOpenTTDClient::RequestSetVehicleOrderRefit(uint32 VehicleId, uint16 OrderIndex, uint8 CargoType)
{
	if (VehicleId > UINT16_MAX || OrderIndex > UINT8_MAX) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::SetVehicleOrderRefit,
		static_cast<int32>(VehicleId), static_cast<int32>(OrderIndex), CargoType);
}

bool FTtdOpenTTDClient::RequestBuildSingleRail(int32 X, int32 Y, uint8 Track, uint8 RailType, bool bQuoteOnly)
{
	return RequestRailTrack(X, Y, Track, Ttd3dBridge::RequestKind::BuildSingleRail, RailType, bQuoteOnly);
}

bool FTtdOpenTTDClient::RequestRemoveSingleRail(int32 X, int32 Y, uint8 Track, bool bQuoteOnly)
{
	return RequestRailTrack(X, Y, Track, Ttd3dBridge::RequestKind::RemoveSingleRail, 0, bQuoteOnly);
}

bool FTtdOpenTTDClient::RequestRailLine(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Track, bool bRemove, uint8 RailType, bool bQuoteOnly)
{
	return RequestRail(StartX, StartY, EndX, EndY, Track, bRemove, RailType, bQuoteOnly);
}

bool FTtdOpenTTDClient::RequestSignal(int32 X, int32 Y, uint8 Track, uint8 SignalType, uint8 SignalVariant, bool bRemove, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || X < 0 || Y < 0 || Track >= 6 || SignalType >= 6 || SignalVariant >= 2) return false;
	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = X;
	SharedState->request_y = Y;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = static_cast<uint32>(Track) |
		(static_cast<uint32>(SignalType) << 3) | (static_cast<uint32>(SignalVariant) << 6) |
		(bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	SharedState->request_kind = static_cast<uint32>(bRemove
		? Ttd3dBridge::RequestKind::RemoveSignal
		: Ttd3dBridge::RequestKind::BuildSignal);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = bRemove ? Ttd3dBridge::RequestKind::RemoveSignal : Ttd3dBridge::RequestKind::BuildSignal;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestSignalLine(int32 StartX, int32 StartY, int32 EndX, int32 EndY,
	uint8 Track, uint8 SignalType, uint8 SignalVariant, bool bAutofill, bool bRemove, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 ||
		Track >= 6 || SignalType >= 6 || SignalVariant >= 2) return false;
	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = static_cast<uint32>(Track) |
		(static_cast<uint32>(SignalType) << 3) | (static_cast<uint32>(SignalVariant) << 6) |
		(bAutofill ? 0x80u : 0u) | (bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	SharedState->request_kind = static_cast<uint32>(bRemove
		? Ttd3dBridge::RequestKind::RemoveSignalLine
		: Ttd3dBridge::RequestKind::BuildSignalLine);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = bRemove ? Ttd3dBridge::RequestKind::RemoveSignalLine : Ttd3dBridge::RequestKind::BuildSignalLine;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRailStation(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Axis, uint8 TrackCount, bool bRemove, uint8 RailType, bool bQuoteOnly, uint32 JoinStationId, bool bAdjacent, uint32 ExpectedMapGeneration)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 || Axis >= 2 || TrackCount == 0 || TrackCount > 64 || RailType >= Ttd3dBridge::MAX_RAIL_TYPE_RECORDS)
	{
		return false;
	}
	const bool pickerOrigin = !bRemove && (bAdjacent || JoinStationId != UINT32_MAX);
	if (pickerOrigin && ExpectedMapGeneration == 0) return false;
	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = (static_cast<uint32>(RailType) << 8) | (static_cast<uint32>(TrackCount) << 1) | Axis |
		(bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u) |
		((!bRemove && bAdjacent) ? Ttd3dBridge::REQUEST_FLAG_JOIN_ADJACENT : 0u);
	SharedState->request_station_id = !bRemove ? JoinStationId : UINT32_MAX;
	SharedState->request_expected_map_generation = ExpectedMapGeneration;
	SharedState->request_kind = static_cast<uint32>(bRemove
		? Ttd3dBridge::RequestKind::RemoveRailStation
		: Ttd3dBridge::RequestKind::BuildRailStation);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = bRemove ? Ttd3dBridge::RequestKind::RemoveRailStation : Ttd3dBridge::RequestKind::BuildRailStation;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestBuildRailWaypoint(int32 X, int32 Y, uint8 Axis, uint8 TrackCount, bool bQuoteOnly)
{
	if (Axis > 1 || TrackCount == 0 || TrackCount > 64) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildRailWaypoint, X, Y,
		static_cast<uint32>(Axis) | (static_cast<uint32>(TrackCount - 1) << 1) | (bQuoteOnly ? 0x80u : 0u));
}

bool FTtdOpenTTDClient::RequestQueryRailWaypointCost(int32 X, int32 Y, uint8 Axis, uint8 TrackCount)
{
	if (Axis > 1 || TrackCount == 0 || TrackCount > 64) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::QueryRailWaypointCost, X, Y,
		static_cast<uint32>(Axis) | (static_cast<uint32>(TrackCount - 1) << 1));
}

bool FTtdOpenTTDClient::RequestRemoveRailWaypoint(int32 X, int32 Y, uint8 Axis, uint8 TrackCount, bool bQuoteOnly)
{
	if (Axis > 1 || TrackCount == 0 || TrackCount > 64) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::RemoveRailWaypoint, X, Y,
		static_cast<uint32>(Axis) | (static_cast<uint32>(TrackCount - 1) << 1) | (bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u));
}

bool FTtdOpenTTDClient::RequestRail(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Track, bool bRemove, uint8 RailType, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 || Track >= 6 || RailType >= Ttd3dBridge::MAX_RAIL_TYPE_RECORDS)
	{
		return false;
	}
	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = static_cast<uint32>(Track) | (static_cast<uint32>(RailType) << 8) |
		(bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	SharedState->request_kind = static_cast<uint32>(bRemove
		? Ttd3dBridge::RequestKind::RemoveRailLine
		: Ttd3dBridge::RequestKind::BuildRailLine);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = bRemove ? Ttd3dBridge::RequestKind::RemoveRailLine : Ttd3dBridge::RequestKind::BuildRailLine;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestBuildSingleRoad(int32 X, int32 Y, uint8 Axis, uint8 RoadType)
{
	return RequestRoad(X, Y, X, Y, Axis, false, RoadType);
}

bool FTtdOpenTTDClient::RequestRemoveSingleRoad(int32 X, int32 Y, uint8 Axis, uint8 RoadType, bool bQuoteOnly)
{
	return RequestRoad(X, Y, X, Y, Axis, true, RoadType, bQuoteOnly);
}

bool FTtdOpenTTDClient::RequestRoadLine(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Axis, bool bRemove, uint8 RoadType, bool bQuoteOnly)
{
	return RequestRoad(StartX, StartY, EndX, EndY, Axis, bRemove, RoadType, bQuoteOnly);
}

bool FTtdOpenTTDClient::RequestConvertRailArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 RailType, bool bDiagonal)
{
	return RequestTransportConversion(Ttd3dBridge::RequestKind::ConvertRailArea, StartX, StartY, EndX, EndY, RailType, bDiagonal);
}

bool FTtdOpenTTDClient::RequestConvertRoadArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 RoadType, bool bDiagonal)
{
	return RequestTransportConversion(Ttd3dBridge::RequestKind::ConvertRoadArea, StartX, StartY, EndX, EndY, RoadType, bDiagonal);
}

bool FTtdOpenTTDClient::RequestQueryRailConversionCost(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 RailType, bool bDiagonal)
{
	return RequestTransportConversion(Ttd3dBridge::RequestKind::QueryConvertRailCost, StartX, StartY, EndX, EndY, RailType, bDiagonal);
}

bool FTtdOpenTTDClient::RequestQueryRoadConversionCost(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 RoadType, bool bDiagonal)
{
	return RequestTransportConversion(Ttd3dBridge::RequestKind::QueryConvertRoadCost, StartX, StartY, EndX, EndY, RoadType, bDiagonal);
}

bool FTtdOpenTTDClient::RequestTransportConversion(Ttd3dBridge::RequestKind Kind, int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Type, bool bDiagonal)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 || Type >= 63 ||
		(Kind != Ttd3dBridge::RequestKind::ConvertRailArea && Kind != Ttd3dBridge::RequestKind::ConvertRoadArea &&
		 Kind != Ttd3dBridge::RequestKind::QueryConvertRailCost && Kind != Ttd3dBridge::RequestKind::QueryConvertRoadCost) || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = (static_cast<uint32>(Type) << 8) | (bDiagonal ? 1u : 0u);
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestTerraform(int32 X, int32 Y, uint8 Slope, bool bRaise)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || X < 0 || Y < 0 ||
		(Slope != 1 && Slope != 2 && Slope != 4 && Slope != 8) || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = X;
	SharedState->request_y = Y;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = Slope | (bRaise ? 0x100u : 0u);
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::TerraformLand);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::TerraformLand;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestLevelLand(int32 StartX, int32 StartY, int32 EndX, int32 EndY, bool bDiagonal, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 ||
		!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = bDiagonal ? 1u : 0u;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>((bQuoteOnly ? Ttd3dBridge::RequestKind::EstimateLevelLand : Ttd3dBridge::RequestKind::LevelLand));
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = (bQuoteOnly ? Ttd3dBridge::RequestKind::EstimateLevelLand : Ttd3dBridge::RequestKind::LevelLand);
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestBuyLandArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, bool bDiagonal, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 ||
		!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = (bDiagonal ? 1u : 0u) | (bQuoteOnly ? 2u : 0u);
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::BuyLandArea);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::BuyLandArea;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestPlantTreeArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 TreeType, bool bDiagonal, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 ||
		!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = TreeType | (bDiagonal ? 0x100u : 0u) | (bQuoteOnly ? 0x200u : 0u);
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::PlantTreeArea);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::PlantTreeArea;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestBuildWaterLine(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 WaterKind, bool bDiagonal, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || WaterKind > 2 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 ||
		!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = (bDiagonal ? 1u : 0u) | (bQuoteOnly ? 2u : 0u) | (static_cast<uint32>(WaterKind) << 2);
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::BuildCanalLine);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::BuildCanalLine;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestBuildLock(int32 X, int32 Y, bool bQuoteOnly)
{
	if (X < 0 || Y < 0) return false;
	return RequestCoordinateCommand(Ttd3dBridge::RequestKind::BuildLock, X, Y, bQuoteOnly ? 1u : 0u);
}

bool FTtdOpenTTDClient::RequestBuildCompanyHQ(int32 X, int32 Y)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || X < 0 || Y < 0 || !AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = X;
	SharedState->request_y = Y;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = 0;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::BuildCompanyHQ);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::BuildCompanyHQ;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestClearArea(int32 StartX, int32 StartY, int32 EndX, int32 EndY, bool bDiagonal)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 ||
		!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();
	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = bDiagonal ? 1u : 0u;
	FMemory::Memzero(SharedState->request_filename, sizeof(SharedState->request_filename));
	SharedState->request_kind = static_cast<uint32>(Ttd3dBridge::RequestKind::ClearArea);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Ttd3dBridge::RequestKind::ClearArea;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestLoan(bool bBorrow, bool bMaximum)
{
	return RequestSimpleCommand(bBorrow ? Ttd3dBridge::RequestKind::IncreaseLoan : Ttd3dBridge::RequestKind::DecreaseLoan,
		bMaximum ? 1u : 0u);
}

bool FTtdOpenTTDClient::RequestRoad(int32 StartX, int32 StartY, int32 EndX, int32 EndY, uint8 Axis, bool bRemove, uint8 RoadType, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || StartX < 0 || StartY < 0 || EndX < 0 || EndY < 0 || Axis >= 2 || RoadType >= Ttd3dBridge::MAX_ROAD_TYPE_RECORDS)
	{
		return false;
	}

	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();

	SharedState->request_x = StartX;
	SharedState->request_y = StartY;
	SharedState->request_width = static_cast<uint32>(EndX);
	SharedState->request_height = static_cast<uint32>(EndY);
	SharedState->request_argument = Axis | (static_cast<uint32>(RoadType) << 8) |
		(bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	SharedState->request_kind = static_cast<uint32>(bRemove
		? Ttd3dBridge::RequestKind::RemoveSingleRoad
		: Ttd3dBridge::RequestKind::BuildSingleRoad);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = bRemove
		? Ttd3dBridge::RequestKind::RemoveSingleRoad
		: Ttd3dBridge::RequestKind::BuildSingleRoad;
	return true;
#endif
}

bool FTtdOpenTTDClient::RequestRailTrack(int32 X, int32 Y, uint8 Track, Ttd3dBridge::RequestKind Kind, uint8 RailType, bool bQuoteOnly)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence != 0 || X < 0 || Y < 0 || Track >= 6 || RailType >= Ttd3dBridge::MAX_RAIL_TYPE_RECORDS)
	{
		return false;
	}

	if (!AcquireRequestMutex()) return false;
	const int32 Sequence = AllocateSequence();

	SharedState->request_x = X;
	SharedState->request_y = Y;
	SharedState->request_width = 0;
	SharedState->request_height = 0;
	SharedState->request_argument = static_cast<uint32>(Track) | (static_cast<uint32>(RailType) << 8) |
		(bQuoteOnly ? Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY : 0u);
	SharedState->request_kind = static_cast<uint32>(Kind);
	std::atomic_ref<int32>(SharedState->request_sequence).store(Sequence, std::memory_order_release);
	OutstandingSequence = Sequence;
	OutstandingSinceSeconds = FPlatformTime::Seconds();
	OutstandingKind = Kind;
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsume(FTtdOpenTTDRegionSnapshot& OutSnapshot)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 ||
		(OutstandingKind != Ttd3dBridge::RequestKind::RegionSnapshot && OutstandingKind != Ttd3dBridge::RequestKind::FleetSnapshot &&
			OutstandingKind != Ttd3dBridge::RequestKind::MapOverview &&
			OutstandingKind != Ttd3dBridge::RequestKind::QueryRuntimeState))
	{
		return false;
	}
	if (!IsConnected()) { Disconnect(); return false; }

	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence)
	{
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}

	const bool bOverviewRequest = OutstandingKind == Ttd3dBridge::RequestKind::MapOverview;
	const uint32 TileCount = bOverviewRequest ? 0 : SharedState->tile_count;
	const uint32 VehicleCount = bOverviewRequest ? 0 : SharedState->vehicle_count;
	const uint32 EntityCount = bOverviewRequest ? 0 : SharedState->entity_count;
	const uint32 StationCargoCount = bOverviewRequest ? 0 : SharedState->station_cargo_count;
	const uint32 VehicleDetailCount = bOverviewRequest ? 0 : SharedState->vehicle_detail_count;
	const uint32 VehicleOrderCount = bOverviewRequest ? 0 : SharedState->vehicle_order_count;
	const uint32 GroupCount = OutstandingKind == Ttd3dBridge::RequestKind::FleetSnapshot ? SharedState->group_count : 0;
	const uint32 AutoReplaceRuleCount = OutstandingKind == Ttd3dBridge::RequestKind::FleetSnapshot ? SharedState->autoreplace_rule_count : 0;
	const uint32 EngineCount = bOverviewRequest ? 0 : SharedState->engine_count;
	const uint32 CargoCount = bOverviewRequest ? 0 : SharedState->cargo_count;
	const uint32 AirportCount = bOverviewRequest ? 0 : SharedState->airport_count;
	const uint32 RailTypeCount = bOverviewRequest ? 0 : SharedState->rail_type_count;
	const uint32 RoadTypeCount = bOverviewRequest ? 0 : SharedState->road_type_count;
	const uint32 IndustryTypeCount = bOverviewRequest ? 0 : SharedState->industry_type_count;
	const uint32 ObjectSpecCount = bOverviewRequest ? 0 : SharedState->object_spec_count;
	const uint32 MapOverviewCount = SharedState->map_overview_count;
	const uint32 HighScoreCount = SharedState->highscore_count;
	const uint32 NewsCount = SharedState->news_count;
	if (TileCount > Ttd3dBridge::MAX_REGION_TILES || VehicleCount > Ttd3dBridge::MAX_VEHICLES ||
		EntityCount > Ttd3dBridge::MAX_REGION_ENTITIES || StationCargoCount > Ttd3dBridge::MAX_STATION_CARGO_RECORDS ||
		VehicleDetailCount > Ttd3dBridge::MAX_VEHICLE_DETAILS || VehicleOrderCount > Ttd3dBridge::MAX_VEHICLE_ORDERS ||
		GroupCount > Ttd3dBridge::MAX_GROUPS || AutoReplaceRuleCount > Ttd3dBridge::MAX_AUTOREPLACE_RULES ||
		EngineCount > Ttd3dBridge::MAX_ENGINE_RECORDS || CargoCount > Ttd3dBridge::MAX_CARGO_RECORDS ||
		AirportCount > Ttd3dBridge::MAX_AIRPORT_RECORDS || RailTypeCount > Ttd3dBridge::MAX_RAIL_TYPE_RECORDS || RoadTypeCount > Ttd3dBridge::MAX_ROAD_TYPE_RECORDS || IndustryTypeCount > Ttd3dBridge::MAX_INDUSTRY_TYPE_RECORDS ||
		MapOverviewCount > Ttd3dBridge::MAP_OVERVIEW_CELLS || HighScoreCount > Ttd3dBridge::MAX_HIGHSCORES ||
		NewsCount > Ttd3dBridge::MAX_NEWS_ITEMS || ObjectSpecCount > Ttd3dBridge::MAX_OBJECT_SPECS ||
		SharedState->multiplayer_server_state > static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Failed) ||
		SharedState->multiplayer_server_source > static_cast<uint32>(Ttd3dBridge::MultiplayerServerSource::LAN) ||
		SharedState->multiplayer_server_count > Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS ||
		SharedState->multiplayer_company_count > Ttd3dBridge::MAX_MULTIPLAYER_COMPANIES ||
		SharedState->multiplayer_client_count > Ttd3dBridge::MAX_MULTIPLAYER_CLIENTS ||
		SharedState->multiplayer_chat_count > Ttd3dBridge::MAX_MULTIPLAYER_CHAT_MESSAGES ||
		SharedState->multiplayer_is_server > 1 || SharedState->multiplayer_host_state > 3 ||
		SharedState->multiplayer_host_code_state > 3 || SharedState->multiplayer_host_visibility > 2 ||
		SharedState->multiplayer_server_offset > SharedState->multiplayer_server_total_count ||
		SharedState->multiplayer_server_count > SharedState->multiplayer_server_total_count - SharedState->multiplayer_server_offset)
	{
		OutstandingSequence = 0;
		OutstandingKind = Ttd3dBridge::RequestKind::None;
		ReleaseRequestMutex();
		return false;
	}

	FTtdOpenTTDRegionSnapshot Snapshot;
	Snapshot.Status = static_cast<Ttd3dBridge::Status>(SharedState->status);
	Snapshot.TownCatchmentId = OutstandingKind == Ttd3dBridge::RequestKind::RegionSnapshot
		? OutstandingTownCatchmentId : UINT32_MAX;
	if (Snapshot.Status != Ttd3dBridge::Status::Ready && Snapshot.Status != Ttd3dBridge::Status::FleetReady &&
		Snapshot.Status != Ttd3dBridge::Status::MapOverviewReady &&
		Snapshot.Status != Ttd3dBridge::Status::RuntimeStateReady)
	{
		OutstandingSequence = 0;
		OutstandingKind = Ttd3dBridge::RequestKind::None;
		OutstandingSinceSeconds = 0.0;
		ReleaseRequestMutex();
		return false;
	}
	Snapshot.MapWidth = SharedState->map_width;
	Snapshot.MapHeight = SharedState->map_height;
	Snapshot.MapGeneration = SharedState->map_generation;
	Snapshot.MapSignRevision = SharedState->sign_revision;
	Snapshot.CalendarYear = SharedState->calendar_year;
	Snapshot.CalendarMonth = SharedState->calendar_month;
	Snapshot.CalendarDay = SharedState->calendar_day;
	Snapshot.TimetableMode = SharedState->native_timetable_mode;
	Snapshot.Landscape = SharedState->native_landscape;
	Snapshot.NativeTreeTypeBase = SharedState->native_tree_type_base;
	Snapshot.NativeTreeTypeCount = SharedState->native_tree_type_count;
	Snapshot.LandGenerator = SharedState->native_land_generator;
	Snapshot.TerrainSmoothness = SharedState->native_tgen_smoothness;
	Snapshot.TerrainVariety = SharedState->native_terrain_variety;
	Snapshot.NumberTowns = SharedState->native_number_towns;
	Snapshot.IndustryDensity = SharedState->native_industry_density;
	Snapshot.AverageHeight = SharedState->native_average_height;
	Snapshot.AmountOfRivers = SharedState->native_amount_of_rivers;
	Snapshot.TerrainType = SharedState->native_terrain_type;
	Snapshot.SeaLakes = SharedState->native_sea_lakes;
	Snapshot.CustomTerrainType = SharedState->native_custom_terrain_type;
	Snapshot.CustomSeaLevel = SharedState->native_custom_sea_level;
	Snapshot.CustomTownNumber = SharedState->native_custom_town_number;
	Snapshot.CustomIndustryNumber = SharedState->native_custom_industry_number;
	Snapshot.GenerationSeed = SharedState->native_generation_seed;
	Snapshot.StartingYear = SharedState->native_starting_year;
	Snapshot.SnowCoverage = SharedState->native_snow_coverage;
	Snapshot.DesertCoverage = SharedState->native_desert_coverage;
	Snapshot.WaterBorders = SharedState->native_water_borders;
	Snapshot.WaterBorderPreset = SharedState->native_water_border_preset;
	Snapshot.bFreeformEdges = SharedState->native_freeform_edges != 0;
	Snapshot.NewGameMapX = SharedState->native_newgame_map_x;
	Snapshot.NewGameMapY = SharedState->native_newgame_map_y;
	Snapshot.NativeGameMode = static_cast<uint8>(SharedState->native_game_mode & 0xFFu);
	FMemory::Memcpy(&Snapshot.NativeSignPresentation, &SharedState->native_sign_presentation,
		sizeof(Snapshot.NativeSignPresentation));
	Snapshot.bNativeNetworking = (SharedState->native_game_mode & Ttd3dBridge::NATIVE_NETWORKING_FLAG) != 0;
	Snapshot.bNativeNetworkServer = SharedState->multiplayer_is_server != 0;
	Snapshot.NativeHostState = SharedState->multiplayer_host_state;
	Snapshot.NativeHostInviteCodeState = SharedState->multiplayer_host_code_state;
	Snapshot.NativeHostVisibility = SharedState->multiplayer_host_visibility;
	const char* InviteCodeEnd = static_cast<const char*>(std::memchr(SharedState->multiplayer_host_invite_code, '\0', sizeof(SharedState->multiplayer_host_invite_code)));
	const char* HostErrorEnd = static_cast<const char*>(std::memchr(SharedState->multiplayer_host_error, '\0', sizeof(SharedState->multiplayer_host_error)));
	if (InviteCodeEnd == nullptr || HostErrorEnd == nullptr) {
		OutstandingSequence = 0;
		OutstandingKind = Ttd3dBridge::RequestKind::None;
		ReleaseRequestMutex();
		return false;
	}
	FUTF8ToTCHAR InviteCodeText(SharedState->multiplayer_host_invite_code, static_cast<int32>(InviteCodeEnd - SharedState->multiplayer_host_invite_code));
	Snapshot.NativeHostInviteCode = FString(InviteCodeText.Length(), InviteCodeText.Get());
	FUTF8ToTCHAR HostErrorText(SharedState->multiplayer_host_error, static_cast<int32>(HostErrorEnd - SharedState->multiplayer_host_error));
	Snapshot.NativeHostError = FString(HostErrorText.Length(), HostErrorText.Get());
	Snapshot.Multiplayer = SharedState->multiplayer;
	Snapshot.MultiplayerLocalClientId = SharedState->multiplayer_local_client_id;
	Snapshot.bMultiplayerCanCreateCompany = SharedState->multiplayer_can_create_company != 0;
	Snapshot.MultiplayerCompanies.SetNumUninitialized(SharedState->multiplayer_company_count);
	if (SharedState->multiplayer_company_count > 0)
		FMemory::Memcpy(Snapshot.MultiplayerCompanies.GetData(), SharedState->multiplayer_companies,
			SharedState->multiplayer_company_count * sizeof(Ttd3dBridge::MultiplayerCompanyRecord));
	Snapshot.MultiplayerClients.SetNumUninitialized(SharedState->multiplayer_client_count);
	if (SharedState->multiplayer_client_count > 0)
		FMemory::Memcpy(Snapshot.MultiplayerClients.GetData(), SharedState->multiplayer_clients,
			SharedState->multiplayer_client_count * sizeof(Ttd3dBridge::MultiplayerClientRecord));
	Snapshot.MultiplayerChat.SetNumUninitialized(SharedState->multiplayer_chat_count);
	if (SharedState->multiplayer_chat_count > 0)
		FMemory::Memcpy(Snapshot.MultiplayerChat.GetData(), SharedState->multiplayer_chat,
			SharedState->multiplayer_chat_count * sizeof(Ttd3dBridge::MultiplayerChatRecord));
	Snapshot.MultiplayerChatNextSequence = SharedState->multiplayer_chat_next_sequence;
	Snapshot.MultiplayerServerSearchState = SharedState->multiplayer_server_state;
	Snapshot.MultiplayerServerSource = SharedState->multiplayer_server_source;
	Snapshot.MultiplayerServerGeneration = SharedState->multiplayer_server_generation;
	Snapshot.MultiplayerServerTotalCount = SharedState->multiplayer_server_total_count;
	Snapshot.MultiplayerServerOffset = SharedState->multiplayer_server_offset;
	Snapshot.bMultiplayerServersTruncated = SharedState->multiplayer_servers_truncated != 0;
	Snapshot.MultiplayerServers.SetNumUninitialized(SharedState->multiplayer_server_count);
	if (SharedState->multiplayer_server_count > 0)
		FMemory::Memcpy(Snapshot.MultiplayerServers.GetData(), SharedState->multiplayer_servers,
			SharedState->multiplayer_server_count * sizeof(Ttd3dBridge::MultiplayerServerRecord));
	if (Snapshot.Multiplayer.state > static_cast<uint32>(Ttd3dBridge::MultiplayerJoinState::PasswordRequired) ||
		Snapshot.Multiplayer.error > static_cast<uint32>(Ttd3dBridge::MultiplayerError::MalformedPacket) ||
		(Snapshot.Multiplayer.bytes_total != 0 && Snapshot.Multiplayer.bytes_received > Snapshot.Multiplayer.bytes_total))
	{
		OutstandingSequence = 0;
		OutstandingKind = Ttd3dBridge::RequestKind::None;
		OutstandingSinceSeconds = 0.0;
		ReleaseRequestMutex();
		return false;
	}
	Snapshot.VehicleBreakdowns = SharedState->native_vehicle_breakdowns;
	Snapshot.bEconomyInflation = SharedState->native_economy_inflation != 0;
	Snapshot.bDisastersEnabled = SharedState->native_difficulty_disasters != 0;
	const uint32 GameOptionCount = SharedState->native_game_option_count;
	if (GameOptionCount > Ttd3dBridge::MAX_GAME_OPTIONS || SharedState->native_game_options_truncated > 1 ||
		SharedState->native_game_option_total_count < GameOptionCount)
	{
		OutstandingSequence = 0;
		OutstandingKind = Ttd3dBridge::RequestKind::None;
		ReleaseRequestMutex();
		return false;
	}
	Snapshot.GameOptionsTotalCount = SharedState->native_game_option_total_count;
	Snapshot.bGameOptionsTruncated = SharedState->native_game_options_truncated != 0;
	Snapshot.GameOptions.SetNumUninitialized(GameOptionCount);
	if (GameOptionCount > 0) FMemory::Memcpy(Snapshot.GameOptions.GetData(), SharedState->native_game_options,
		GameOptionCount * sizeof(Ttd3dBridge::SharedState::GameOptionRecord));
	const uint32 StringOptionCount = SharedState->native_game_option_string_count;
	if (StringOptionCount > Ttd3dBridge::MAX_GAME_OPTION_STRINGS || SharedState->native_game_option_strings_truncated > 1 ||
		SharedState->native_game_option_string_total_count < StringOptionCount)
	{
		OutstandingSequence = 0;
		OutstandingKind = Ttd3dBridge::RequestKind::None;
		ReleaseRequestMutex();
		return false;
	}
	Snapshot.GameOptionStringsTotalCount = SharedState->native_game_option_string_total_count;
	Snapshot.bGameOptionStringsTruncated = SharedState->native_game_option_strings_truncated != 0;
	Snapshot.GameOptionStrings.SetNumUninitialized(StringOptionCount);
	for (uint32 Index = 0; Index < StringOptionCount; ++Index)
	{
		const auto& Record = SharedState->native_game_option_strings[Index];
		if (std::memchr(Record.name, 0, sizeof(Record.name)) == nullptr ||
			std::memchr(Record.title, 0, sizeof(Record.title)) == nullptr ||
			std::memchr(Record.value, 0, sizeof(Record.value)) == nullptr ||
			std::memchr(Record.default_value, 0, sizeof(Record.default_value)) == nullptr ||
			std::strcmp(Record.name, "network.client_name") != 0 || Record.max_length == 0 ||
			Record.max_length > sizeof(Record.value) || (Record.flags & ~0x501u) != 0)
		{
			OutstandingSequence = 0;
			OutstandingKind = Ttd3dBridge::RequestKind::None;
			ReleaseRequestMutex();
			return false;
		}
		Snapshot.GameOptionStrings[Index] = Record;
	}
	Snapshot.LocalCompany = SharedState->local_company;
	Snapshot.bCompanyValid = SharedState->company_valid != 0;
	Snapshot.bPaused = SharedState->native_paused != 0;
	Snapshot.bFastForward = SharedState->native_game_speed != 100;
	Snapshot.CompanyMoney = SharedState->company_money;
	Snapshot.CompanyLoan = SharedState->company_loan;
	if (Snapshot.bCompanyValid)
	{
		Snapshot.NativeCompanyName = UTF8_TO_TCHAR(SharedState->native_company_name);
		Snapshot.NativePresidentName = UTF8_TO_TCHAR(SharedState->native_president_name);
	}
	if (Snapshot.Status == Ttd3dBridge::Status::MapOverviewReady)
	{
		Snapshot.MapOverview.SetNumUninitialized(MapOverviewCount);
		if (MapOverviewCount > 0) FMemory::Memcpy(Snapshot.MapOverview.GetData(), SharedState->map_overview,
			MapOverviewCount * sizeof(Ttd3dBridge::MapOverviewRecord));
	}
	const uint32 FinanceYearCount = FMath::Min(SharedState->finance_year_count, Ttd3dBridge::FINANCE_YEAR_COUNT);
	Snapshot.FinanceYears.SetNumUninitialized(FinanceYearCount);
	if (FinanceYearCount > 0)
	{
		FMemory::Memcpy(Snapshot.FinanceYears.GetData(), SharedState->finance_years,
			FinanceYearCount * sizeof(Ttd3dBridge::CompanyFinanceYearRecord));
	}
	const uint32 SubsidyCount = SharedState->subsidy_count;
	if (SubsidyCount > Ttd3dBridge::MAX_SUBSIDIES || SharedState->subsidies_truncated > 1 ||
		SharedState->subsidy_total_count < SubsidyCount)
	{
		OutstandingSequence = 0;
		OutstandingKind = Ttd3dBridge::RequestKind::None;
		ReleaseRequestMutex();
		return false;
	}
	Snapshot.SubsidiesTotalCount = SharedState->subsidy_total_count;
	Snapshot.bSubsidiesTruncated = SharedState->subsidies_truncated != 0;
	Snapshot.Subsidies.SetNumUninitialized(SubsidyCount);
	if (SubsidyCount > 0)
		FMemory::Memcpy(Snapshot.Subsidies.GetData(), SharedState->subsidies,
			SubsidyCount * sizeof(Ttd3dBridge::SubsidyRecord));
	Snapshot.bVehiclesTruncated = SharedState->vehicles_truncated != 0;
	Snapshot.bStationCargoTruncated = SharedState->station_cargo_truncated != 0;
	Snapshot.bVehicleDetailsTruncated = SharedState->vehicle_details_truncated != 0;
	Snapshot.bGroupsTruncated = OutstandingKind == Ttd3dBridge::RequestKind::FleetSnapshot && SharedState->groups_truncated != 0;
	Snapshot.bAutoReplaceRulesTruncated = OutstandingKind == Ttd3dBridge::RequestKind::FleetSnapshot && SharedState->autoreplace_rules_truncated != 0;
	Snapshot.bVehicleOrdersTruncated = SharedState->vehicle_orders_truncated != 0;
	Snapshot.bEnginesTruncated = SharedState->engines_truncated != 0;
	Snapshot.bAirportsTruncated = SharedState->airports_truncated != 0;
	Snapshot.Tiles.SetNumUninitialized(TileCount);
	Snapshot.Vehicles.SetNumUninitialized(VehicleCount);
	Snapshot.Entities.SetNumUninitialized(EntityCount);
	Snapshot.StationCargo.SetNumUninitialized(StationCargoCount);
	Snapshot.VehicleDetails.SetNumUninitialized(VehicleDetailCount);
	Snapshot.Groups.SetNumUninitialized(GroupCount);
	Snapshot.AutoReplaceRules.SetNumUninitialized(AutoReplaceRuleCount);
	Snapshot.VehicleOrders.SetNumUninitialized(VehicleOrderCount);
	Snapshot.Engines.SetNumUninitialized(EngineCount);
	Snapshot.Cargos.SetNumUninitialized(CargoCount);
	Snapshot.Airports.SetNumUninitialized(AirportCount);
	Snapshot.RailTypes.SetNumUninitialized(RailTypeCount);
	Snapshot.RoadTypes.SetNumUninitialized(RoadTypeCount);
	Snapshot.bRoadTypesTruncated = SharedState->road_types_truncated != 0;
	Snapshot.bRailTypesTruncated = SharedState->rail_types_truncated != 0;
	Snapshot.HighScores.SetNumUninitialized(HighScoreCount);
	Snapshot.News.SetNumUninitialized(NewsCount);
	if (TileCount > 0)
	{
		FMemory::Memcpy(Snapshot.Tiles.GetData(), SharedState->tiles, TileCount * sizeof(Ttd3dBridge::TileRecord));
	}
	if (VehicleCount > 0)
	{
		FMemory::Memcpy(Snapshot.Vehicles.GetData(), SharedState->vehicles, VehicleCount * sizeof(Ttd3dBridge::VehicleRecord));
	}
	if (EntityCount > 0)
	{
		FMemory::Memcpy(Snapshot.Entities.GetData(), SharedState->entities, EntityCount * sizeof(Ttd3dBridge::NativeEntityRecord));
	}
	if (StationCargoCount > 0)
	{
		FMemory::Memcpy(Snapshot.StationCargo.GetData(), SharedState->station_cargo, StationCargoCount * sizeof(Ttd3dBridge::StationCargoRecord));
	}
	if (VehicleDetailCount > 0)
	{
		FMemory::Memcpy(Snapshot.VehicleDetails.GetData(), SharedState->vehicle_details, VehicleDetailCount * sizeof(Ttd3dBridge::VehicleDetailRecord));
	}
	if (GroupCount > 0)
	{
		FMemory::Memcpy(Snapshot.Groups.GetData(), SharedState->groups, GroupCount * sizeof(Ttd3dBridge::GroupRecord));
	}
	if (AutoReplaceRuleCount > 0)
	{
		FMemory::Memcpy(Snapshot.AutoReplaceRules.GetData(), SharedState->autoreplace_rules,
			AutoReplaceRuleCount * sizeof(Ttd3dBridge::AutoReplaceRuleRecord));
	}
	if (VehicleOrderCount > 0)
	{
		FMemory::Memcpy(Snapshot.VehicleOrders.GetData(), SharedState->vehicle_orders, VehicleOrderCount * sizeof(Ttd3dBridge::VehicleOrderRecord));
	}
	if (EngineCount > 0)
	{
		FMemory::Memcpy(Snapshot.Engines.GetData(), SharedState->engines, EngineCount * sizeof(Ttd3dBridge::EngineRecord));
	}
	if (CargoCount > 0)
	{
		FMemory::Memcpy(Snapshot.Cargos.GetData(), SharedState->cargos, CargoCount * sizeof(Ttd3dBridge::CargoRecord));
	}
	if (AirportCount > 0)
	{
		FMemory::Memcpy(Snapshot.Airports.GetData(), SharedState->airports, AirportCount * sizeof(Ttd3dBridge::AirportRecord));
	}
	if (RailTypeCount > 0)
	{
		FMemory::Memcpy(Snapshot.RailTypes.GetData(), SharedState->rail_types, RailTypeCount * sizeof(Ttd3dBridge::RailTypeRecord));
	}
	if (RoadTypeCount > 0)
	{
		FMemory::Memcpy(Snapshot.RoadTypes.GetData(), SharedState->road_types, RoadTypeCount * sizeof(Ttd3dBridge::RoadTypeRecord));
	}
	Snapshot.IndustryTypes.SetNumUninitialized(IndustryTypeCount);
	if (IndustryTypeCount > 0)
	{
		FMemory::Memcpy(Snapshot.IndustryTypes.GetData(), SharedState->industry_types, IndustryTypeCount * sizeof(Ttd3dBridge::IndustryTypeRecord));
	}
	Snapshot.ObjectSpecsTotalCount = SharedState->object_spec_total_count;
	Snapshot.ObjectSpecsAvailableCount = SharedState->object_spec_available_count;
	Snapshot.ObjectSpecsOffset = SharedState->object_spec_offset;
	Snapshot.bObjectSpecsTruncated = SharedState->object_specs_truncated != 0;
	Snapshot.ObjectSpecs.SetNumUninitialized(ObjectSpecCount);
	if (ObjectSpecCount > 0)
	{
		FMemory::Memcpy(Snapshot.ObjectSpecs.GetData(), SharedState->object_specs, ObjectSpecCount * sizeof(Ttd3dBridge::ObjectSpecRecord));
	}
	if (HighScoreCount > 0)
	{
		FMemory::Memcpy(Snapshot.HighScores.GetData(), SharedState->highscores,
			HighScoreCount * sizeof(Ttd3dBridge::HighScoreRecord));
	}
	if (NewsCount > 0)
	{
		FMemory::Memcpy(Snapshot.News.GetData(), SharedState->news, NewsCount * sizeof(Ttd3dBridge::NewsRecord));
	}
	if (std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire) != ResponseSequence)
	{
		OutstandingSequence = 0;
		OutstandingKind = Ttd3dBridge::RequestKind::None;
		ReleaseRequestMutex();
		return false;
	}

	OutSnapshot = MoveTemp(Snapshot);
	OutstandingSequence = 0;
	OutstandingKind = Ttd3dBridge::RequestKind::None;
	OutstandingTownCatchmentId = UINT32_MAX;
	ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeSavegames(TArray<FTtdOpenTTDSavegame>& OutSavegames, uint8& OutFileType,
	uint32& OutOffset, uint32& OutTotalCount, FString& OutDirectory)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 ||
		(OutstandingKind != Ttd3dBridge::RequestKind::ListSavegames && OutstandingKind != Ttd3dBridge::RequestKind::BrowseFileDirectory))
	{
		return false;
	}
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence || SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::SavegamesReady))
	{
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->savegame_count > Ttd3dBridge::MAX_SAVEGAMES)
	{
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
		OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		return false;
	}
	const char* DirectoryEnd = static_cast<const char*>(std::memchr(SharedState->savegame_directory, '\0', sizeof(SharedState->savegame_directory)));
	if (DirectoryEnd == nullptr || DirectoryEnd == SharedState->savegame_directory)
	{
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
		OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		return false;
	}
	FUTF8ToTCHAR DirectoryText(SharedState->savegame_directory, static_cast<int32>(DirectoryEnd - SharedState->savegame_directory));
	TArray<FTtdOpenTTDSavegame> Savegames;
	const uint8 FileType = static_cast<uint8>(SharedState->request_argument);
	Savegames.Reserve(static_cast<int32>(SharedState->savegame_count));
	for (uint32 Index = 0; Index < SharedState->savegame_count; ++Index)
	{
		const Ttd3dBridge::SavegameRecord& Record = SharedState->savegames[Index];
		const char* NameEnd = static_cast<const char*>(std::memchr(Record.name, '\0', sizeof(Record.name)));
		if (NameEnd == nullptr || NameEnd == Record.name) continue;
		FTtdOpenTTDSavegame Savegame;
		FUTF8ToTCHAR Name(Record.name, static_cast<int32>(NameEnd - Record.name));
		Savegame.Name = FString(Name.Length(), Name.Get());
		Savegame.ModifiedTime = Record.modified_time;
		Savegames.Add(MoveTemp(Savegame));
	}
	if (std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire) != ResponseSequence)
	{
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
		OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		return false;
	}
	OutSavegames = MoveTemp(Savegames);
	OutFileType = FileType;
	OutOffset = SharedState->savegame_offset;
	OutTotalCount = SharedState->savegame_total_count;
	OutDirectory = FString(DirectoryText.Length(), DirectoryText.Get());
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
	OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeFileLoadCheck(FTtdOpenTTDLoadCheck& OutCheck)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::CheckNamedLoad) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 10.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	const auto ReadUtf8 = [](const char* Buffer, size_t Capacity, FString& Out) -> bool {
		const char* End = static_cast<const char*>(std::memchr(Buffer, '\0', Capacity));
		if (End == nullptr) return false;
		FUTF8ToTCHAR Text(Buffer, static_cast<int32>(End - Buffer));
		Out = FString(Text.Length(), Text.Get());
		return true;
	};
	FTtdOpenTTDLoadCheck Check;
	const bool FieldsValid = SharedState->status == static_cast<uint32>(Ttd3dBridge::Status::FileLoadCheckReady) &&
		SharedState->load_check_file_type <= 1 && SharedState->load_check_valid <= 1 &&
		SharedState->load_check_checkable <= 1 && SharedState->load_check_allowed <= 1 &&
		SharedState->load_check_landscape <= 3 && SharedState->load_check_grf_compatibility <= 2 &&
		ReadUtf8(SharedState->load_check_name, sizeof(SharedState->load_check_name), Check.Name) &&
		ReadUtf8(SharedState->load_check_directory, sizeof(SharedState->load_check_directory), Check.Directory) &&
		ReadUtf8(SharedState->load_check_error, sizeof(SharedState->load_check_error), Check.Error);
	if (FieldsValid) {
		FString RequestName, RequestDirectory;
		const bool RequestValid = ReadUtf8(SharedState->request_filename, sizeof(SharedState->request_filename), RequestName) &&
			ReadUtf8(SharedState->request_file_directory, sizeof(SharedState->request_file_directory), RequestDirectory);
		Check.FileType = static_cast<uint8>(SharedState->load_check_file_type);
		Check.bValid = SharedState->load_check_valid != 0;
		Check.bCheckable = SharedState->load_check_checkable != 0;
		Check.bAllowed = RequestValid && SharedState->request_argument == SharedState->load_check_file_type &&
			Check.Name == RequestName && Check.Directory == RequestDirectory && SharedState->load_check_allowed != 0;
		Check.MapWidth = SharedState->load_check_map_width;
		Check.MapHeight = SharedState->load_check_map_height;
		Check.StartingYear = SharedState->load_check_starting_year;
		Check.Landscape = SharedState->load_check_landscape;
		Check.GrfCompatibility = SharedState->load_check_grf_compatibility;
		Check.GrfCount = SharedState->load_check_grf_count;
	}
	if (std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire) != ResponseSequence) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
		OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		return false;
	}
	OutCheck = MoveTemp(Check);
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
	OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeScenarioPreview(FTtdOpenTTDScenarioPreview& OutPreview)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::PreviewScenario) return false;
	if (!IsConnected()) { Disconnect(); return false; }

	auto FinishTerminal = [&](const TCHAR* Error) {
		OutPreview = {};
		OutPreview.bValid = false;
		OutPreview.Error = Error;
		OutstandingSequence = 0;
		OutstandingKind = Ttd3dBridge::RequestKind::None;
		OutstandingSinceSeconds = 0.0;
		ReleaseRequestMutex();
		return true; // terminal: actor clears pending so retry is possible
	};

	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	const bool bResponseMatches = ResponseSequence == OutstandingSequence;
	// Do not read shared status or payload until the response sequence matches.
	const bool bStatusOk = bResponseMatches &&
		SharedState->status == static_cast<uint32>(Ttd3dBridge::Status::ScenarioPreviewReady);
	const char* ErrorEnd = bResponseMatches
		? static_cast<const char*>(std::memchr(SharedState->scenario_preview_error, '\0', sizeof(SharedState->scenario_preview_error)))
		: nullptr;
	const bool bStringOk = ErrorEnd != nullptr;
	const double Elapsed = FPlatformTime::Seconds() - OutstandingSinceSeconds;
	using ttd3d::presentation::DecideScenarioPreview;
	using ttd3d::presentation::ScenarioPreviewDecision;
	switch (DecideScenarioPreview(Elapsed, bResponseMatches, bStatusOk, bStringOk)) {
		case ScenarioPreviewDecision::StillWaiting:
			return false;
		case ScenarioPreviewDecision::TerminalTimeout:
			return FinishTerminal(TEXT("Scenario preview timed out. Select the scenario again to retry."));
		case ScenarioPreviewDecision::TerminalInvalid:
			return FinishTerminal(TEXT("Scenario preview returned an invalid status. Select the scenario again to retry."));
		case ScenarioPreviewDecision::TerminalMalformed:
			return FinishTerminal(TEXT("Scenario preview response was malformed. Select the scenario again to retry."));
		case ScenarioPreviewDecision::Ready:
			break;
	}
	OutPreview = {};
	OutPreview.bValid = SharedState->scenario_preview_valid != 0;
	OutPreview.bCheckable = SharedState->scenario_preview_checkable != 0;
	OutPreview.MapWidth = SharedState->scenario_preview_map_width;
	OutPreview.MapHeight = SharedState->scenario_preview_map_height;
	OutPreview.StartingYear = SharedState->scenario_preview_starting_year;
	OutPreview.Landscape = SharedState->scenario_preview_landscape;
	OutPreview.GrfCompatibility = SharedState->scenario_preview_grf_compatibility;
	OutPreview.GrfCount = SharedState->scenario_preview_grf_count;
	FUTF8ToTCHAR ErrorText(SharedState->scenario_preview_error, static_cast<int32>(ErrorEnd - SharedState->scenario_preview_error));
	OutPreview.Error = FString(ErrorText.Length(), ErrorText.Get());
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
	OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeScriptCatalog(FTtdOpenTTDScriptCatalog& OutCatalog)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::ListScriptCatalog) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) { OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; OutstandingSinceSeconds = 0.0; ReleaseRequestMutex(); }
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::ScriptCatalogReady) ||
		SharedState->script_count > Ttd3dBridge::MAX_SCRIPT_RECORDS || SharedState->script_kind > 1 ||
		SharedState->script_offset != SharedState->request_width ||
		SharedState->script_kind != SharedState->request_argument ||
		SharedState->script_slot != (SharedState->script_kind == 1 ? 0 : SharedState->request_x)) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		return false;
	}
	for (uint32 Index = 0; Index < SharedState->script_count; ++Index) {
		const auto& Record = SharedState->scripts[Index];
		if (std::memchr(Record.name, '\0', sizeof(Record.name)) == nullptr ||
			std::memchr(Record.author, '\0', sizeof(Record.author)) == nullptr ||
			std::memchr(Record.description, '\0', sizeof(Record.description)) == nullptr || Record.selected > 1) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
			return false;
		}
	}
	OutCatalog.Records.SetNumUninitialized(SharedState->script_count);
	if (SharedState->script_count > 0) FMemory::Memcpy(OutCatalog.Records.GetData(), SharedState->scripts, SharedState->script_count * sizeof(Ttd3dBridge::ScriptRecord));
	OutCatalog.TotalCount = SharedState->script_total_count;
	OutCatalog.Offset = SharedState->script_offset;
	OutCatalog.Kind = static_cast<uint8>(SharedState->script_kind);
	OutCatalog.CompanySlot = SharedState->script_slot;
	if (std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire) != ResponseSequence) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		return false;
	}
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeScriptSettings(FTtdOpenTTDScriptSettings& OutSettings)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::ListScriptSettings) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) { OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; OutstandingSinceSeconds = 0.0; ReleaseRequestMutex(); }
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::ScriptSettingsReady) ||
		SharedState->script_settings_count > Ttd3dBridge::MAX_SCRIPT_SETTINGS || SharedState->script_kind > 1 ||
		SharedState->script_settings_offset != SharedState->request_width ||
		SharedState->script_kind != SharedState->request_argument ||
		SharedState->script_slot != (SharedState->script_kind == 1 ? 0 : SharedState->request_x)) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		return false;
	}
	for (uint32 Index = 0; Index < SharedState->script_settings_count; ++Index) {
		const auto& Record = SharedState->script_settings[Index];
		if (std::memchr(Record.name, '\0', sizeof(Record.name)) == nullptr ||
			std::memchr(Record.description, '\0', sizeof(Record.description)) == nullptr || Record.minimum > Record.maximum || Record.flags > 7) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
			return false;
		}
	}
	OutSettings.Records.SetNumUninitialized(SharedState->script_settings_count);
	if (SharedState->script_settings_count > 0) FMemory::Memcpy(OutSettings.Records.GetData(), SharedState->script_settings,
		SharedState->script_settings_count * sizeof(Ttd3dBridge::ScriptSettingRecord));
	OutSettings.TotalCount = SharedState->script_settings_total_count;
	OutSettings.Offset = SharedState->script_settings_offset;
	OutSettings.Kind = static_cast<uint8>(SharedState->script_kind);
	OutSettings.CompanySlot = SharedState->script_slot;
	if (std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire) != ResponseSequence) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		return false;
	}
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeBridgeCandidates(FTtdOpenTTDBridgeCandidates& OutCandidates)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::QueryBridgeCandidates) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds <= 8.0) return false;
		OutCandidates = {};
		OutCandidates.bTimedOut = true;
		OutCandidates.Sequence = OutstandingSequence;
		OutCandidates.ExpectedMapGeneration = SharedState->request_expected_map_generation;
		OutstandingSequence = 0;
		OutstandingKind = Ttd3dBridge::RequestKind::None;
		OutstandingSinceSeconds = 0.0;
		ReleaseRequestMutex();
		return true;
	}

	OutCandidates = {};
	OutCandidates.Sequence = OutstandingSequence;
	OutCandidates.ExpectedMapGeneration = SharedState->request_expected_map_generation;
	OutCandidates.ResponseMapGeneration = SharedState->map_generation;
	OutCandidates.bSucceeded = SharedState->command_result != 0;
	OutCandidates.ErrorStringId = SharedState->command_error;
	OutCandidates.ExtraErrorStringId = SharedState->command_extra_error;
	OutCandidates.Cost = SharedState->command_cost;
	const bool bErrorTextTerminated = std::memchr(SharedState->command_error_text, '\0', sizeof(SharedState->command_error_text)) != nullptr;
	const bool bExtraErrorTextTerminated = std::memchr(SharedState->command_extra_error_text, '\0', sizeof(SharedState->command_extra_error_text)) != nullptr;
	bool bValid = SharedState->status == static_cast<uint32>(Ttd3dBridge::Status::BridgeCandidatesReady) &&
		SharedState->bridge_candidate_count <= Ttd3dBridge::MAX_BRIDGE_CANDIDATES &&
		SharedState->bridge_candidate_reserved == 0 && bErrorTextTerminated && bExtraErrorTextTerminated;
	TSet<uint8> SeenTypes;
	for (uint32 Index = 0; bValid && Index < SharedState->bridge_candidate_count; ++Index)
	{
		const Ttd3dBridge::BridgeCandidateRecord& Candidate = SharedState->bridge_candidates[Index];
		bValid = Candidate.bridge_type < Ttd3dBridge::MAX_BRIDGE_CANDIDATES &&
			(Candidate.flags & ~Ttd3dBridge::BRIDGE_CANDIDATE_SHOW_COST) == 0 &&
			Candidate.reserved[0] == 0 && Candidate.reserved[1] == 0 && Candidate.reserved[2] == 0 && Candidate.reserved[3] == 0 &&
			std::memchr(Candidate.name, '\0', sizeof(Candidate.name)) != nullptr &&
			std::memchr(Candidate.display_text, '\0', sizeof(Candidate.display_text)) != nullptr &&
			!SeenTypes.Contains(Candidate.bridge_type);
		if (bValid) {
			SeenTypes.Add(Candidate.bridge_type);
			OutCandidates.Candidates.Add(Candidate);
		}
	}
	if (bErrorTextTerminated) OutCandidates.ErrorMessage = UTF8_TO_TCHAR(SharedState->command_error_text);
	if (bExtraErrorTextTerminated) OutCandidates.ExtraErrorMessage = UTF8_TO_TCHAR(SharedState->command_extra_error_text);
	if (!bValid) {
		OutCandidates.bSucceeded = false;
		OutCandidates.Candidates.Reset();
		OutCandidates.ErrorMessage = TEXT("OpenTTD returned invalid bridge choices. Retry the bridge selection.");
	}
	if (std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire) != ResponseSequence) {
		OutCandidates = {};
		OutCandidates.bSucceeded = false;
		OutCandidates.ErrorMessage = TEXT("The bridge choices changed before they could be read. Retry the selection.");
	}
	OutstandingSequence = 0;
	OutstandingKind = Ttd3dBridge::RequestKind::None;
	OutstandingSinceSeconds = 0.0;
	ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeCommand(FTtdOpenTTDCommandResult& OutResult)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 ||
		OutstandingKind == Ttd3dBridge::RequestKind::QueryVehicleService ||
		OutstandingKind == Ttd3dBridge::RequestKind::QueryBridgeCandidates ||
		OutstandingKind == Ttd3dBridge::RequestKind::PreviewScenario ||
		OutstandingKind == Ttd3dBridge::RequestKind::CheckNamedLoad ||
		OutstandingKind == Ttd3dBridge::RequestKind::RegionSnapshot ||
		OutstandingKind == Ttd3dBridge::RequestKind::FleetSnapshot)
	{
		return false;
	}
	if (!IsConnected()) { Disconnect(); return false; }

	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence || SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::CommandComplete))
	{
		if (Ttd3dNativeCommandShouldExpire(OutstandingKind,
			FPlatformTime::Seconds() - OutstandingSinceSeconds, false)) {
			TimedOutFastForwardCommand.Record(OutstandingKind, OutstandingSequence, ConnectedServerEpoch);
			OutstandingVehicleService = {};
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}

	OutResult.bSucceeded = SharedState->command_result != 0;
	OutResult.Sequence = OutstandingSequence;
	OutResult.Kind = OutstandingKind;
	if (OutstandingKind == Ttd3dBridge::RequestKind::BuildDock &&
			(SharedState->request_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0) {
		OutResult.DockQuoteFootprint = SharedState->command_sign_id;
		OutResult.MapGeneration = SharedState->map_generation;
	}
	if (OutstandingKind == Ttd3dBridge::RequestKind::ChangeServiceInterval)
	{
		OutResult.ServiceTarget = OutstandingVehicleService;
		OutResult.VehicleId = Ttd3dNativeCommandTargetEntityId(OutstandingKind, SharedState->request_x,
			SharedState->request_station_id, SharedState->request_argument);
		OutResult.TargetEntityId = OutResult.VehicleId;
		OutResult.MapGeneration = OutstandingVehicleService.MapGeneration;
		if (OutResult.VehicleId != OutstandingVehicleService.VehicleId ||
			SharedState->map_generation != OutstandingVehicleService.MapGeneration ||
			SharedState->local_company != OutstandingVehicleService.Company)
			OutResult.ServiceTarget = {};
	}
	if (OutstandingKind == Ttd3dBridge::RequestKind::PlaceMapSign || OutstandingKind == Ttd3dBridge::RequestKind::RenameMapSign)
	{
		OutResult.MapGeneration = SharedState->map_generation;
		OutResult.MapSignRevision = SharedState->sign_revision;
		OutResult.TargetEntityId = OutstandingKind == Ttd3dBridge::RequestKind::PlaceMapSign
			? SharedState->command_sign_id : static_cast<uint32>(SharedState->request_x);
	}
	if (OutstandingKind == Ttd3dBridge::RequestKind::SetNativeGameOption && SharedState->request_argument == 5) {
		const size_t NameLength = strnlen(SharedState->request_game_option_name, sizeof(SharedState->request_game_option_name));
		if (NameLength < sizeof(SharedState->request_game_option_name)) {
			OutResult.bStringGameOption = true;
			OutResult.bStringGameOptionResetToDefault = SharedState->request_x == 1;
			OutResult.StringGameOptionName = UTF8_TO_TCHAR(SharedState->request_game_option_name);
		}
	}
	if (OutstandingKind == Ttd3dBridge::RequestKind::SelectScript || OutstandingKind == Ttd3dBridge::RequestKind::SetScriptSetting) {
		OutResult.ScriptKind = static_cast<uint8>(SharedState->request_argument & 1u);
		OutResult.ScriptSlot = static_cast<uint8>(SharedState->request_x);
	}
	if (OutstandingKind == Ttd3dBridge::RequestKind::ReplaceVehicle ||
		OutstandingKind == Ttd3dBridge::RequestKind::ReplaceDepotVehicles)
		OutResult.VehicleId = SharedState->request_x >= 0 ? static_cast<uint32>(SharedState->request_x) : UINT32_MAX;
	if (OutstandingKind == Ttd3dBridge::RequestKind::DoTownAction ||
		OutstandingKind == Ttd3dBridge::RequestKind::RenameTown ||
		OutstandingKind == Ttd3dBridge::RequestKind::RenameWaypoint ||
		OutstandingKind == Ttd3dBridge::RequestKind::ExpandTown ||
		OutstandingKind == Ttd3dBridge::RequestKind::DeleteTown)
	{
		OutResult.TargetEntityId = Ttd3dNativeCommandTargetEntityId(OutstandingKind, SharedState->request_x,
			SharedState->request_station_id);
	}
	if (OutstandingKind == Ttd3dBridge::RequestKind::DoTownAction)
	{
		OutResult.ActionIndex = static_cast<uint8>(SharedState->request_argument & 0xFFu);
	}
	if (OutstandingKind == Ttd3dBridge::RequestKind::BuildCanalLine) {
		const uint8 WaterKind = static_cast<uint8>((SharedState->request_argument >> 2) & 0x03u);
		OutResult.NativeWaterClass = WaterKind == 0 ? 1 : WaterKind == 1 ? 0 : 2;
	}
	OutResult.bQuoteOnly = (OutstandingKind == Ttd3dBridge::RequestKind::EstimateLevelLand) || ((OutstandingKind == Ttd3dBridge::RequestKind::BuildSingleRail || OutstandingKind == Ttd3dBridge::RequestKind::BuildSingleRoad || OutstandingKind == Ttd3dBridge::RequestKind::BuildRailStation || OutstandingKind == Ttd3dBridge::RequestKind::BuildAirport || OutstandingKind == Ttd3dBridge::RequestKind::BuildRailDepot || OutstandingKind == Ttd3dBridge::RequestKind::BuildRoadDepot || OutstandingKind == Ttd3dBridge::RequestKind::BuildRoadStop || OutstandingKind == Ttd3dBridge::RequestKind::BuildDock || OutstandingKind == Ttd3dBridge::RequestKind::BuildShipDepot || OutstandingKind == Ttd3dBridge::RequestKind::BuildTunnel || OutstandingKind == Ttd3dBridge::RequestKind::BuildBridge || OutstandingKind == Ttd3dBridge::RequestKind::BuildSignal || OutstandingKind == Ttd3dBridge::RequestKind::RemoveSignal || OutstandingKind == Ttd3dBridge::RequestKind::BuildSignalLine || OutstandingKind == Ttd3dBridge::RequestKind::RemoveSignalLine || OutstandingKind == Ttd3dBridge::RequestKind::ReplaceVehicle || OutstandingKind == Ttd3dBridge::RequestKind::ReplaceDepotVehicles || OutstandingKind == Ttd3dBridge::RequestKind::DoTownAction) && (SharedState->request_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0) ||
		((OutstandingKind == Ttd3dBridge::RequestKind::BuyLandArea || OutstandingKind == Ttd3dBridge::RequestKind::BuildCanalLine) && (SharedState->request_argument & 2u) != 0) ||
		(OutstandingKind == Ttd3dBridge::RequestKind::BuildRailWaypoint && (SharedState->request_argument & 0x80u) != 0) ||
		OutstandingKind == Ttd3dBridge::RequestKind::QueryRailWaypointCost ||
		OutstandingKind == Ttd3dBridge::RequestKind::QueryConvertRailCost ||
		OutstandingKind == Ttd3dBridge::RequestKind::QueryConvertRoadCost ||
		(OutstandingKind == Ttd3dBridge::RequestKind::BuildLock && (SharedState->request_argument & 1u) != 0) ||
		(OutstandingKind == Ttd3dBridge::RequestKind::PlantTreeArea && (SharedState->request_argument & 0x200u) != 0);
	OutResult.Cost = SharedState->command_cost;
	OutResult.ErrorStringId = SharedState->command_error;
	OutResult.ExtraErrorStringId = SharedState->command_extra_error;
	OutResult.ErrorMessage = UTF8_TO_TCHAR(SharedState->command_error_text);
	OutResult.ExtraErrorMessage = UTF8_TO_TCHAR(SharedState->command_extra_error_text);
	if (OutstandingKind == Ttd3dBridge::RequestKind::QueryBridgeSpec)
	{
		OutResult.BridgeSpec.Name = OutResult.ErrorMessage;
		OutResult.BridgeSpec.SpeedKmh = static_cast<uint32>(FMath::Max<int64>(0, OutResult.Cost));
		OutResult.BridgeSpec.AvailabilityYear = OutResult.ErrorStringId;
		OutResult.BridgeSpec.MinLength = static_cast<uint16>(SharedState->request_width & 0xFFFFu);
		OutResult.BridgeSpec.MaxLength = static_cast<uint16>(SharedState->request_width >> 16);
		OutResult.BridgeSpec.bAvailable = SharedState->request_height != 0;
	}
	OutstandingSequence = 0;
	OutstandingKind = Ttd3dBridge::RequestKind::None;
	OutstandingVehicleService = {};
	ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeTimedOutCommand(Ttd3dBridge::RequestKind& OutKind,
	int32& OutSequence, uint32& OutServerEpoch)
{
	return TimedOutFastForwardCommand.Consume(OutKind, OutSequence, OutServerEpoch);
}

bool FTtdOpenTTDClient::TryConsumeRefitOptions(uint32& OutVehicleId, TArray<Ttd3dBridge::RefitOptionRecord>& OutOptions)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::ListRefitOptions) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::RefitOptionsReady) ||
		SharedState->refit_option_count > Ttd3dBridge::MAX_REFIT_OPTIONS) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	OutVehicleId = SharedState->refit_options_vehicle_id;
	OutOptions.SetNumUninitialized(SharedState->refit_option_count);
	if (SharedState->refit_option_count > 0) FMemory::Memcpy(OutOptions.GetData(), SharedState->refit_options,
		SharedState->refit_option_count * sizeof(Ttd3dBridge::RefitOptionRecord));
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeAutoReplaceCandidates(uint32& OutFromEngineId, FString& OutFromEngineName,
	TArray<uint16>& OutCandidates, bool& bOutTruncated)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::ListAutoReplaceCandidates) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::AutoReplaceCandidatesReady) ||
		SharedState->autoreplace_candidate_count > Ttd3dBridge::MAX_AUTOREPLACE_CANDIDATES) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	OutFromEngineId = SharedState->autoreplace_candidate_from_engine;
	OutFromEngineName = UTF8_TO_TCHAR(SharedState->autoreplace_candidate_source_name);
	OutCandidates.SetNumUninitialized(SharedState->autoreplace_candidate_count);
	if (SharedState->autoreplace_candidate_count > 0) FMemory::Memcpy(OutCandidates.GetData(), SharedState->autoreplace_candidates,
		SharedState->autoreplace_candidate_count * sizeof(uint16));
	bOutTruncated = SharedState->autoreplace_candidates_truncated != 0;
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeEntityDirectory(uint32& OutTotalCount, uint32& OutOffset, TArray<Ttd3dBridge::NativeEntityRecord>& OutEntities)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::ListEntities) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::EntityDirectoryReady) ||
		SharedState->entity_count > Ttd3dBridge::MAX_REGION_ENTITIES) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	OutTotalCount = SharedState->entity_directory_total_count;
	OutOffset = SharedState->entity_directory_offset;
	OutEntities.SetNumUninitialized(SharedState->entity_count);
	if (SharedState->entity_count > 0) FMemory::Memcpy(OutEntities.GetData(), SharedState->entities,
		SharedState->entity_count * sizeof(Ttd3dBridge::NativeEntityRecord));
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeRailStationJoinCandidates(bool& bOutPlacementValid, bool& bOutMapChanged,
	TArray<Ttd3dBridge::NativeEntityRecord>& OutCandidates)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::QueryRailStationJoinCandidates) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::RailStationJoinCandidatesReady) ||
		SharedState->entity_count > Ttd3dBridge::MAX_REGION_ENTITIES) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	bOutPlacementValid = SharedState->command_result != 0;
	bOutMapChanged = SharedState->command_error == Ttd3dBridge::RAIL_STATION_MAP_CHANGED;
	OutCandidates.SetNumUninitialized(SharedState->entity_count);
	if (SharedState->entity_count > 0) FMemory::Memcpy(OutCandidates.GetData(), SharedState->entities,
		SharedState->entity_count * sizeof(Ttd3dBridge::NativeEntityRecord));
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeMapSignPage(FTtdOpenTTDMapSignPage& OutPage)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::ListMapSigns) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 Response = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (Response != OutstandingSequence && FPlatformTime::Seconds() - OutstandingSinceSeconds <= 5.0) return false;

	OutPage = {};
	if (Response == OutstandingSequence)
	{
		OutPage.MapGeneration = SharedState->map_generation;
		OutPage.Revision = SharedState->sign_revision;
		OutPage.NextCursor = SharedState->sign_next_cursor;
		OutPage.bValid = SharedState->status == static_cast<uint32>(Ttd3dBridge::Status::MapSignsReady) &&
			SharedState->sign_count <= Ttd3dBridge::MAX_MAP_SIGN_PAGE_RECORDS && OutPage.Revision != 0 &&
			OutPage.MapGeneration == SharedState->request_expected_map_generation &&
			(OutPage.NextCursor == Ttd3dBridge::MAP_SIGN_NONE ||
				(SharedState->sign_count != 0 && OutPage.NextCursor > static_cast<uint32>(SharedState->request_x)));
		if (OutPage.bValid) OutPage.Records.Append(SharedState->signs, SharedState->sign_count);
	}
	OutstandingSequence = 0;
	OutstandingKind = Ttd3dBridge::RequestKind::None;
	OutstandingSinceSeconds = 0.0;
	ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeTownDetail(Ttd3dBridge::TownDetailRecord& OutDetail)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::QueryTownDetail) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::TownDetailReady) ||
		SharedState->town_detail.supplied_count > Ttd3dBridge::MAX_TOWN_SUPPLIED_CARGOS ||
		SharedState->town_detail.goal_count > Ttd3dBridge::MAX_TOWN_CARGO_GOALS ||
		SharedState->town_detail.rating_count > Ttd3dBridge::MAX_TOWN_COMPANY_RATINGS ||
		SharedState->town_detail.action_count > Ttd3dBridge::MAX_TOWN_ACTIONS) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	for (uint32 CargoIndex = 0; CargoIndex < SharedState->town_detail.supplied_count; ++CargoIndex) {
		if (SharedState->town_detail.supplied[CargoIndex].history_count > Ttd3dBridge::MAX_CARGO_HISTORY_MONTHS) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
		}
	}
	FMemory::Memcpy(&OutDetail, &SharedState->town_detail, sizeof(Ttd3dBridge::TownDetailRecord));
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeWaypointDetail(Ttd3dBridge::WaypointDetailRecord& OutDetail,
	uint32& OutVehicleTotalCount, uint32& OutVehicleOffset, uint32& OutVehicleRevision,
	TArray<Ttd3dBridge::VehicleRecord>& OutVehicles)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 ||
		OutstandingKind != Ttd3dBridge::RequestKind::QueryWaypointDetail) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence)
	{
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0)
		{
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::WaypointDetailReady) ||
		SharedState->waypoint_vehicle_count > Ttd3dBridge::MAX_WAYPOINT_VEHICLE_PAGE ||
		SharedState->waypoint_vehicle_offset > SharedState->waypoint_vehicle_total_count ||
		SharedState->waypoint_vehicle_count > SharedState->waypoint_vehicle_total_count - SharedState->waypoint_vehicle_offset)
	{
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	FMemory::Memcpy(&OutDetail, &SharedState->waypoint_detail, sizeof(OutDetail));
	OutVehicleTotalCount = SharedState->waypoint_vehicle_total_count;
	OutVehicleOffset = SharedState->waypoint_vehicle_offset;
	OutVehicleRevision = SharedState->waypoint_vehicle_revision;
	OutVehicles.SetNumUninitialized(SharedState->waypoint_vehicle_count);
	if (SharedState->waypoint_vehicle_count > 0)
		FMemory::Memcpy(OutVehicles.GetData(), SharedState->waypoint_vehicles,
			SharedState->waypoint_vehicle_count * sizeof(Ttd3dBridge::VehicleRecord));
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeVehicleService(Ttd3dBridge::VehicleServiceRecord& OutRecord,
	TtdNativeVehicleService::FTarget& OutTarget, int32& OutSequence)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (!OutstandingSequence || OutstandingKind != Ttd3dBridge::RequestKind::QueryVehicleService) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 Sequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (Sequence != OutstandingSequence && FPlatformTime::Seconds() - OutstandingSinceSeconds <= 5.0) return false;

	OutTarget = OutstandingVehicleService;
	OutSequence = OutstandingSequence;
	OutRecord = {};
	if (Sequence == OutstandingSequence &&
		SharedState->status == static_cast<uint32>(Ttd3dBridge::Status::VehicleServiceReady) &&
		SharedState->request_argument == OutTarget.VehicleId &&
		SharedState->map_generation == OutTarget.MapGeneration && SharedState->local_company == OutTarget.Company &&
		ConnectedServerEpoch == OutTarget.ServerEpoch)
	{
		// A canonical empty reply means the target is gone. Timeouts and stale
		// contexts leave a zeroed record so the actor can retry without closing.
		if (SharedState->command_result != 0)
			OutRecord = SharedState->vehicle_service;
		else if (SharedState->command_error == Ttd3dBridge::INVALID_REQUEST &&
			!SharedState->vehicle_service.valid && SharedState->vehicle_service.vehicle_id == UINT32_MAX)
			OutRecord.vehicle_id = UINT32_MAX;
	}
	OutstandingSequence = 0;
	OutstandingKind = Ttd3dBridge::RequestKind::None;
	OutstandingSinceSeconds = 0.0;
	OutstandingVehicleService = {};
	ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeIndustryDetail(Ttd3dBridge::IndustryDetailRecord& OutDetail)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::QueryIndustryDetail) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::IndustryDetailReady) ||
		SharedState->industry_detail.produced_count > Ttd3dBridge::MAX_INDUSTRY_PRODUCED_CARGOS ||
		SharedState->industry_detail.accepted_count > Ttd3dBridge::MAX_INDUSTRY_ACCEPTED_CARGOS) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	for (uint32 CargoIndex = 0; CargoIndex < SharedState->industry_detail.produced_count; ++CargoIndex) {
		if (SharedState->industry_detail.produced[CargoIndex].history_count > Ttd3dBridge::MAX_CARGO_HISTORY_MONTHS) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
		}
	}
	FMemory::Memcpy(&OutDetail, &SharedState->industry_detail, sizeof(Ttd3dBridge::IndustryDetailRecord));
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeObjectSpecs(uint32& OutRegisteredCount, uint32& OutAvailableCount, uint32& OutOffset,
	bool& bOutTruncated, TArray<Ttd3dBridge::ObjectSpecRecord>& OutSpecs)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::ListObjectSpecs) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::ObjectCatalogReady) ||
		SharedState->object_spec_count > Ttd3dBridge::MAX_OBJECT_SPECS ||
		SharedState->object_spec_offset > SharedState->object_spec_available_count ||
		SharedState->object_spec_count > SharedState->object_spec_available_count - SharedState->object_spec_offset) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	OutRegisteredCount = SharedState->object_spec_total_count;
	OutAvailableCount = SharedState->object_spec_available_count;
	OutOffset = SharedState->object_spec_offset;
	bOutTruncated = SharedState->object_specs_truncated != 0;
	OutSpecs.SetNumUninitialized(SharedState->object_spec_count);
	if (SharedState->object_spec_count > 0) FMemory::Memcpy(OutSpecs.GetData(), SharedState->object_specs,
		SharedState->object_spec_count * sizeof(Ttd3dBridge::ObjectSpecRecord));
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeNewGRFCatalog(uint8& OutKind, uint32& OutTotalCount, uint32& OutOffset,
	bool& bOutTruncated, TArray<Ttd3dBridge::NewGRFRecord>& OutRecords)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::ListNewGRFs) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::NewGRFCatalogReady) ||
		SharedState->newgrf_count > Ttd3dBridge::MAX_NEWGRF_RECORDS ||
		SharedState->newgrf_catalog_kind > 1 || SharedState->newgrf_offset > SharedState->newgrf_total_count ||
		SharedState->newgrf_count > SharedState->newgrf_total_count - SharedState->newgrf_offset) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	OutKind = static_cast<uint8>(SharedState->newgrf_catalog_kind);
	OutTotalCount = SharedState->newgrf_total_count;
	OutOffset = SharedState->newgrf_offset;
	bOutTruncated = SharedState->newgrf_truncated != 0;
	OutRecords.SetNumUninitialized(SharedState->newgrf_count);
	if (SharedState->newgrf_count > 0) FMemory::Memcpy(OutRecords.GetData(), SharedState->newgrfs,
		SharedState->newgrf_count * sizeof(Ttd3dBridge::NewGRFRecord));
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeNewGRFParameters(uint32& OutGRFIndex, uint32& OutTotalCount, uint32& OutOffset,
	uint32& OutFlags, bool& bOutTruncated, TArray<Ttd3dBridge::NewGRFParameterRecord>& OutRecords)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::ListNewGRFParameters) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::NewGRFParametersReady) ||
		SharedState->newgrf_parameter_count > Ttd3dBridge::MAX_NEWGRF_PARAMETERS ||
		SharedState->newgrf_parameter_offset > SharedState->newgrf_parameter_total_count ||
		SharedState->newgrf_parameter_count > SharedState->newgrf_parameter_total_count - SharedState->newgrf_parameter_offset) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	OutGRFIndex = SharedState->newgrf_parameter_catalog_index;
	OutTotalCount = SharedState->newgrf_parameter_total_count;
	OutOffset = SharedState->newgrf_parameter_offset;
	OutFlags = SharedState->newgrf_parameter_flags;
	bOutTruncated = SharedState->newgrf_parameter_truncated != 0;
	OutRecords.SetNumUninitialized(SharedState->newgrf_parameter_count);
	if (SharedState->newgrf_parameter_count > 0) FMemory::Memcpy(OutRecords.GetData(), SharedState->newgrf_parameters,
		SharedState->newgrf_parameter_count * sizeof(Ttd3dBridge::NewGRFParameterRecord));
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeNewGRFContent(uint32& OutState, uint32& OutTotalCount, uint32& OutOffset,
	uint32& OutDownloadTotalFiles, uint32& OutDownloadCompletedFiles, uint64& OutDownloadTotalBytes,
	uint64& OutDownloadedBytes, bool& bOutTruncated, TArray<Ttd3dBridge::NewGRFContentRecord>& OutRecords)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 || OutstandingKind != Ttd3dBridge::RequestKind::ListNewGRFContent) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::NewGRFContentReady) ||
		SharedState->newgrf_content_state > Ttd3dBridge::NewGRFContentDownloadFailed ||
		SharedState->newgrf_content_count > Ttd3dBridge::MAX_NEWGRF_CONTENT_RECORDS ||
		SharedState->newgrf_content_offset > SharedState->newgrf_content_total_count ||
		SharedState->newgrf_content_count > SharedState->newgrf_content_total_count - SharedState->newgrf_content_offset) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex(); return false;
	}
	OutState = SharedState->newgrf_content_state;
	OutTotalCount = SharedState->newgrf_content_total_count;
	OutOffset = SharedState->newgrf_content_offset;
	OutDownloadTotalFiles = SharedState->newgrf_content_download_total_files;
	OutDownloadCompletedFiles = SharedState->newgrf_content_download_completed_files;
	OutDownloadTotalBytes = SharedState->newgrf_content_download_total_bytes;
	OutDownloadedBytes = SharedState->newgrf_content_downloaded_bytes;
	bOutTruncated = SharedState->newgrf_content_truncated != 0;
	OutRecords.SetNumUninitialized(SharedState->newgrf_content_count);
	if (SharedState->newgrf_content_count > 0) FMemory::Memcpy(OutRecords.GetData(), SharedState->newgrf_content,
		SharedState->newgrf_content_count * sizeof(Ttd3dBridge::NewGRFContentRecord));
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None; ReleaseRequestMutex();
	return true;
#endif
}

bool FTtdOpenTTDClient::TryConsumeMultiplayerServers(uint32& OutSearchState, uint32& OutSource, uint32& OutGeneration, uint32& OutTotalCount,
	uint32& OutOffset, bool& bOutTruncated, TArray<Ttd3dBridge::MultiplayerServerRecord>& OutRecords)
{
#if !PLATFORM_WINDOWS
	return false;
#else
	if (SharedState == nullptr || OutstandingSequence == 0 ||
		(OutstandingKind != Ttd3dBridge::RequestKind::SearchMultiplayerServers &&
			OutstandingKind != Ttd3dBridge::RequestKind::QueryMultiplayerServers &&
			OutstandingKind != Ttd3dBridge::RequestKind::RefreshMultiplayerServer)) return false;
	if (!IsConnected()) { Disconnect(); return false; }
	const int32 ResponseSequence = std::atomic_ref<int32>(SharedState->response_sequence).load(std::memory_order_acquire);
	if (ResponseSequence != OutstandingSequence) {
		if (FPlatformTime::Seconds() - OutstandingSinceSeconds > 5.0) {
			OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
			OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
		}
		return false;
	}
	if (SharedState->status != static_cast<uint32>(Ttd3dBridge::Status::CommandComplete) ||
		SharedState->multiplayer_server_state > static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Failed) ||
		SharedState->multiplayer_server_source > static_cast<uint32>(Ttd3dBridge::MultiplayerServerSource::LAN) ||
		SharedState->multiplayer_server_count > Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS ||
		SharedState->multiplayer_server_offset > SharedState->multiplayer_server_total_count ||
		SharedState->multiplayer_server_count > SharedState->multiplayer_server_total_count - SharedState->multiplayer_server_offset) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
		OutstandingSinceSeconds = 0.0; ReleaseRequestMutex(); return false;
	}
	const bool bCommandSucceeded = SharedState->command_result != 0;
	const bool bRefreshRejected = OutstandingKind == Ttd3dBridge::RequestKind::RefreshMultiplayerServer && !bCommandSucceeded;
	OutSearchState = SharedState->multiplayer_server_state;
	OutSource = SharedState->multiplayer_server_source;
	OutGeneration = SharedState->multiplayer_server_generation;
	if ((OutstandingKind == Ttd3dBridge::RequestKind::QueryMultiplayerServers && OutGeneration != MultiplayerServerSearchGeneration) ||
		(OutstandingKind == Ttd3dBridge::RequestKind::SearchMultiplayerServers && SharedState->command_result != 1)) {
		OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
		OutstandingSinceSeconds = 0.0; ReleaseRequestMutex(); return false;
	}
	OutTotalCount = SharedState->multiplayer_server_total_count;
	OutOffset = SharedState->multiplayer_server_offset;
	bOutTruncated = SharedState->multiplayer_servers_truncated != 0;
	OutRecords.SetNumUninitialized(SharedState->multiplayer_server_count);
	if (SharedState->multiplayer_server_count > 0)
		FMemory::Memcpy(OutRecords.GetData(), SharedState->multiplayer_servers,
			SharedState->multiplayer_server_count * sizeof(Ttd3dBridge::MultiplayerServerRecord));
	if (bRefreshRejected)
		OutSearchState = static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Failed);
	OutstandingSequence = 0; OutstandingKind = Ttd3dBridge::RequestKind::None;
	OutstandingSinceSeconds = 0.0; ReleaseRequestMutex();
	return true;
#endif
}
