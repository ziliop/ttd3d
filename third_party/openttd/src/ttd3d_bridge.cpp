/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it
 * under the GNU General Public License version 2.
 */

#include "stdafx.h"

#include "ttd3d_bridge.h"
#include "train_cmd.h"
#include "ttd3d_vehicle_service_request.h"
#include "ttd3d_wagon_coupling.h"
#include "ttd3d_bridge_protocol.h"
#include "pbs.h"
#include "misc/history_func.hpp"

extern void MakeNewgameSettingsLive();
extern void TTD3DSetScenarioEditorRandomLand(bool random_land);

#if defined(_WIN32)

#include "openttd.h"
#include "map_func.h"
#include "clear_map.h"
#include "landscape.h"
#include "misc_cmd.h"
#include "network/network.h"
#include "network/network_client.h"
#include "network/network_coordinator.h"
#include "network/network_gamelist.h"
#include "network/network_internal.h"
#include "network/network_udp.h"
#include "network/network_func.h"
#include "network/network_base.h"
#include "network/core/config.h"
#include "string_func.h"
#include "command_func.h"
#include "gfx_func.h"
#include "fios.h"
#include "screenshot.h"
#include "fileio_func.h"
#include "fileio_type.h"
#include "industry_map.h"
#include "industry.h"
#include "industry_cmd.h"
#include "industrytype.h"
#include "tree_map.h"
#include "tree_cmd.h"
#include "table/tree_land.h"
#include "rail_cmd.h"
#include "elrail_func.h"
#include "engine_func.h"
#include "engine_base.h"
#include "engine_type.h"
#include "cargo_type.h"
#include "order_cmd.h"
#include "timetable_cmd.h"
#include "timetable.h"
#include "timer/timer_game_tick.h"
#include "timer/timer_game_economy.h"
#include "settings_type.h"
#include "settings_func.h"
#include "settings_internal.h"
#include "settings_table.h"
#include "train.h"
#include "rail_map.h"
#include "slope_func.h"
#include "rail.h"
#include "road_cmd.h"
#include "road_map.h"
#include "road_type.h"
#include "road.h"
#include "road_func.h"
#include "roadveh.h"
#include "roadveh_cmd.h"
#include "depot_base.h"
#include "depot_map.h"
#include "depot_cmd.h"
#include "station_map.h"
#include "station_cmd.h"
#include "station_gui.h"
#include "waypoint_base.h"
#include "waypoint_cmd.h"
#include "transparency.h"
#include "vehiclelist.h"
#include "viewport_kdtree.h"
#include "palette_func.h"
#include "water_cmd.h"
#include "ship_cmd.h"
#include "terraform_cmd.h"
#include "tunnelbridge.h"
#include "tunnelbridge_cmd.h"
#include "tunnelbridge_map.h"
#include "bridge.h"
#include "bridge_map.h"
#include "object_cmd.h"
#include "object_map.h"
#include "object_base.h"
#include "newgrf_object.h"
#include "newgrf.h"
#include "newgrf_config.h"
#include "newgrf_text.h"
#include "network/network_content.h"
#include "landscape_cmd.h"
#include "newgrf_station.h"
#include "newgrf_roadstop.h"
#include "newgrf_airport.h"
#include "window_func.h"
#include "openttd.h"
#include "genworld.h"
#include "heightmap.h"
#include "ai/ai.hpp"
#include "ai/ai_config.hpp"
#include "ai/ai_info.hpp"
#include "game/game.hpp"
#include "game/game_config.hpp"
#include "game/game_info.hpp"
#include "script/script_config.hpp"
#include "saveload/saveload_func.h"
#include "tile_map.h"
#include "town.h"
#include "town_map.h"
#include "town_cmd.h"
#include "signs_base.h"
#include "signs_cmd.h"
#include "signs_func.h"
#include "house.h"
#include "vehicle_base.h"
#include "vehicle_cmd.h"
#include "vehicle_gui.h"
#include "vehicle_func.h"
#include "order_func.h"
#include "company_base.h"
#include "company_cmd.h"
#include "subsidy_base.h"
#include "company_func.h"
#include "group.h"
#include "group_cmd.h"
#include "autoreplace_base.h"
#include "autoreplace_cmd.h"
#include "highscore.h"
#include "news_gui.h"
#include "strings_func.h"
#include "string_func.h"
#include "strings_type.h"
#include "timer/timer_game_calendar.h"
#include "table/strings.h"
#include "table/control_codes.h"
#include "core/backup_type.hpp"
#include "core/math_func.hpp"
#include "core/utf8.hpp"
#include "economy_func.h"

#include <array>
#include <bitset>
#include <chrono>
#include <limits>
#include <unordered_set>
#include <unordered_map>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cctype>

extern std::string _config_file;

namespace TTD3DBridge {
void OnTrainBuilt(Commands, const CommandCost &, VehicleID, uint, uint16_t, CargoArray, TileIndex, EngineID, bool, CargoType, ClientID);
namespace {

HANDLE mapping_handle = nullptr;
HANDLE request_mutex_handle = nullptr;
HANDLE server_mutex_handle = nullptr;
Ttd3dBridge::SharedState *shared_state = nullptr;
uint32_t map_generation = 0;
uint32_t map_sign_revision = 1;
CompanyID map_sign_view_company = INVALID_OWNER;
int32_t active_command_sequence = 0;
bool pending_train_build = false;
bool train_build_outcome_unknown = false;
bool pending_wagon_move = false;
bool wagon_move_network = false;
bool wagon_move_outcome_unknown = false;
int64_t wagon_purchase_cost = 0;
uint32_t wagon_move_source = UINT32_MAX;
uint32_t wagon_move_destination = UINT32_MAX;
uint32_t wagon_move_epoch = 0;
uint32_t wagon_move_generation = 0;
uint8_t wagon_move_company = UINT8_MAX;
uint32_t train_build_epoch = 0;
uint32_t train_build_generation = 0;
uint32_t train_build_tile = UINT32_MAX;
uint16_t train_build_engine = UINT16_MAX;
uint8_t train_build_company = UINT8_MAX;
int32_t active_load_sequence = 0;

PendingNetworkVehicleService pending_vehicle_service;
GRFConfigList staged_newgame_grfs;
bool staged_newgame_grfs_ready = false;
uint32_t newgrf_content_state = Ttd3dBridge::NewGRFContentIdle;
uint32_t newgrf_content_download_total_files = 0;
uint32_t newgrf_content_download_completed_files = 0;
uint64_t newgrf_content_download_total_bytes = 0;
uint64_t newgrf_content_downloaded_bytes = 0;
uint32_t newgrf_content_received_rows = 0;
bool newgrf_content_callback_registered = false;
std::chrono::steady_clock::time_point newgrf_content_request_time{};
std::chrono::steady_clock::time_point newgrf_content_last_row_time{};
uint32_t multiplayer_error_latched = static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::None);
uint32_t multiplayer_attempt_id = 0;
bool multiplayer_password_required = false;
bool multiplayer_connect_pending = false;
bool multiplayer_reconnect_scheduled = false;
uint32_t multiplayer_server_search_state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSearchState::Idle);
uint32_t multiplayer_server_source = static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSource::Internet);
uint32_t multiplayer_server_generation = 0;
std::chrono::steady_clock::time_point multiplayer_server_next_refresh{};
std::array<Ttd3dBridge::MultiplayerChatRecord, Ttd3dBridge::MAX_MULTIPLAYER_CHAT_MESSAGES> multiplayer_chat_history{};
uint32_t multiplayer_chat_count = 0;
uint32_t multiplayer_chat_next_sequence = 1;

template <size_t N>
void CopyUtf8Text(char (&destination)[N], std::string_view source) noexcept;

void ClearMultiplayerChatHistory() noexcept
{
	multiplayer_chat_history = {};
	multiplayer_chat_count = 0;
	multiplayer_chat_next_sequence = 1;
}

void PushMultiplayerChatRecord(uint32_t packed_colour, uint32_t duration, std::string_view message) noexcept
{
	if (shared_state == nullptr) return;
	auto &record = multiplayer_chat_history[(multiplayer_chat_next_sequence - 1) % Ttd3dBridge::MAX_MULTIPLAYER_CHAT_MESSAGES];
	record = {};
	record.sequence = multiplayer_chat_next_sequence++;
	record.colour = packed_colour;
	record.duration_seconds = duration;
	CopyUtf8Text(record.message, message);
	multiplayer_chat_count = std::min(multiplayer_chat_count + 1, Ttd3dBridge::MAX_MULTIPLAYER_CHAT_MESSAGES);
}

template <typename T, typename TOutput>
void CopyCargoHistoryRange(
		const HistoryData<T> &native_history,
		ValidHistoryMask valid_history,
		const HistoryRange &range,
		uint8_t &history_count,
		uint32_t &valid_mask,
		uint32_t (&production)[Ttd3dBridge::MAX_CARGO_HISTORY_MONTHS],
		uint32_t (&transported)[Ttd3dBridge::MAX_CARGO_HISTORY_MONTHS],
		TOutput &latest_production,
		TOutput &latest_transported)
{
	history_count = 0;
	valid_mask = 0;
	std::fill(std::begin(production), std::end(production), 0u);
	std::fill(std::begin(transported), std::end(transported), 0u);
	T latest{};
	if (GetHistory(native_history, valid_history, range, 0, latest)) {
		latest_production = latest.production;
		latest_transported = latest.transported;
	}

	/* Match FillFromHistory<24>: keep each chronological slot, including invalid gaps. */
	for (uint output_index = 0; output_index < Ttd3dBridge::MAX_CARGO_HISTORY_MONTHS; ++output_index) {
		const uint age = range.periods - output_index - 1;
		T sample{};
		if (!GetHistory(native_history, valid_history, range, age, sample)) continue;
		SetBit(valid_mask, output_index);
		history_count++;
		production[output_index] = sample.production;
		transported[output_index] = sample.transported;
	}
}

void CopyCargoLegendColour(const CargoSpec &cargo, uint8_t &red, uint8_t &green, uint8_t &blue, uint8_t &alpha)
{
	const auto &colour = _cur_palette.palette[cargo.legend_colour.p];
	red = colour.r;
	green = colour.g;
	blue = colour.b;
	alpha = colour.a;
}

uint32_t SignColourRgba(Colours colour, Shade shade) noexcept
{
	const auto &entry = _cur_palette.palette[GetColourGradient(colour, shade).p];
	return (static_cast<uint32_t>(entry.r) << 24) | (static_cast<uint32_t>(entry.g) << 16) |
		(static_cast<uint32_t>(entry.b) << 8) | UINT8_MAX;
}

void CopyNativeSignPresentation() noexcept
{
	auto &out = shared_state->native_sign_presentation;
	out.display_options = _display_opt.base() & Ttd3dBridge::LABEL_DISPLAY_MASK;
	out.facility_display_options = _facility_display_opt.base() & Ttd3dBridge::LABEL_STATION_FACILITY_MASK;
	out.neutral_colour = {SignColourRgba(Colours::Grey, Shade::Light), SignColourRgba(Colours::Grey, Shade::Lighter)};
	static_assert(MAX_COMPANIES == Ttd3dBridge::MAX_LABEL_COMPANIES);
	for (uint8_t i = 0; i < MAX_COMPANIES; ++i) {
		const CompanyID company{i};
		const Colours colour = Company::IsValidID(company) ? _company_colours[company] : Colours::Grey;
		out.company_colours[i] = {SignColourRgba(colour, Shade::Light), SignColourRgba(colour, Shade::Lighter)};
	}
}

class Ttd3dNewGRFContentCallback final : public ContentCallback {
public:
	void OnConnect(bool success) override
	{
		if (!success) {
			newgrf_content_state = Ttd3dBridge::NewGRFContentFailed;
			return;
		}
		newgrf_content_request_time = std::chrono::steady_clock::now();
	}

	void OnDisconnect() override
	{
		if (newgrf_content_state == Ttd3dBridge::NewGRFContentLoading && newgrf_content_received_rows != 0)
			newgrf_content_state = Ttd3dBridge::NewGRFContentReadyState;
	}

	void OnReceiveContentInfo(const ContentInfo &info) override
	{
		if (info.type != ContentType::NewGRF) return;
		newgrf_content_received_rows++;
		newgrf_content_last_row_time = std::chrono::steady_clock::now();
		if (newgrf_content_state != Ttd3dBridge::NewGRFContentDownloading &&
			newgrf_content_state != Ttd3dBridge::NewGRFContentDownloadComplete)
			newgrf_content_state = Ttd3dBridge::NewGRFContentLoading;
	}

	void OnDownloadProgress([[maybe_unused]] const ContentInfo &info, int64_t bytes) override
	{
		if (bytes > 0) newgrf_content_downloaded_bytes += static_cast<uint64_t>(bytes);
		if (shared_state != nullptr) {
			shared_state->newgrf_content_state = newgrf_content_state;
			shared_state->newgrf_content_download_total_files = newgrf_content_download_total_files;
			shared_state->newgrf_content_download_completed_files = newgrf_content_download_completed_files;
			shared_state->newgrf_content_download_total_bytes = newgrf_content_download_total_bytes;
			shared_state->newgrf_content_downloaded_bytes = newgrf_content_downloaded_bytes;
		}
	}

	void OnDownloadComplete([[maybe_unused]] ContentID id) override
	{
		newgrf_content_download_completed_files++;
		if (newgrf_content_download_completed_files >= newgrf_content_download_total_files) {
			newgrf_content_state = Ttd3dBridge::NewGRFContentDownloadComplete;
			RequestNewGRFScan();
		}
		if (shared_state != nullptr) {
			shared_state->newgrf_content_state = newgrf_content_state;
			shared_state->newgrf_content_download_total_files = newgrf_content_download_total_files;
			shared_state->newgrf_content_download_completed_files = newgrf_content_download_completed_files;
			shared_state->newgrf_content_download_total_bytes = newgrf_content_download_total_bytes;
			shared_state->newgrf_content_downloaded_bytes = newgrf_content_downloaded_bytes;
		}
	}
};

Ttd3dNewGRFContentCallback newgrf_content_callback;

void EnsureNewGRFContentCallback()
{
	if (newgrf_content_callback_registered) return;
	_network_content_client.AddCallback(&newgrf_content_callback);
	newgrf_content_callback_registered = true;
}

TileIndex GetNewsReferenceTile(const NewsReference &reference) noexcept
{
	return std::visit([](const auto &ref) -> TileIndex {
		using ReferenceType = std::decay_t<decltype(ref)>;
		if constexpr (std::is_same_v<ReferenceType, TileIndex>) {
			return ref;
		} else if constexpr (std::is_same_v<ReferenceType, VehicleID>) {
			const Vehicle *vehicle = Vehicle::GetIfValid(ref);
			return vehicle != nullptr ? vehicle->tile : INVALID_TILE;
		} else if constexpr (std::is_same_v<ReferenceType, StationID>) {
			const Station *station = Station::GetIfValid(ref);
			return station != nullptr ? station->xy : INVALID_TILE;
		} else if constexpr (std::is_same_v<ReferenceType, IndustryID>) {
			const Industry *industry = Industry::GetIfValid(ref);
			return industry != nullptr ? industry->location.tile + TileDiffXY(1, 1) : INVALID_TILE;
		} else if constexpr (std::is_same_v<ReferenceType, TownID>) {
			const Town *town = Town::GetIfValid(ref);
			return town != nullptr ? town->xy : INVALID_TILE;
		} else {
			return INVALID_TILE;
		}
	}, reference);
}

template <size_t N>
void CopyUtf8Text(char (&destination)[N], std::string_view source) noexcept;
std::string StripOpenTTDControlCodes(std::string_view source);

void CopyNativeNews() noexcept
{
	shared_state->news_count = 0;
	std::memset(shared_state->news, 0, sizeof(shared_state->news));
	for (const NewsItem &item : GetNews()) {
		if (shared_state->news_count >= Ttd3dBridge::MAX_NEWS_ITEMS) break;
		auto &record = shared_state->news[shared_state->news_count++];
		const auto date = TimerGameCalendar::ConvertDateToYMD(item.date);
		record.year = date.year.base();
		record.month = static_cast<uint8_t>(date.month);
		record.day = static_cast<uint8_t>(date.day);
		record.type = to_underlying(item.type);
		record.style = to_underlying(item.style);
		record.ref1_tile = GetNewsReferenceTile(item.ref1).base();
		record.ref2_tile = GetNewsReferenceTile(item.ref2).base();
		const std::string headline = item.headline.GetDecodedString();
		size_t length = std::min(headline.size(), sizeof(record.headline) - 1);
		if (length < headline.size()) {
			while (length > 0 && (static_cast<unsigned char>(headline[length]) & 0xC0u) == 0x80u) --length;
		}
		std::memcpy(record.headline, headline.data(), length);
		record.headline[length] = '\0';
	}
}

void CopyNativeSubsidies() noexcept
{
	shared_state->subsidy_count = 0;
	shared_state->subsidy_total_count = 0;
	shared_state->subsidies_truncated = 0;
	std::memset(shared_state->subsidies, 0, sizeof(shared_state->subsidies));
	for (const Subsidy *subsidy : Subsidy::Iterate()) {
		if (shared_state->subsidy_total_count != UINT32_MAX) ++shared_state->subsidy_total_count;
		if (shared_state->subsidy_count >= Ttd3dBridge::MAX_SUBSIDIES) {
			shared_state->subsidies_truncated = 1;
			continue;
		}
		auto &record = shared_state->subsidies[shared_state->subsidy_count++];
		record.id = subsidy->index.base();
		record.remaining_months = subsidy->remaining;
		record.cargo_type = to_underlying(subsidy->cargo_type);
		record.source_type = to_underlying(subsidy->src.type);
		record.destination_type = to_underlying(subsidy->dst.type);
		record.awarded_company = subsidy->IsAwarded() ? subsidy->awarded.base() : 0xFF;
		auto source_tile = [](const Source &source) -> TileIndex {
			if (source.type == SourceType::Industry) {
				const Industry *industry = Industry::GetIfValid(source.ToIndustryID());
				return industry != nullptr ? industry->location.tile : INVALID_TILE;
			}
			if (source.type == SourceType::Town) {
				const Town *town = Town::GetIfValid(source.ToTownID());
				return town != nullptr ? town->xy : INVALID_TILE;
			}
			return INVALID_TILE;
		};
		record.source_tile = source_tile(subsidy->src).base();
		record.destination_tile = source_tile(subsidy->dst).base();
		const CargoSpec *cargo = CargoSpec::Get(subsidy->cargo_type);
		if (cargo != nullptr && cargo->IsValid()) {
			CopyUtf8Text(record.cargo_name, StripOpenTTDControlCodes(GetString(cargo->name)));
		}
		CopyUtf8Text(record.source_name, StripOpenTTDControlCodes(
			GetString(subsidy->src.GetFormat(), subsidy->src.id)));
		CopyUtf8Text(record.destination_name, StripOpenTTDControlCodes(
			GetString(subsidy->dst.GetFormat(), subsidy->dst.id)));
		if (subsidy->IsAwarded() && Company::IsValidID(subsidy->awarded)) {
			CopyUtf8Text(record.company_name, StripOpenTTDControlCodes(GetString(STR_COMPANY_NAME, subsidy->awarded)));
		}
	}
}

void CopyNativeCreationSettings() noexcept
{
	const bool is_menu = _game_mode == GameMode::Menu;
	const GameCreationSettings &creation = is_menu ? _settings_newgame.game_creation : _settings_game.game_creation;
	const auto &difficulty = is_menu ? _settings_newgame.difficulty : _settings_game.difficulty;
	const bool freeform_edges = is_menu ? _settings_newgame.construction.freeform_edges : _settings_game.construction.freeform_edges;
	shared_state->native_landscape = static_cast<uint8_t>(creation.landscape);
	shared_state->native_tree_type_base = _tree_base_by_landscape[to_underlying(creation.landscape)];
	shared_state->native_tree_type_count = _tree_count_by_landscape[to_underlying(creation.landscape)];
	shared_state->native_land_generator = creation.land_generator;
	shared_state->native_tgen_smoothness = creation.tgen_smoothness;
	shared_state->native_terrain_variety = creation.variety;
	shared_state->native_number_towns = difficulty.number_towns;
	shared_state->native_industry_density = to_underlying(difficulty.industry_density);
	shared_state->native_average_height = to_underlying(creation.average_height);
	shared_state->native_amount_of_rivers = creation.amount_of_rivers;
	shared_state->native_terrain_type = to_underlying(difficulty.terrain_type);
	shared_state->native_sea_lakes = difficulty.quantity_sea_lakes;
	shared_state->native_custom_terrain_type = creation.custom_terrain_type;
	shared_state->native_custom_sea_level = creation.custom_sea_level;
	shared_state->native_custom_town_number = creation.custom_town_number;
	shared_state->native_custom_industry_number = creation.custom_industry_number;
	shared_state->native_generation_seed = creation.generation_seed;
	shared_state->native_starting_year = creation.starting_year.base();
	shared_state->native_snow_coverage = creation.snow_coverage;
	shared_state->native_desert_coverage = creation.desert_coverage;
	shared_state->native_water_borders = static_cast<uint8_t>(creation.water_borders.base());
	shared_state->native_water_border_preset = to_underlying(_settings_newgame.game_creation.water_border_presets);
	shared_state->native_freeform_edges = freeform_edges ? 1 : 0;
	shared_state->native_newgame_map_x = creation.map_x;
	shared_state->native_newgame_map_y = creation.map_y;
}

static bool IsSupportedNativeClientSettingName(std::string_view name)
{
	static constexpr std::array<std::string_view, 5> client_setting_groups = {
		"gui.", "network.", "sound.", "music.", "news_display.",
	};
	return std::any_of(client_setting_groups.begin(), client_setting_groups.end(), [name](std::string_view prefix) { return name.starts_with(prefix); });
}

template <size_t N>
void CopyUtf8Text(char (&destination)[N], std::string_view source) noexcept;
std::string StripOpenTTDControlCodes(std::string_view source);

static bool IsSupportedNativeGameOptionName(std::string_view name)
{
	/* The seed is unsigned and uses -1 as the random sentinel. It already has a
	 * dedicated creation control, so it cannot be represented by the signed
	 * scalar value/range fields in GameOptionRecord. */
	if (name == "game_creation.generation_seed") return false;
	static constexpr std::array<std::string_view, 13> game_setting_groups = {
		"difficulty.", "game_creation.", "construction.", "ai.", "script.", "pf.",
		"order.", "vehicle.", "economy.", "linkgraph.", "station.", "locale.", "company.",
	};
	return IsSupportedNativeClientSettingName(name) ||
		std::any_of(game_setting_groups.begin(), game_setting_groups.end(), [name](std::string_view prefix) { return name.starts_with(prefix); });
}

static bool IsSupportedNativeStringGameOptionName(std::string_view name)
{
	/* The first string control is the non-secret local player name. Network
	 * passwords, keys, invite tokens and addresses are deliberately excluded. */
	return name == "network.client_name";
}

void CopyNativeGameOptions()
{
	static const std::vector<const SettingDesc *> settings = [] {
		const auto supported_setting = [](const SettingDesc &setting, bool company_table) {
			const std::string &name = setting.GetName();
		const std::string qualified_name = company_table ? "company." + name : name;
			if (!setting.IsIntSetting() || (!company_table && setting.flags.Test(SettingFlag::PerCompany)) || !IsSupportedNativeGameOptionName(qualified_name)) return false;
			const auto [minimum, maximum] = setting.AsIntSetting()->GetRange();
			return static_cast<int64_t>(minimum) <= static_cast<int64_t>(maximum) &&
				maximum <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max());
		};
		auto list = GetFilteredSettingCollection([&supported_setting](const SettingDesc &setting) { return supported_setting(setting, false); });
		/* OpenTTD intentionally excludes company settings from its generic collection. */
		for (const auto &descriptor : _company_settings) {
			const SettingDesc *setting = GetSettingDesc(descriptor);
			if (supported_setting(*setting, true)) list.push_back(setting);
		}
		std::sort(list.begin(), list.end(), [](const SettingDesc *a, const SettingDesc *b) { return a->GetName() < b->GetName(); });
		return list;
	}();

	shared_state->native_game_option_count = 0;
	shared_state->native_game_option_total_count = static_cast<uint32_t>(settings.size());
	shared_state->native_game_options_truncated = settings.size() > Ttd3dBridge::MAX_GAME_OPTIONS ? 1 : 0;
	std::memset(shared_state->native_game_options, 0, sizeof(shared_state->native_game_options));
	for (const SettingDesc *setting : settings) {
		if (shared_state->native_game_option_count >= Ttd3dBridge::MAX_GAME_OPTIONS) break;
		const auto *integer = setting->AsIntSetting();
		if (integer == nullptr) continue;
		auto &record = shared_state->native_game_options[shared_state->native_game_option_count++];
		const bool per_company = setting->flags.Test(SettingFlag::PerCompany);
		const std::string name = per_company ? "company." + setting->GetName() : setting->GetName();
		CopyUtf8Text(record.name, name);
		const auto [minimum, maximum] = integer->GetRange();
		const bool client_setting = IsSupportedNativeClientSettingName(name);
		const void *settings_object = client_setting ? static_cast<const void *>(&_settings_client) :
			per_company ? static_cast<const void *>((Company::IsValidID(_local_company) && _game_mode != GameMode::Menu)
				? &Company::Get(_local_company)->settings : &_settings_client.company) :
			static_cast<const void *>(&GetGameSettings());
		record.value = integer->Read(settings_object);
		auto [value_param1, value_param2] = integer->GetValueParams(record.value);
	const std::string title = StripOpenTTDControlCodes(
			GetString(integer->GetTitle(), STR_CONFIG_SETTING_VALUE, value_param1, value_param2));
		const std::string help = StripOpenTTDControlCodes(GetString(integer->GetHelp()));
		CopyUtf8Text(record.title, title);
		CopyUtf8Text(record.help, help);
		record.minimum = minimum;
		record.maximum = static_cast<int32_t>(maximum);
		record.default_value = integer->GetDefaultValue();
		const void *newgame_settings_object = client_setting ? static_cast<const void *>(&_settings_client) :
			per_company ? static_cast<const void *>(&_settings_client.company) :
			static_cast<const void *>(&_settings_newgame);
		record.newgame_value = integer->Read(newgame_settings_object);
		if (setting->flags.Test(SettingFlag::GuiDropdown) || integer->IsBoolSetting()) {
			record.step = 1;
		} else if (integer->interval > 0) {
			record.step = integer->interval;
		} else {
			const int64_t range = static_cast<int64_t>(record.maximum) - static_cast<int64_t>(minimum);
			record.step = static_cast<int32_t>(std::max<int64_t>(1, range / 50));
		}
		record.flags = 0;
		record.category = static_cast<uint8_t>(integer->cat);
		if (setting->IsEditable() && (!per_company || !_networking || Company::IsValidID(_local_company))) record.flags |= 1u << 0;
		if (integer->IsBoolSetting()) record.flags |= 1u << 1;
		if (setting->flags.Test(SettingFlag::GuiDropdown)) record.flags |= 1u << 2;
		if (setting->flags.Test(SettingFlag::NewgameOnly)) record.flags |= 1u << 3;
		if (setting->flags.Test(SettingFlag::SceneditToo) || setting->flags.Test(SettingFlag::SceneditOnly)) record.flags |= 1u << 4;
		if (setting->flags.Test(SettingFlag::NoNetwork)) record.flags |= 1u << 5;
		if (setting->flags.Test(SettingFlag::NetworkOnly)) record.flags |= 1u << 6;
		if (setting->flags.Test(SettingFlag::NoNetworkSync)) record.flags |= 1u << 7;
		if (client_setting) record.flags |= 1u << 8;
		if (per_company) record.flags |= 1u << 9;
		if (record.value != record.default_value) record.flags |= 1u << 10;
		if (record.value != record.newgame_value) record.flags |= 1u << 11;
		if (setting->flags.Test(SettingFlag::GuiDropdown)) {
			const int64_t choice_count = static_cast<int64_t>(maximum) - minimum + 1;
			if (choice_count > 0 && choice_count <= Ttd3dBridge::MAX_GAME_OPTION_CHOICES) {
				record.choice_count = static_cast<uint8_t>(choice_count);
				for (int32_t choice = 0; choice < record.choice_count; ++choice) {
					auto [choice_param1, choice_param2] = integer->GetValueParams(minimum + choice);
					std::string label = StripOpenTTDControlCodes(GetString(STR_JUST_STRING1, choice_param1, choice_param2));
					if (label.empty() || label == "(undefined string)") label = std::to_string(minimum + choice);
					CopyUtf8Text(record.choice_labels[choice], label);
				}
			}
		}
	}
}

void CopyNativeStringGameOptions()
{
	shared_state->native_game_option_string_count = 0;
	shared_state->native_game_option_string_total_count = 0;
	shared_state->native_game_option_strings_truncated = 0;
	std::memset(shared_state->native_game_option_strings, 0, sizeof(shared_state->native_game_option_strings));

	const SettingDesc *setting = GetSettingFromName("network.client_name");
	if (setting == nullptr || !setting->IsStringSetting() || setting->GetType() != ST_CLIENT ||
		!setting->flags.Test(SettingFlag::NoNetworkSync) || !IsSupportedNativeStringGameOptionName(setting->GetName())) return;

	const StringSettingDesc *string_setting = setting->AsStringSetting();
	if (string_setting == nullptr || string_setting->max_length == 0 ||
		string_setting->max_length > Ttd3dBridge::MAX_GAME_OPTION_STRING_VALUE_BYTES) return;

	shared_state->native_game_option_string_total_count = 1;

	auto &record = shared_state->native_game_option_strings[0];
	CopyUtf8Text(record.name, setting->GetName());
	CopyUtf8Text(record.title, StripOpenTTDControlCodes(GetString(STR_NETWORK_CLIENT_LIST_PLAYER_NAME_QUERY_CAPTION)));
	const std::string &value = string_setting->Read(&_settings_client);
	CopyUtf8Text(record.value, value);
	CopyUtf8Text(record.default_value, string_setting->def);
	record.max_length = string_setting->max_length;
	if (setting->IsEditable()) record.flags |= 1u << 0;
	record.flags |= 1u << 8; // ClientSettings scope.
	if (value != string_setting->def) record.flags |= 1u << 10;
	shared_state->native_game_option_string_count = 1;
}

static bool IsSupportedNativeCompanySetting(std::string_view name)
{
	if (!IsSupportedNativeGameOptionName(name)) return false;
	const SettingDesc *setting = GetSettingFromName(name);
	return setting != nullptr && setting->IsIntSetting() && setting->flags.Test(SettingFlag::PerCompany);
}

void CopyNativeObjectSpecs(uint32_t offset = 0, uint32_t limit = Ttd3dBridge::MAX_OBJECT_SPECS)
{
	const auto &specs = ObjectSpec::Specs();
	shared_state->object_spec_total_count = static_cast<uint32_t>(specs.size());
	shared_state->object_spec_available_count = 0;
	shared_state->object_spec_count = 0;
	shared_state->object_spec_offset = offset;
	shared_state->object_specs_truncated = 0;
	std::memset(shared_state->object_specs, 0, sizeof(shared_state->object_specs));
	uint32_t eligible_index = 0;
	for (const ObjectSpec &spec : specs) {
		if (!spec.IsEnabled() || !spec.IsEverAvailable()) continue;
		++shared_state->object_spec_available_count;
		if (eligible_index++ < offset) continue;
		if (shared_state->object_spec_count >= limit || shared_state->object_spec_count >= Ttd3dBridge::MAX_OBJECT_SPECS) continue;
		auto &record = shared_state->object_specs[shared_state->object_spec_count++];
		record.type = static_cast<uint16_t>(spec.Index());
		record.width = static_cast<uint8_t>(spec.size & 0x0F);
		record.height = static_cast<uint8_t>((spec.size >> 4) & 0x0F);
		record.views = spec.views;
		record.flags = static_cast<uint8_t>(spec.flags.base());
		CopyUtf8Text(record.name, StripOpenTTDControlCodes(GetString(spec.name)));
	}
	shared_state->object_specs_truncated = offset + shared_state->object_spec_count < shared_state->object_spec_available_count ? 1u : 0u;
}

void BeginStagedNewGRFChanges()
{
	if (staged_newgame_grfs_ready) return;
	CopyGRFConfigList(staged_newgame_grfs, _grfconfig_newgame, false);
	staged_newgame_grfs_ready = true;
}

void CopyNewGRFRecord(Ttd3dBridge::NewGRFRecord &record, const GRFConfig &config, uint32_t index, bool active)
{
	std::memset(&record, 0, sizeof(record));
	record.catalog_index = index;
	record.grfid = FlattenNewGRFLabel(config.ident.grfid);
	record.version = config.version;
	const bool has_action14 = config.num_valid_params != GRFConfig::MAX_NUM_PARAMS || !config.param_info.empty();
	record.parameter_count = static_cast<uint16_t>(has_action14 ? config.num_valid_params :
		std::min<size_t>(config.param.size(), UINT16_MAX));
	record.status = static_cast<uint8_t>(config.status);
	if (active) record.flags |= 1u << 0;
	if (config.flags.Test(GRFConfigFlag::Invalid)) record.flags |= 1u << 1;
	if (config.flags.Test(GRFConfigFlag::Compatible)) record.flags |= 1u << 2;
	if (config.flags.Test(GRFConfigFlag::System)) record.flags |= 1u << 3;
	if (config.flags.Test(GRFConfigFlag::Static)) record.flags |= 1u << 4;
	std::copy(config.ident.md5sum.begin(), config.ident.md5sum.end(), record.md5sum);
	CopyUtf8Text(record.name, StripOpenTTDControlCodes(config.GetName()));
	if (const auto description = config.GetDescription(); description.has_value())
		CopyUtf8Text(record.description, StripOpenTTDControlCodes(*description));
	CopyUtf8Text(record.filename, config.filename);
}

void CopyNewGRFCatalog(uint32_t kind, uint32_t offset, uint32_t limit)
{
	BeginStagedNewGRFChanges();
	shared_state->newgrf_catalog_kind = kind;
	shared_state->newgrf_offset = offset;
	shared_state->newgrf_count = 0;
	shared_state->newgrf_total_count = 0;
	shared_state->newgrf_truncated = 0;
	std::memset(shared_state->newgrfs, 0, sizeof(shared_state->newgrfs));
	const auto &configs = kind == 0 ? staged_newgame_grfs : _all_grfs;
	shared_state->newgrf_total_count = static_cast<uint32_t>(configs.size());
	uint32_t index = 0;
	for (const auto &config : configs) {
		if (index++ < offset || shared_state->newgrf_count >= limit) continue;
		bool active = kind == 0;
		if (kind != 0) {
			active = std::ranges::any_of(staged_newgame_grfs, [&config](const auto &candidate) {
				return candidate->ident.grfid == config->ident.grfid && candidate->ident.md5sum == config->ident.md5sum;
			});
		}
		CopyNewGRFRecord(shared_state->newgrfs[shared_state->newgrf_count++], *config, index - 1, active);
	}
	shared_state->newgrf_truncated = offset + shared_state->newgrf_count < shared_state->newgrf_total_count ? 1u : 0u;
}

void CopyNewGRFParameterCatalog(uint32_t grf_index, uint32_t offset, uint32_t limit)
{
	BeginStagedNewGRFChanges();
	shared_state->newgrf_parameter_catalog_index = grf_index;
	shared_state->newgrf_parameter_offset = offset;
	shared_state->newgrf_parameter_count = 0;
	shared_state->newgrf_parameter_total_count = 0;
	shared_state->newgrf_parameter_truncated = 0;
	shared_state->newgrf_parameter_flags = 0;
	std::memset(shared_state->newgrf_parameters, 0, sizeof(shared_state->newgrf_parameters));
	if (grf_index >= staged_newgame_grfs.size()) return;
	const GRFConfig &config = *staged_newgame_grfs[grf_index];
	const bool has_action14 = config.num_valid_params != GRFConfig::MAX_NUM_PARAMS || !config.param_info.empty();
	if (has_action14) shared_state->newgrf_parameter_flags |= 1u;
	const uint32_t total = has_action14 ? config.num_valid_params : static_cast<uint32_t>(config.param.size());
	shared_state->newgrf_parameter_total_count = total;
	for (uint32_t parameter_index = offset; parameter_index < total &&
		shared_state->newgrf_parameter_count < limit; ++parameter_index) {
		GRFParameterInfo fallback_info(parameter_index);
		const GRFParameterInfo *info = &fallback_info;
		if (parameter_index < config.param_info.size() && config.param_info[parameter_index].has_value())
			info = &*config.param_info[parameter_index];
		auto &record = shared_state->newgrf_parameters[shared_state->newgrf_parameter_count++];
		record.index = parameter_index;
		record.value = config.GetValue(*info);
		record.default_value = info->def_value;
		record.minimum = info->min_value;
		record.maximum = info->max_value;
		record.type = info->type == GRFParameterType::Bool ? 1 : 0;
		if (info->complete_labels) record.flags |= 1u << 2;
		if (const auto name = GetGRFStringFromGRFText(info->name); name.has_value()) {
			CopyUtf8Text(record.name, StripOpenTTDControlCodes(*name));
			if (record.name[0] != '\0') record.flags |= 1u << 0;
		}
		if (const auto description = GetGRFStringFromGRFText(info->desc); description.has_value()) {
			CopyUtf8Text(record.description, StripOpenTTDControlCodes(*description));
			if (record.description[0] != '\0') record.flags |= 1u << 1;
		}
	}
	shared_state->newgrf_parameter_truncated = offset + shared_state->newgrf_parameter_count < total ? 1u : 0u;
}

constexpr std::string_view QUICK_SAVE_NAME = "ttd3d_quick.sav";

bool IsSafeSaveName(std::string_view name) noexcept
{
	if (name.empty() || name.size() >= Ttd3dBridge::MAX_SAVEGAME_NAME_BYTES || name == "." || name == "..") return false;
	for (unsigned char ch : name) {
		if (ch < 0x20 || ch == '/' || ch == '\\' || ch == ':') return false;
	}
	return true;
}

void PublishSavegameList(int32_t sequence, uint32_t requested_file_type) noexcept
{
	shared_state->savegame_count = 0;
	shared_state->savegame_offset = static_cast<uint32_t>(std::max(shared_state->request_x, 0));
	shared_state->savegame_total_count = 0;
	std::memset(shared_state->savegames, 0, sizeof(shared_state->savegames));
	const AbstractFileType requested_type = static_cast<AbstractFileType>(requested_file_type + to_underlying(AbstractFileType::Savegame));
	FileList files;
	files.BuildFileList(requested_type, SaveLoadOperation::Load, true);
	std::memset(shared_state->savegame_directory, 0, sizeof(shared_state->savegame_directory));
	CopyUtf8Text(shared_state->savegame_directory, FiosGetCurrentPath());
	for (const FiosItem &item : files) {
		const bool is_directory = item.type.detailed == DetailedFileType::FiosParent ||
			item.type.detailed == DetailedFileType::FiosDirectory || item.type.detailed == DetailedFileType::FiosDrive;
		/* Preserve the exact FIOS catalog path. Stripping to a basename makes
		 * recursive results ambiguous when separate folders contain same-named files. */
		const std::string_view display_name(item.name);
		if ((!is_directory && item.type.abstract != requested_type) || display_name.empty() ||
			display_name.size() >= Ttd3dBridge::MAX_SAVEGAME_NAME_BYTES) continue;
		const uint32_t item_index = shared_state->savegame_total_count++;
		if (item_index < shared_state->savegame_offset || shared_state->savegame_count >= Ttd3dBridge::MAX_SAVEGAMES) continue;
		Ttd3dBridge::SavegameRecord &record = shared_state->savegames[shared_state->savegame_count++];
		std::memcpy(record.name, display_name.data(), display_name.size());
		record.modified_time = is_directory ? Ttd3dBridge::FIOS_DIRECTORY_MTIME : item.mtime;
	}
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::SavegamesReady);
	std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
}

void PublishFileLoadCheck(int32_t sequence) noexcept
{
	shared_state->load_check_valid = 0;
	shared_state->load_check_file_type = shared_state->request_argument;
	shared_state->load_check_checkable = 0;
	shared_state->load_check_allowed = 0;
	shared_state->load_check_map_width = 0;
	shared_state->load_check_map_height = 0;
	shared_state->load_check_starting_year = 0;
	shared_state->load_check_landscape = 0;
	shared_state->load_check_grf_compatibility = to_underlying(GRFListCompatibility::NotFound);
	shared_state->load_check_grf_count = 0;
	std::memset(shared_state->load_check_name, 0, sizeof(shared_state->load_check_name));
	std::memset(shared_state->load_check_directory, 0, sizeof(shared_state->load_check_directory));
	std::memset(shared_state->load_check_error, 0, sizeof(shared_state->load_check_error));

	const uint32_t file_type = shared_state->request_argument;
	const char *name_end = std::find(shared_state->request_filename,
		shared_state->request_filename + sizeof(shared_state->request_filename), '\0');
	const char *directory_end = std::find(shared_state->request_file_directory,
		shared_state->request_file_directory + sizeof(shared_state->request_file_directory), '\0');
	const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
	const size_t directory_length = static_cast<size_t>(directory_end - shared_state->request_file_directory);
	if (file_type > 1 || name_length == 0 || name_length >= sizeof(shared_state->request_filename) ||
		directory_length == 0 || directory_length >= sizeof(shared_state->request_file_directory)) {
		CopyUtf8Text(shared_state->load_check_error, "The selected file path is invalid. Refresh the file list and select it again.");
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::FileLoadCheckReady);
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	const std::string_view selected_name(shared_state->request_filename, name_length);
	const std::string_view selected_directory(shared_state->request_file_directory, directory_length);
	shared_state->load_check_file_type = file_type;
	CopyUtf8Text(shared_state->load_check_name, selected_name);
	CopyUtf8Text(shared_state->load_check_directory, selected_directory);
	const auto reject = [&](std::string_view message) {
		CopyUtf8Text(shared_state->load_check_error, message);
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::FileLoadCheckReady);
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
	};

	const AbstractFileType requested_type = static_cast<AbstractFileType>(file_type + to_underlying(AbstractFileType::Savegame));
	FileList files;
	files.BuildFileList(requested_type, SaveLoadOperation::Load, false);
	if (FiosGetCurrentPath() != selected_directory) {
		reject("The file folder changed. Refresh the list and select the file again.");
		return;
	}
	const FiosItem *item = nullptr;
	for (const FiosItem &candidate : files) {
		if (candidate.name == selected_name && candidate.type.abstract == requested_type &&
			candidate.type.detailed != DetailedFileType::FiosParent &&
			candidate.type.detailed != DetailedFileType::FiosDirectory &&
			candidate.type.detailed != DetailedFileType::FiosDrive) {
			item = &candidate;
			break;
		}
	}
	if (item == nullptr) {
		reject("The selected file is no longer in this folder. Refresh the list and select it again.");
		return;
	}
	if (item->type.detailed == DetailedFileType::OldGameFile) {
		/* OpenTTD's legacy TTO/TTD/TTDPatch loader has no LoadCheck operation.
		 * Preserve the native file-selection behavior after the exact FIOS path
		 * has been verified; the legacy reader reports corruption on load. */
		shared_state->load_check_valid = 0;
		shared_state->load_check_checkable = 0;
		shared_state->load_check_allowed = 1;
		CopyUtf8Text(shared_state->load_check_error,
			"This legacy file cannot be prechecked. Loading will use OpenTTD's native legacy reader, which reports errors while loading.");
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::FileLoadCheckReady);
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}
	if (item->type.detailed != DetailedFileType::GameFile) {
		reject("OpenTTD cannot precheck this file type. Refresh the file list and select a supported save or scenario.");
		return;
	}

	_load_check_data.Clear();
	try {
		SaveOrLoad(item->name, SaveLoadOperation::Check, item->type.detailed, Subdirectory::None, false);
	} catch (...) {
		CopyUtf8Text(shared_state->load_check_error, "OpenTTD could not inspect this file.");
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::FileLoadCheckReady);
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	shared_state->load_check_checkable = _load_check_data.checkable ? 1u : 0u;
	shared_state->load_check_valid = !_load_check_data.HasErrors() ? 1u : 0u;
	shared_state->load_check_map_width = _load_check_data.map_size_x;
	shared_state->load_check_map_height = _load_check_data.map_size_y;
	shared_state->load_check_starting_year = _load_check_data.starting_year.base();
	shared_state->load_check_landscape = to_underlying(_load_check_data.landscape);
	shared_state->load_check_grf_count = static_cast<uint16_t>(std::min<size_t>(
		_load_check_data.grfconfig.size(), std::numeric_limits<uint16_t>::max()));
	shared_state->load_check_grf_compatibility = to_underlying(_load_check_data.grf_compatibility);
	const bool has_missing_grfs = _load_check_data.HasNewGrfs() &&
		_load_check_data.grf_compatibility == GRFListCompatibility::NotFound;
	shared_state->load_check_allowed = shared_state->load_check_valid != 0 &&
		shared_state->load_check_checkable != 0 &&
		!has_missing_grfs ? 1u : 0u;
	if (shared_state->load_check_valid == 0) {
		const std::string message = _load_check_data.error == INVALID_STRING_ID
			? "OpenTTD could not inspect this save or scenario."
			: StripOpenTTDControlCodes(GetString(_load_check_data.error, _load_check_data.error_msg));
		CopyUtf8Text(shared_state->load_check_error, message);
	} else if (shared_state->load_check_checkable == 0) {
		CopyUtf8Text(shared_state->load_check_error, "This older file format cannot be checked by OpenTTD. Loading is blocked until it can be validated.");
	} else if (has_missing_grfs) {
		CopyUtf8Text(shared_state->load_check_error, "One or more required NewGRFs are missing. Configure the required NewGRFs in OpenTTD before loading.");
	}
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::FileLoadCheckReady);
	std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
}

void PublishScenarioPreview(int32_t sequence) noexcept
{
	shared_state->scenario_preview_valid = 0;
	shared_state->scenario_preview_checkable = 0;
	shared_state->scenario_preview_map_width = 0;
	shared_state->scenario_preview_map_height = 0;
	shared_state->scenario_preview_starting_year = 0;
	shared_state->scenario_preview_landscape = 0;
	shared_state->scenario_preview_grf_compatibility = 0;
	shared_state->scenario_preview_grf_count = 0;
	std::memset(shared_state->scenario_preview_error, 0, sizeof(shared_state->scenario_preview_error));

	const char *name_end = std::find(shared_state->request_filename,
		shared_state->request_filename + sizeof(shared_state->request_filename), '\0');
	const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
	if (shared_state->request_argument != 1 || name_length == 0 || name_length >= sizeof(shared_state->request_filename)) {
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::InvalidRequest);
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	const std::string_view filename(shared_state->request_filename, name_length);
	const size_t extension_offset = filename.rfind('.');
	if (extension_offset == std::string_view::npos) {
		CopyUtf8Text(shared_state->scenario_preview_error, "The selected file has no scenario extension.");
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::ScenarioPreviewReady);
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}
	std::string extension(filename.substr(extension_offset));
	std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
	if (extension != ".scn" && extension != ".sv0" && extension != ".ss0") {
		CopyUtf8Text(shared_state->scenario_preview_error, "The selected file is not an OpenTTD scenario.");
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::ScenarioPreviewReady);
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	try {
		_load_check_data.Clear();
		const SaveLoadResult result = SaveOrLoad(filename, SaveLoadOperation::Check, DetailedFileType::GameFile, Subdirectory::None, false);
		shared_state->scenario_preview_checkable = _load_check_data.checkable ? 1u : 0u;
		shared_state->scenario_preview_valid = result == SaveLoadResult::Ok && !_load_check_data.HasErrors() ? 1u : 0u;
		if (shared_state->scenario_preview_valid != 0) {
			shared_state->scenario_preview_map_width = _load_check_data.map_size_x;
			shared_state->scenario_preview_map_height = _load_check_data.map_size_y;
			shared_state->scenario_preview_starting_year = _load_check_data.starting_year.base();
			shared_state->scenario_preview_landscape = to_underlying(_load_check_data.landscape);
			shared_state->scenario_preview_grf_count = static_cast<uint16_t>(std::min<size_t>(
				_load_check_data.grfconfig.size(), std::numeric_limits<uint16_t>::max()));
			shared_state->scenario_preview_grf_compatibility = to_underlying(_load_check_data.grf_compatibility);
		} else {
			const std::string error = _load_check_data.error == INVALID_STRING_ID
				? "OpenTTD could not inspect this scenario file."
				: StripOpenTTDControlCodes(GetString(_load_check_data.error, _load_check_data.error_msg));
			CopyUtf8Text(shared_state->scenario_preview_error, error);
		}
	} catch (...) {
		shared_state->scenario_preview_valid = 0;
		CopyUtf8Text(shared_state->scenario_preview_error, "OpenTTD could not inspect this scenario file.");
	}
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::ScenarioPreviewReady);
	std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
}

void AddNativeEntity(Ttd3dBridge::EntityKind kind, uint32_t id, uint32_t parent_id,
		uint32_t metric_a, uint32_t metric_b, uint8_t owner, std::string_view name,
		uint32_t metric_c = 0, uint32_t metric_d = 0,
		uint64_t cargo_acceptance_mask = 0, uint64_t cargo_rating_mask = 0,
		int32_t tile_x = -1, int32_t tile_y = -1, uint16_t reserved = 0) noexcept
{
	for (uint32_t i = 0; i < shared_state->entity_count; ++i) {
		const auto &existing = shared_state->entities[i];
		if (existing.kind == static_cast<uint8_t>(kind) && existing.id == id) return;
	}
	if (shared_state->entity_count >= Ttd3dBridge::MAX_REGION_ENTITIES) return;
	auto &out = shared_state->entities[shared_state->entity_count++];
	std::memset(&out, 0, sizeof(out));
	out.id = id;
	out.parent_id = parent_id;
	out.metric_a = metric_a;
	out.metric_b = metric_b;
	out.metric_c = metric_c;
	out.metric_d = metric_d;
	out.kind = static_cast<uint8_t>(kind);
	out.owner = owner;
	out.reserved = reserved;
	out.cargo_acceptance_mask = cargo_acceptance_mask;
	out.cargo_rating_mask = cargo_rating_mask;
	out.tile_x = tile_x;
	out.tile_y = tile_y;
	size_t length = std::min(name.size(), sizeof(out.name) - 1);
	if (length < name.size()) {
		while (length > 0 && (static_cast<unsigned char>(name[length]) & 0xC0) == 0x80) --length;
	}
	std::memcpy(out.name, name.data(), length);
}

StringID GetTownRatingStringId(int rating) noexcept
{
	if (rating > RATING_EXCELLENT) return STR_CARGO_RATING_OUTSTANDING;
	if (rating > RATING_VERYGOOD)  return STR_CARGO_RATING_EXCELLENT;
	if (rating > RATING_GOOD)      return STR_CARGO_RATING_VERY_GOOD;
	if (rating > RATING_MEDIOCRE)  return STR_CARGO_RATING_GOOD;
	if (rating > RATING_POOR)      return STR_CARGO_RATING_MEDIOCRE;
	if (rating > RATING_VERYPOOR)  return STR_CARGO_RATING_POOR;
	if (rating > RATING_APPALLING) return STR_CARGO_RATING_VERY_POOR;
	return STR_CARGO_RATING_APPALLING;
}

uint16_t ComputeTownEntityFlags(const Town *town) noexcept
{
	uint16_t flags = 0;
	if (town->flags.Test(TownFlag::IsGrowing)) flags |= Ttd3dBridge::TOWN_ENTITY_FLAG_IS_GROWING;
	if (town->larger_town) flags |= Ttd3dBridge::TOWN_ENTITY_FLAG_IS_CITY;
	if (town->fund_buildings_months > 0) flags |= Ttd3dBridge::TOWN_ENTITY_FLAG_FUNDED_BUILDINGS;
	if (town->road_build_months > 0) flags |= Ttd3dBridge::TOWN_ENTITY_FLAG_ROAD_REBUILD;
	const bool has_local_company = Company::IsValidID(_local_company);
	if (has_local_company) {
		if (town->have_ratings.Test(_local_company)) flags |= Ttd3dBridge::TOWN_ENTITY_FLAG_HAS_LOCAL_RATING;
		if (town->statues.Test(_local_company)) flags |= Ttd3dBridge::TOWN_ENTITY_FLAG_HAS_LOCAL_STATUE;
		if (town->exclusivity == _local_company && town->exclusive_counter > 0) flags |= Ttd3dBridge::TOWN_ENTITY_FLAG_LOCAL_EXCLUSIVE;
		if (town->unwanted[_local_company] > 0) flags |= Ttd3dBridge::TOWN_ENTITY_FLAG_LOCAL_UNWANTED;
	}
	if (town->exclusivity != CompanyID::Invalid() && town->exclusive_counter > 0 &&
		(!has_local_company || town->exclusivity != _local_company)) {
		flags |= Ttd3dBridge::TOWN_ENTITY_FLAG_OTHER_EXCLUSIVE;
	}
	return flags;
}

void FillTownEntityMetrics(const Town *town, uint32_t &metric_c, uint32_t &metric_d, uint16_t &flags) noexcept
{
	flags = ComputeTownEntityFlags(town);
	metric_c = (static_cast<uint32_t>(town->grow_counter) << 16) | static_cast<uint32_t>(town->growth_rate);
	const uint32_t growth_days = town->flags.Test(TownFlag::IsGrowing)
		? static_cast<uint32_t>(std::clamp(RoundDivSU(static_cast<int>(town->growth_rate) + 1, Ticks::DAY_TICKS), 0, static_cast<int>(UINT16_MAX)))
		: 0u;
	const int16_t local_rating = (flags & Ttd3dBridge::TOWN_ENTITY_FLAG_HAS_LOCAL_RATING) != 0
		? town->ratings[_local_company]
		: int16_t{0};
	metric_d = (growth_days << 16) | static_cast<uint16_t>(local_rating);
}

void FillIndustryEntityMetrics(const Industry *industry, uint32_t &rate, uint32_t &waiting,
		uint32_t &metric_c, uint32_t &metric_d, uint16_t &flags,
		uint64_t &accepted_mask, uint64_t &produced_mask) noexcept
{
	rate = 0;
	waiting = 0;
	accepted_mask = 0;
	produced_mask = 0;
	uint32_t produced_count = 0;
	uint32_t accepted_count = 0;
	for (const auto &cargo : industry->produced) {
		if (!IsValidCargoType(cargo.cargo)) continue;
		rate += cargo.rate;
		waiting += cargo.waiting;
		produced_mask |= uint64_t{1} << cargo.cargo;
		++produced_count;
	}
	for (const auto &cargo : industry->accepted) {
		if (!IsValidCargoType(cargo.cargo)) continue;
		accepted_mask |= uint64_t{1} << cargo.cargo;
		++accepted_count;
	}
	metric_c = static_cast<uint32_t>(industry->prod_level) |
		(static_cast<uint32_t>(industry->ctlflags.base()) << 8) |
		(std::min<uint32_t>(produced_count, 255u) << 16) |
		(std::min<uint32_t>(accepted_count, 255u) << 24);
	metric_d = industry->type;
	flags = 0;
	if (industry->prod_level == PRODLEVEL_CLOSURE) flags |= Ttd3dBridge::INDUSTRY_ENTITY_FLAG_CLOSING;
	if (const IndustrySpec *spec = GetIndustrySpec(industry->type); spec != nullptr &&
		spec->callback_mask.Any({IndustryCallbackMask::ProductionCargoArrival, IndustryCallbackMask::Production256Ticks})) {
		flags |= Ttd3dBridge::INDUSTRY_ENTITY_FLAG_STOCKPILING;
	}
}

bool HasNativeEntity(Ttd3dBridge::EntityKind kind, uint32_t id) noexcept
{
	for (uint32_t i = 0; i < shared_state->entity_count; ++i) {
		const auto &existing = shared_state->entities[i];
		if (existing.kind == static_cast<uint8_t>(kind) && existing.id == id) return true;
	}
	return false;
}

void PublishCommandResponse(int32_t sequence) noexcept
{
	std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
}

template <size_t N>
void CopyUtf8Text(char (&destination)[N], std::string_view source) noexcept
{
	std::memset(destination, 0, sizeof(destination));
	size_t length = std::min(source.size(), sizeof(destination) - 1);
	if (length < source.size()) {
		while (length > 0 && (static_cast<unsigned char>(source[length]) & 0xC0) == 0x80) --length;
	}
	std::memcpy(destination, source.data(), length);
}

std::string StripOpenTTDControlCodes(std::string_view source)
{
	std::string result;
	result.reserve(source.size());
	const Utf8View view(source);
	auto character = view.begin();
	while (character != view.end()) {
		const size_t begin = character.GetByteOffset();
		const char32_t codepoint = *character;
		++character;
		const size_t end = character.GetByteOffset();
		if (codepoint < SCC_CONTROL_START || codepoint > SCC_CONTROL_END) {
			result.append(source.substr(begin, end - begin));
		}
	}
	return result;
}

void ClearCommandErrorText() noexcept
{
	std::memset(shared_state->command_error_text, 0, sizeof(shared_state->command_error_text));
	std::memset(shared_state->command_extra_error_text, 0, sizeof(shared_state->command_extra_error_text));
}

void SetCommandErrorText(const CommandCost &result) noexcept
{
	ClearCommandErrorText();
	if (result.Succeeded()) return;

	try {
		const auto error = result.GetEncodedErrorMessage();
		const auto extra = GetEncodedStringIfValid(result.GetExtraErrorMessage());
		if (!error.empty()) CopyUtf8Text(shared_state->command_error_text, StripOpenTTDControlCodes(error.GetDecodedString()));
		if (!extra.empty()) CopyUtf8Text(shared_state->command_extra_error_text, StripOpenTTDControlCodes(extra.GetDecodedString()));
	} catch (...) {
		ClearCommandErrorText();
	}
}

template <typename TPost>
void PostNativeCommand(int32_t sequence, const CommandCost &estimate, TPost &&post) noexcept
{
	shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
	SetCommandErrorText(estimate);
	if (estimate.Failed()) {
		shared_state->command_error = estimate.GetErrorMessage().base();
		shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
	}

	active_command_sequence = sequence;
	/* Callback numbers are part of the stock OpenTTD wire protocol. Use its
	 * generic null callback and report bridge completion through a local hook. */
	const bool network_command = _networking;
	const bool posted = network_command ? post(static_cast<CommandCallback *>(nullptr)) : post(&TTD3DBridge::OnCommandComplete);
	// Local commands can complete synchronously inside Post. In that case the
	// registered callback has already published the authoritative result.
	if (active_command_sequence != sequence) return;
	if (posted) return; // A deferred execution still owns this request slot.

	active_command_sequence = 0;
	shared_state->command_result = 0;
	if (!estimate.Failed()) {
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
	}
	PublishCommandResponse(sequence);
}

bool RejectPausedLoanCommand(int32_t sequence, Commands command) noexcept
{
	if (!_pause_mode.Any() || IsCommandAllowedWhilePaused(command)) return false;
	const CommandCost result(STR_ERROR_NOT_ALLOWED_WHILE_PAUSED);
	shared_state->command_error = result.GetErrorMessage().base();
	SetCommandErrorText(result);
	PublishCommandResponse(sequence);
	return true;
}

/** Test-only namespace. An invalid or misconfigured instance must never join production. */
struct BridgeInstance {
	std::string suffix;
	std::string quick_save;
	bool valid = false;

	BridgeInstance()
	{
		char token[33]{};
		SetLastError(ERROR_SUCCESS);
		const DWORD length = GetEnvironmentVariableA("TTD3D_BRIDGE_INSTANCE", token, sizeof(token));
		if (length == 0 && GetLastError() == ERROR_ENVVAR_NOT_FOUND) {
			this->valid = true;
			return;
		}
		if (length != 32 || std::string_view(token).find_first_not_of("0123456789abcdef") != std::string_view::npos) return;
		/* Only an absolute, token-specific -c file can opt into private IPC.
		 * A drive-qualified name cannot resolve beneath another save search path. */
		if (_personal_dir.size() < 4 || _personal_dir[1] != ':' || _personal_dir[2] != PATHSEPCHAR ||
				_personal_dir.back() != PATHSEPCHAR || _config_file != _personal_dir + "ttd3d-" + token + ".cfg" ||
				!FileExists(_config_file)) return;
		this->suffix = std::string(".Test.") + token;
		this->quick_save = _personal_dir + "save" PATHSEP + std::string(QUICK_SAVE_NAME);
		this->valid = true;
	}
};

const BridgeInstance &GetBridgeInstance()
{
	static const BridgeInstance instance;
	return instance;
}

bool EnsureMapping() noexcept
{
	if (shared_state != nullptr) return true;
	const auto &instance = GetBridgeInstance();
	if (!instance.valid) return false;
	if (server_mutex_handle == nullptr) {
		const auto server_name = Ttd3dBridge::SERVER_MUTEX_NAME + instance.suffix;
		HANDLE candidate = CreateMutexA(nullptr, FALSE, server_name.c_str());
		if (candidate == nullptr) return false;
		if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(candidate); return false; }
		server_mutex_handle = candidate;
	}
	if (request_mutex_handle == nullptr) {
		const auto request_name = Ttd3dBridge::REQUEST_MUTEX_NAME + instance.suffix;
		request_mutex_handle = CreateMutexA(nullptr, FALSE, request_name.c_str());
		if (request_mutex_handle == nullptr) return false;
		if (!instance.suffix.empty() && GetLastError() == ERROR_ALREADY_EXISTS) {
			CloseHandle(request_mutex_handle);
			request_mutex_handle = nullptr;
			return false;
		}
	}
	const DWORD lock_result = WaitForSingleObject(request_mutex_handle, 0);
	if (lock_result != WAIT_OBJECT_0 && lock_result != WAIT_ABANDONED) return false;

	const auto mapping_name = Ttd3dBridge::SHARED_MEMORY_NAME + instance.suffix;
	mapping_handle = CreateFileMappingA(
		INVALID_HANDLE_VALUE,
		nullptr,
		PAGE_READWRITE,
		0,
		static_cast<DWORD>(sizeof(Ttd3dBridge::SharedState)),
		mapping_name.c_str());
	if (mapping_handle == nullptr) { ReleaseMutex(request_mutex_handle); return false; }
	if (!instance.suffix.empty() && GetLastError() == ERROR_ALREADY_EXISTS) {
		CloseHandle(mapping_handle);
		mapping_handle = nullptr;
		ReleaseMutex(request_mutex_handle);
		return false;
	}

	shared_state = static_cast<Ttd3dBridge::SharedState *>(MapViewOfFile(
		mapping_handle,
		FILE_MAP_ALL_ACCESS,
		0,
		0,
		sizeof(Ttd3dBridge::SharedState)));
	if (shared_state == nullptr) {
		CloseHandle(mapping_handle);
		mapping_handle = nullptr;
		ReleaseMutex(request_mutex_handle);
		return false;
	}
	uint32_t epoch = shared_state->server_epoch + 1;
	if (epoch == 0) epoch = 1;
	std::memset(shared_state, 0, sizeof(*shared_state));
	shared_state->version = Ttd3dBridge::VERSION;
	shared_state->server_epoch = epoch;
	shared_state->map_generation = map_generation;
	std::atomic_thread_fence(std::memory_order_release);
	shared_state->magic = Ttd3dBridge::MAGIC;
	ReleaseMutex(request_mutex_handle);
	return true;
}

void PublishUnavailable(Ttd3dBridge::Status status, int32_t sequence) noexcept
{
	shared_state->tile_count = 0;
	shared_state->vehicle_count = 0;
	shared_state->vehicles_truncated = 0;
	shared_state->vehicle_detail_count = 0;
	shared_state->vehicle_details_truncated = 0;
	shared_state->group_count = 0;
	shared_state->groups_truncated = 0;
	shared_state->autoreplace_rule_count = 0;
	shared_state->autoreplace_rules_truncated = 0;
	shared_state->vehicle_order_count = 0;
	shared_state->vehicle_orders_truncated = 0;
	shared_state->engine_count = 0;
	shared_state->engines_truncated = 0;
	shared_state->cargo_count = 0;
	shared_state->airport_count = 0;
	shared_state->airports_truncated = 0;
	shared_state->rail_type_count = 0;
	shared_state->rail_types_truncated = 0;
	shared_state->road_type_count = 0;
	shared_state->industry_types_truncated = 0;
	shared_state->industry_type_count = 0;
	shared_state->road_types_truncated = 0;
	shared_state->status = static_cast<uint32_t>(status);
	std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
}

void ProcessSingleRailCommand(int32_t sequence, bool remove) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t track = shared_state->request_argument & 0xFFu;
	const uint32_t rail_type_value = (shared_state->request_argument >> 8) & 0xFFu;
	const bool quote_only = (shared_state->request_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	if (Map::SizeX() != 0 && Map::SizeY() != 0 && x >= 0 && y >= 0 &&
		static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY() && track < static_cast<uint32_t>(Track::End) && rail_type_value < RAILTYPE_END) {
		const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
		const RailType rail_type{static_cast<uint8_t>(rail_type_value)};
		const Track rail_track = static_cast<Track>(track);
		const CommandCost estimate = remove
			? Command<Commands::RemoveRail>::Do(DoCommandFlag::QueryCost, tile, rail_track)
			: Command<Commands::BuildRail>::Do(DoCommandFlag::QueryCost, tile, rail_type, rail_track, false);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) {
				shared_state->command_error = estimate.GetErrorMessage().base();
				shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
			}
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return remove
				? Command<Commands::RemoveRail>::Post(callback, tile, rail_track)
				: Command<Commands::BuildRail>::Post(callback, tile, rail_type, rail_track, false);
		});
		return;
	}

	PublishCommandResponse(sequence);
}

void ProcessRailLineCommand(int32_t sequence, bool remove) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
	const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
	const uint32_t track_value = shared_state->request_argument & 0xFFu;
	const uint32_t rail_type_value = (shared_state->request_argument >> 8) & 0xFFu;
	const bool quote_only = (shared_state->request_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	if (Map::SizeX() != 0 && Map::SizeY() != 0 && x >= 0 && y >= 0 && end_x >= 0 && end_y >= 0 &&
		static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY() &&
		static_cast<uint32_t>(end_x) < Map::SizeX() && static_cast<uint32_t>(end_y) < Map::SizeY() &&
		track_value < static_cast<uint32_t>(Track::End) && rail_type_value < RAILTYPE_END) {
		const TileIndex start_tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
		const TileIndex end_tile = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
		const Track track = static_cast<Track>(track_value);
		CommandCost estimate = remove
			? ExtractCommandCost(Command<Commands::RemoveRailLong>::Do(DoCommandFlag::QueryCost, end_tile, start_tile, track))
			: Command<Commands::BuildRailLong>::Do(DoCommandFlag::QueryCost, end_tile, start_tile, RailType{static_cast<uint8_t>(rail_type_value)}, track, false, false);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) {
				shared_state->command_error = estimate.GetErrorMessage().base();
				shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
			}
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return remove
				? Command<Commands::RemoveRailLong>::Post(callback, end_tile, start_tile, track)
				: Command<Commands::BuildRailLong>::Post(callback, end_tile, start_tile, RailType{static_cast<uint8_t>(rail_type_value)}, track, false, false);
		});
		return;
	}

	PublishCommandResponse(sequence);
}

void ProcessSignalCommand(int32_t sequence, bool remove) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t packed_argument = shared_state->request_argument;
	const uint32_t track_value = packed_argument & 0x7u;
	const uint32_t signal_type_value = (packed_argument >> 3) & 0x7u;
	const uint32_t signal_variant_value = (packed_argument >> 6) & 0x1u;
	const bool quote_only = (packed_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	if (Map::SizeX() != 0 && Map::SizeY() != 0 && x >= 0 && y >= 0 &&
		static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY() &&
		track_value < static_cast<uint32_t>(Track::End) &&
		(signal_type_value < static_cast<uint32_t>(SignalType::End) || remove) &&
		signal_variant_value < static_cast<uint32_t>(SignalVariant::End)) {
		const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
		const Track track = static_cast<Track>(track_value);
		const SignalType signal_type = static_cast<SignalType>(signal_type_value);
		const SignalVariant signal_variant = static_cast<SignalVariant>(signal_variant_value);
		CommandCost estimate = remove
			? Command<Commands::RemoveSignal>::Do(DoCommandFlag::QueryCost, tile, track)
			: Command<Commands::BuildSignal>::Do(DoCommandFlag::QueryCost, tile, track, signal_type,
				signal_variant, false, false, false, SignalType::Block, SignalType::Block, 0, 0);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) {
				shared_state->command_error = estimate.GetErrorMessage().base();
				shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
			}
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return remove
				? Command<Commands::RemoveSignal>::Post(callback, tile, track)
				: Command<Commands::BuildSignal>::Post(callback, tile, track, signal_type, signal_variant,
					false, false, false, SignalType::Block, SignalType::Block, 0, 0);
		});
		return;
	}

	PublishCommandResponse(sequence);
}

/** Delegate classic drag-signal construction/removal to OpenTTD's track command. */
void ProcessSignalTrackCommand(int32_t sequence, bool remove) noexcept
{
	const int32_t start_x = shared_state->request_x;
	const int32_t start_y = shared_state->request_y;
	const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
	const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
	const uint32_t packed = shared_state->request_argument;
	const uint32_t track_value = packed & 0x07u;
	const uint32_t signal_type_value = (packed >> 3) & 0x07u;
	const uint32_t signal_variant_value = (packed >> 6) & 0x01u;
	const bool autofill = (packed & 0x80u) != 0;
	const bool quote_only = (packed & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	const int signal_density = _settings_client.gui.drag_signals_density;
	if (Map::SizeX() != 0 && Map::SizeY() != 0 && start_x >= 0 && start_y >= 0 && end_x >= 0 && end_y >= 0 &&
		static_cast<uint32_t>(start_x) < Map::SizeX() && static_cast<uint32_t>(start_y) < Map::SizeY() &&
		static_cast<uint32_t>(end_x) < Map::SizeX() && static_cast<uint32_t>(end_y) < Map::SizeY() &&
		track_value < static_cast<uint32_t>(Track::End) && signal_density >= 1 && signal_density <= 20 &&
		(remove || (signal_type_value < static_cast<uint32_t>(SignalType::End) &&
			signal_variant_value < static_cast<uint32_t>(SignalVariant::End)))) {
		const TileIndex start = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
		const TileIndex end = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
		const Track track = static_cast<Track>(track_value);
		const SignalType signal_type = static_cast<SignalType>(signal_type_value);
		const SignalVariant signal_variant = static_cast<SignalVariant>(signal_variant_value);
		const bool minimise_gaps = !_settings_client.gui.drag_signals_fixed_distance;
		const CommandCost estimate = remove
			? Command<Commands::RemoveSignalLong>::Do(DoCommandFlag::QueryCost, start, end, track, autofill)
			: Command<Commands::BuildSignalLong>::Do(DoCommandFlag::QueryCost, start, end, track,
				signal_type, signal_variant, false, autofill, minimise_gaps,
				static_cast<uint8_t>(signal_density));
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) {
				shared_state->command_error = estimate.GetErrorMessage().base();
				shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
			}
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return remove
				? Command<Commands::RemoveSignalLong>::Post(callback, start, end, track, autofill)
				: Command<Commands::BuildSignalLong>::Post(callback, start, end, track,
					signal_type, signal_variant, false, autofill, minimise_gaps,
					static_cast<uint8_t>(signal_density));
		});
		return;
	}
	PublishCommandResponse(sequence);
}

struct RailStationBridgeGeometry {
	TileIndex start = INVALID_TILE;
	TileIndex end = INVALID_TILE;
	TileArea area{};
	Axis axis = Axis::X;
	uint8_t track_count = 0;
	uint8_t length = 0;
	uint8_t rail_type = 0;
	bool quote_only = false;
	bool adjacent = false;
};

bool TryDecodeRailStationBridgeGeometry(RailStationBridgeGeometry &out) noexcept
{
	const int32_t start_x = shared_state->request_x;
	const int32_t start_y = shared_state->request_y;
	if (shared_state->request_width > INT32_MAX || shared_state->request_height > INT32_MAX) return false;
	const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
	const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
	if (Map::SizeX() == 0 || Map::SizeY() == 0 || start_x < 0 || start_y < 0 || end_x < 0 || end_y < 0 ||
		static_cast<uint32_t>(start_x) >= Map::SizeX() || static_cast<uint32_t>(end_x) >= Map::SizeX() ||
		static_cast<uint32_t>(start_y) >= Map::SizeY() || static_cast<uint32_t>(end_y) >= Map::SizeY()) return false;
	const uint32_t packed = shared_state->request_argument;
	const uint32_t packed_shape = packed & 0xFFu;
	const uint32_t axis = packed_shape & 1u;
	const uint32_t tracks = packed_shape >> 1;
	if (axis > 1 || tracks == 0 || tracks > 64) return false;
	const int32_t dx = std::abs(end_x - start_x) + 1;
	const int32_t dy = std::abs(end_y - start_y) + 1;
	const int32_t length = axis == 0 ? dx : dy;
	const int32_t width = axis == 0 ? dy : dx;
	const uint32_t rail_type = (packed >> 8) & 0xFFu;
	if (width != static_cast<int32_t>(tracks) || length < 1 || length > 64 || rail_type >= RAILTYPE_END) return false;
	const TileIndex start = TileXY(static_cast<uint32_t>(std::min(start_x, end_x)), static_cast<uint32_t>(std::min(start_y, end_y)));
	const TileIndex end = TileXY(static_cast<uint32_t>(std::max(start_x, end_x)), static_cast<uint32_t>(std::max(start_y, end_y)));
	out.start = start;
	out.end = end;
	out.area = TileArea(start, end);
	out.axis = axis == 0 ? Axis::X : Axis::Y;
	out.track_count = static_cast<uint8_t>(tracks);
	out.length = static_cast<uint8_t>(length);
	out.rail_type = static_cast<uint8_t>(rail_type);
	out.quote_only = (packed & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	out.adjacent = (packed & Ttd3dBridge::REQUEST_FLAG_JOIN_ADJACENT) != 0;
	return true;
}

void ProcessRailStationCommand(int32_t sequence, bool remove) noexcept
{
	RailStationBridgeGeometry geometry;
	const bool valid_geometry = TryDecodeRailStationBridgeGeometry(geometry);
	const uint32_t requested_station_id = shared_state->request_station_id;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	const bool picker_origin = !remove &&
		(((shared_state->request_argument & Ttd3dBridge::REQUEST_FLAG_JOIN_ADJACENT) != 0) || requested_station_id != UINT32_MAX);
	const uint32_t expected_map_generation = shared_state->request_expected_map_generation;
	if (picker_origin && (expected_map_generation == 0 || expected_map_generation != map_generation)) {
		shared_state->command_error = Ttd3dBridge::RAIL_STATION_MAP_CHANGED;
		PublishCommandResponse(sequence);
		return;
	}

	const bool explicit_station_id = requested_station_id < UINT16_MAX &&
		Station::GetIfValid(StationID{static_cast<uint16_t>(requested_station_id)}) != nullptr;
	const bool valid_join_target = requested_station_id == UINT32_MAX ||
		requested_station_id == Ttd3dBridge::RAIL_STATION_JOIN_CREATE_NEW || explicit_station_id;
	if (!valid_join_target) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	if (valid_geometry) {
		const StationID station_to_join = !remove && requested_station_id == Ttd3dBridge::RAIL_STATION_JOIN_CREATE_NEW
			? NEW_STATION
			: (!remove && requested_station_id < UINT16_MAX ? StationID{static_cast<uint16_t>(requested_station_id)} : StationID::Invalid());
		CommandCost estimate = remove
			? Command<Commands::RemoveFromRailStation>::Do(DoCommandFlag::QueryCost, geometry.start, geometry.end, false)
			: Command<Commands::BuildRailStation>::Do(DoCommandFlag::QueryCost, geometry.start, RailType{geometry.rail_type}, geometry.axis,
				geometry.track_count, geometry.length, STAT_CLASS_DFLT, 0, station_to_join, geometry.adjacent);
		if (geometry.quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) { shared_state->command_error = estimate.GetErrorMessage().base(); shared_state->command_extra_error = estimate.GetExtraErrorMessage().base(); }
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return remove
				? Command<Commands::RemoveFromRailStation>::Post(callback, geometry.start, geometry.end, false)
				: Command<Commands::BuildRailStation>::Post(callback, geometry.start, RailType{geometry.rail_type}, geometry.axis,
					geometry.track_count, geometry.length, STAT_CLASS_DFLT, 0, station_to_join, geometry.adjacent);
		});
		return;
	}
	PublishCommandResponse(sequence);
}

void ProcessSingleRoadCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t packed_argument = shared_state->request_argument;
	const uint32_t axis_value = packed_argument & 0xFFu;
	const uint32_t road_type_value = (packed_argument >> 8) & 0xFFu;
	const bool quote_only = (packed_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
	const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	if (Map::SizeX() != 0 && Map::SizeY() != 0 && x >= 0 && y >= 0 && end_x >= 0 && end_y >= 0 &&
		static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY() &&
		static_cast<uint32_t>(end_x) < Map::SizeX() && static_cast<uint32_t>(end_y) < Map::SizeY() && axis_value < 2 && road_type_value < ROADTYPE_END) {
		const TileIndex start_tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
		const TileIndex end_tile = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
		const Axis axis = axis_value == 0 ? Axis::X : Axis::Y;
		const RoadType road_type = static_cast<RoadType>(road_type_value);
		if (start_tile == end_tile) {
			const RoadBits pieces = (axis == Axis::X) ? ROAD_X : ROAD_Y;
			const CommandCost estimate = Command<Commands::BuildRoad>::Do(
				DoCommandFlag::QueryCost, start_tile, pieces, road_type,
				DisallowedRoadDirections{}, TownID::Invalid());
			if (quote_only) {
				shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
				shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
				if (estimate.Failed()) {
					shared_state->command_error = estimate.GetErrorMessage().base();
					shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
				}
				SetCommandErrorText(estimate);
				PublishCommandResponse(sequence);
				return;
			}
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::BuildRoad>::Post(
					callback, start_tile, pieces, road_type,
					DisallowedRoadDirections{}, TownID::Invalid());
			});
			return;
		}
		auto estimate_result = Command<Commands::BuildRoadLong>::Do(
			DoCommandFlag::QueryCost, end_tile, start_tile, road_type, axis,
			DisallowedRoadDirections{}, false, false, false);
		const CommandCost &estimate = ExtractCommandCost(estimate_result);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) {
				shared_state->command_error = estimate.GetErrorMessage().base();
				shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
			}
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::BuildRoadLong>::Post(
				callback, end_tile, start_tile, road_type, axis, DisallowedRoadDirections{}, false, false, false);
		});
		return;
	}

	PublishCommandResponse(sequence);
}

void ProcessBuildRailDepotCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t packed = shared_state->request_argument;
	const uint32_t direction = packed & 0xFFu;
	const bool quote_only = (packed & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	const uint32_t rail_type_value = (packed >> 8) & 0xFFu;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (x >= 0 && y >= 0 && static_cast<uint32_t>(x) < Map::SizeX() &&
		static_cast<uint32_t>(y) < Map::SizeY() && direction < static_cast<uint32_t>(DiagDirection::End) && rail_type_value < RAILTYPE_END) {
		const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
		const DiagDirection depot_direction = static_cast<DiagDirection>(direction);
		const CommandCost estimate = Command<Commands::BuildRailDepot>::Do(
			DoCommandFlag::QueryCost, tile, RailType{static_cast<uint8_t>(rail_type_value)}, depot_direction);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) { shared_state->command_error = estimate.GetErrorMessage().base(); shared_state->command_extra_error = estimate.GetExtraErrorMessage().base(); }
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		if (estimate.Succeeded()) {
			/* Best effort: if a plain rail tile already lies directly in front of the
			 * depot entrance, add the connecting X or Y track bit so the depot connects. */
			const TileIndex exit_tile = TileAddByDiagDir(tile, depot_direction);
			if (IsValidTile(exit_tile) && IsPlainRailTile(exit_tile)) {
				const Track connect_track = DiagDirToAxis(depot_direction) == Axis::X ? Track::X : Track::Y;
				Command<Commands::BuildRailLong>::Post(static_cast<CommandCallback *>(nullptr), exit_tile, exit_tile,
					RailType{static_cast<uint8_t>(rail_type_value)}, connect_track, false, false);
			}
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::BuildRailDepot>::Post(callback, tile, RailType{static_cast<uint8_t>(rail_type_value)}, depot_direction);
		});
		return;
	}
	PublishCommandResponse(sequence);
}

void ProcessConvertRailAreaCommand(int32_t sequence, bool force_quote_only = false) noexcept
{
	const int32_t start_x = shared_state->request_x;
	const int32_t start_y = shared_state->request_y;
	const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
	const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
	const uint32_t packed = shared_state->request_argument;
	const uint32_t rail_type_value = (packed >> 8) & 0xFFu;
	const bool diagonal = (packed & 1u) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (Map::SizeX() != 0 && Map::SizeY() != 0 && start_x >= 0 && start_y >= 0 && end_x >= 0 && end_y >= 0 &&
		static_cast<uint32_t>(start_x) < Map::SizeX() && static_cast<uint32_t>(end_x) < Map::SizeX() &&
		static_cast<uint32_t>(start_y) < Map::SizeY() && static_cast<uint32_t>(end_y) < Map::SizeY() && rail_type_value < RAILTYPE_END) {
		const TileIndex start = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
		const TileIndex end = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
		const RailType type{static_cast<uint8_t>(rail_type_value)};
		const CommandCost estimate = Command<Commands::ConvertRail>::Do(DoCommandFlag::QueryCost, end, start, type, diagonal);
		if (force_quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) {
				shared_state->command_error = estimate.GetErrorMessage().base();
				shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
			}
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
		} else {
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::ConvertRail>::Post(callback, end, start, type, diagonal);
			});
		}
		return;
	}
	PublishCommandResponse(sequence);
}

void ProcessConvertRoadAreaCommand(int32_t sequence, bool force_quote_only = false) noexcept
{
	const int32_t start_x = shared_state->request_x;
	const int32_t start_y = shared_state->request_y;
	const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
	const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
	const uint32_t packed = shared_state->request_argument;
	const uint32_t road_type_value = (packed >> 8) & 0xFFu;
	const bool diagonal = (packed & 1u) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (Map::SizeX() != 0 && Map::SizeY() != 0 && start_x >= 0 && start_y >= 0 && end_x >= 0 && end_y >= 0 &&
		static_cast<uint32_t>(start_x) < Map::SizeX() && static_cast<uint32_t>(end_x) < Map::SizeX() &&
		static_cast<uint32_t>(start_y) < Map::SizeY() && static_cast<uint32_t>(end_y) < Map::SizeY() && road_type_value < ROADTYPE_END) {
		const TileIndex start = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
		const TileIndex end = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
		const RoadType type = static_cast<RoadType>(road_type_value);
		const CommandCost estimate = Command<Commands::ConvertRoad>::Do(DoCommandFlag::QueryCost, end, start, type, diagonal);
		if (force_quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) {
				shared_state->command_error = estimate.GetErrorMessage().base();
				shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
			}
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
		} else {
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::ConvertRoad>::Post(callback, end, start, type, diagonal);
			});
		}
		return;
	}
	PublishCommandResponse(sequence);
}

void ProcessBuildTunnelCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t transport_value = shared_state->request_argument & 0xFFu;
	const uint32_t transport_type_value = (shared_state->request_argument >> 8) & 0xFFu;
	const bool quote_only = (shared_state->request_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}
	if (Map::SizeX() != 0 && Map::SizeY() != 0 && x >= 0 && y >= 0 &&
		static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY() && transport_value <= 1 && transport_type_value < static_cast<uint32_t>(transport_value == 0 ? RAILTYPE_END : ROADTYPE_END)) {
		const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
		const TransportType transport = static_cast<TransportType>(transport_value);
		const RailType rail_type{static_cast<uint8_t>(transport_value == 0 ? transport_type_value : 0)};
		const RoadType road_type = static_cast<RoadType>(transport_value == 1 ? transport_type_value : 0);
		const CommandCost estimate = Command<Commands::BuildTunnel>::Do(
			DoCommandFlag::QueryCost, tile, transport, rail_type, road_type);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) { shared_state->command_error = estimate.GetErrorMessage().base(); shared_state->command_extra_error = estimate.GetExtraErrorMessage().base(); }
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::BuildTunnel>::Post(callback, tile, transport, rail_type, road_type);
		});
		return;
	}
	PublishCommandResponse(sequence);
}

struct BridgeRequestGeometry {
	TileIndex start;
	TileIndex end;
	TransportType transport;
	RailType rail_type;
	RoadType road_type;
};

bool DecodeBridgeRequest(BridgeRequestGeometry &geometry) noexcept
{
	const int32_t start_x = shared_state->request_x;
	const int32_t start_y = shared_state->request_y;
	const uint32_t end_x = shared_state->request_width;
	const uint32_t end_y = shared_state->request_height;
	const uint32_t packed = shared_state->request_argument;
	const bool road = (packed & 1u) != 0;
	const uint32_t type = (packed >> 8) & 0xFFu;
	if (start_x < 0 || start_y < 0 || static_cast<uint32_t>(start_x) >= Map::SizeX() ||
		static_cast<uint32_t>(start_y) >= Map::SizeY() || end_x >= Map::SizeX() || end_y >= Map::SizeY() ||
		type >= static_cast<uint32_t>(road ? ROADTYPE_END : RAILTYPE_END)) return false;

	geometry.start = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
	geometry.end = TileXY(end_x, end_y);
	geometry.transport = road ? TransportType::Road : TransportType::Rail;
	geometry.rail_type = road ? INVALID_RAILTYPE : RailType{static_cast<uint8_t>(type)};
	geometry.road_type = road ? static_cast<RoadType>(type) : INVALID_ROADTYPE;
	return true;
}

void PrepareBridgeResponse(Ttd3dBridge::Status status) noexcept
{
	shared_state->bridge_candidate_count = 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(status);
	ClearCommandErrorText();
}

bool CanHandleBridgeRequest(int32_t sequence) noexcept
{
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
	} else if (shared_state->request_expected_map_generation == 0 ||
			shared_state->request_expected_map_generation != map_generation) {
		shared_state->command_error = Ttd3dBridge::BRIDGE_MAP_CHANGED;
	} else if (_game_mode == GameMode::Editor || (_game_mode == GameMode::Normal && Company::IsValidID(_local_company))) {
		return true;
	} else {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
	}
	PublishCommandResponse(sequence);
	return false;
}

void CopyBridgeQuoteResult(const CommandCost &result) noexcept
{
	shared_state->command_result = result.Succeeded() ? 1u : 0u;
	shared_state->command_cost = static_cast<int64_t>(result.GetCost());
	shared_state->command_error = result.GetErrorMessage().base();
	shared_state->command_extra_error = result.GetExtraErrorMessage().base();
	SetCommandErrorText(result);
}

void PublishBridgeCandidates(int32_t sequence) noexcept
{
	static_assert(MAX_BRIDGES == Ttd3dBridge::MAX_BRIDGE_CANDIDATES);
	PrepareBridgeResponse(Ttd3dBridge::Status::BridgeCandidatesReady);
	if (!CanHandleBridgeRequest(sequence)) return;

	BridgeRequestGeometry geometry{};
	if ((shared_state->request_argument & ~0xFF01u) != 0 || !DecodeBridgeRequest(geometry)) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}

	std::vector<BridgeBuildCandidate> candidates;
	CommandCost estimate = QueryBridgeBuildCandidates(geometry.start, geometry.end, geometry.transport,
		geometry.rail_type, geometry.road_type, candidates);
	CopyBridgeQuoteResult(estimate);
	for (const auto &candidate : candidates) {
		auto &out = shared_state->bridge_candidates[shared_state->bridge_candidate_count++];
		out = {};
		out.cost = static_cast<int64_t>(candidate.cost);
		out.speed = candidate.spec->speed;
		out.bridge_type = static_cast<uint8_t>(candidate.index);
		out.flags = _game_mode == GameMode::Editor ? 0 : Ttd3dBridge::BRIDGE_CANDIDATE_SHOW_COST;
		CopyUtf8Text(out.name, StripOpenTTDControlCodes(GetString(candidate.spec->material)));
		CopyUtf8Text(out.display_text, StripOpenTTDControlCodes(GetBridgeBuildCandidateText(candidate, geometry.transport)));
	}
	PublishCommandResponse(sequence);
}

void ProcessBuildBridgeCommand(int32_t sequence) noexcept
{
	const uint32_t packed = shared_state->request_argument;
	const BridgeType bridge_type = (packed >> 1) & 0x7Fu;
	PrepareBridgeResponse(Ttd3dBridge::Status::CommandComplete);
	if (!CanHandleBridgeRequest(sequence)) return;

	BridgeRequestGeometry geometry{};
	if (bridge_type >= MAX_BRIDGES || (packed & ~(0xFFFFu | Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY)) != 0 ||
		!DecodeBridgeRequest(geometry)) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}

	if ((packed & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0) {
		std::vector<BridgeBuildCandidate> candidates;
		CommandCost estimate = QueryBridgeBuildCandidates(geometry.start, geometry.end, geometry.transport,
			geometry.rail_type, geometry.road_type, candidates);
		if (estimate.Succeeded()) {
			const uint span = GetTunnelBridgeLength(geometry.start, geometry.end);
			estimate = CheckBridgeAvailability(bridge_type, span);
			if (estimate.Succeeded()) {
				const auto selected = std::ranges::find(candidates, bridge_type, &BridgeBuildCandidate::index);
				assert(selected != candidates.end());
				estimate = CommandCost(ExpensesType::Construction, selected->cost);
			}
		}
		CopyBridgeQuoteResult(estimate);
		PublishCommandResponse(sequence);
		return;
	}

	CommandCost estimate = Command<Commands::BuildBridge>::Do(
		CommandFlagsToDCFlags(GetCommandFlags<Commands::BuildBridge>()), geometry.end, geometry.start,
		geometry.transport, bridge_type, geometry.rail_type, geometry.road_type);
	if (estimate.Failed()) {
		CopyBridgeQuoteResult(estimate);
		PublishCommandResponse(sequence);
		return;
	}
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::BuildBridge>::Post(STR_ERROR_CAN_T_BUILD_BRIDGE_HERE, callback, geometry.end, geometry.start,
			geometry.transport, bridge_type, geometry.rail_type, geometry.road_type);
	});
}

void ProcessFoundTownCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (_game_mode != GameMode::Editor || x < 0 || y < 0 ||
		static_cast<uint32_t>(x) >= Map::SizeX() || static_cast<uint32_t>(y) >= Map::SizeY()) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	const TownSize size = TownSize::Small;
	const bool city = false;
	const TownLayout layout = TownLayout::Original;
	const bool random_location = false;
	const uint32_t name_parts = 0;
	const std::string name = fmt::format("TTD3D-{}-{}", x, y);
	auto estimate_result = Command<Commands::FoundTown>::Do(
		DoCommandFlag::QueryCost, tile, size, city, layout, random_location, name_parts, name);
	const CommandCost &estimate = std::get<0>(estimate_result);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::FoundTown>::Post(callback, tile, size, city, layout, random_location, name_parts, name);
	});
}

void ProcessBuildEditorIndustryCommand(int32_t sequence) noexcept
{
	const uint32_t x = static_cast<uint32_t>(shared_state->request_x);
	const uint32_t y = static_cast<uint32_t>(shared_state->request_y);
	const uint32_t packed = shared_state->request_argument;
	const IndustryType type = static_cast<IndustryType>(packed & 0xFFu);
	const uint32_t layout = (packed >> 8) & 0xFFu;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (_game_mode != GameMode::Editor || x >= Map::SizeX() || y >= Map::SizeY() || type >= NUM_INDUSTRYTYPES) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const IndustrySpec *spec = GetIndustrySpec(type);
	if (spec == nullptr || !spec->enabled || layout >= spec->layouts.size()) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex tile = TileXY(x, y);
	const uint32_t seed = InteractiveRandom();
	const CommandCost estimate = Command<Commands::BuildIndustry>::Do(
		DoCommandFlag::QueryCost, tile, type, layout, false, seed);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::BuildIndustry>::Post(callback, tile, type, layout, false, seed);
	});
}

void ProcessQueryBridgeSpec(int32_t sequence) noexcept
{
	const uint32_t packed = shared_state->request_argument;
	const BridgeType bridge_type = packed & 0xFFu;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->request_width = 0;
	shared_state->request_height = 0;
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	std::memset(shared_state->command_error_text, 0, sizeof(shared_state->command_error_text));
	std::memset(shared_state->command_extra_error_text, 0, sizeof(shared_state->command_extra_error_text));
	if (bridge_type >= MAX_BRIDGES) {
		PublishCommandResponse(sequence);
		return;
	}

	const BridgeSpec *spec = GetBridgeSpec(bridge_type);
	shared_state->command_result = 1;
	shared_state->command_cost = spec->speed;
	shared_state->command_error = static_cast<uint32_t>(spec->avail_year.base());
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->request_width = (static_cast<uint32_t>(spec->max_length) << 16) | spec->min_length;
	shared_state->request_height = CheckBridgeAvailability(bridge_type, static_cast<uint32_t>(spec->min_length) + 2).Succeeded() ? 1u : 0u;
	try {
		const std::string name = GetString(spec->material);
		CopyUtf8Text(shared_state->command_error_text, name);
	} catch (...) {
		std::memset(shared_state->command_error_text, 0, sizeof(shared_state->command_error_text));
	}
	(void)(packed & 0x100u); // Road and rail share the bridge material, speed and span specification.
	PublishCommandResponse(sequence);
}

void ProcessBuildEditorObjectCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const ObjectType type = static_cast<ObjectType>(shared_state->request_argument & 0xFFFFu);
	const uint8_t view = static_cast<uint8_t>((shared_state->request_argument >> 16) & 0xFFu);
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (_game_mode != GameMode::Editor || x < 0 || y < 0 ||
		static_cast<uint32_t>(x) >= Map::SizeX() || static_cast<uint32_t>(y) >= Map::SizeY() || type >= ObjectSpec::Count()) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const ObjectSpec *spec = ObjectSpec::Get(type);
	if (spec == nullptr || !spec->IsEnabled() || !spec->IsEverAvailable() || view >= spec->views) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	const CommandCost estimate = Command<Commands::BuildObject>::Do(DoCommandFlag::QueryCost, tile, type, view);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::BuildObject>::Post(callback, tile, type, view);
	});
}

void ProcessBuyTrainCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t requested_engine = shared_state->request_argument;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (x >= 0 && y >= 0 && static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY()) {
		EngineID engine_id = EngineID::Invalid();
		if (requested_engine == UINT32_MAX) {
			for (const Engine *engine : Engine::IterateType(VehicleType::Train)) {
				if (engine->VehInfo<RailVehicleInfo>().railveh_type != RailVehicleType::Wagon &&
					IsEngineBuildable(engine->index, VehicleType::Train, _current_company)) {
					engine_id = engine->index;
					break;
				}
			}
		} else if (requested_engine <= UINT16_MAX) {
			engine_id = EngineID{static_cast<uint16_t>(requested_engine)};
		}
		if (engine_id != EngineID::Invalid()) {
			const TileIndex depot = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
			auto estimate_result = Command<Commands::BuildVehicle>::Do(
				DoCommandFlag::QueryCost, depot, engine_id, true, INVALID_CARGO, ClientID::Invalid);
			const CommandCost &estimate = ExtractCommandCost(estimate_result);
			train_build_epoch = shared_state->server_epoch;
			train_build_generation = map_generation;
			train_build_tile = depot.base();
			train_build_engine = engine_id.base();
			train_build_company = _current_company.base();
			pending_train_build = _networking;
			train_build_outcome_unknown = false;
			PostNativeCommand(sequence, estimate, [&](auto) {
				return _networking
					? Command<Commands::BuildVehicle>::Post(static_cast<CommandCallback *>(nullptr), depot, engine_id, true, INVALID_CARGO, ClientID::Invalid)
					: Command<Commands::BuildVehicle>::Post(&TTD3DBridge::OnTrainBuilt, depot, engine_id, true, INVALID_CARGO, ClientID::Invalid);
			});
			if (active_command_sequence != sequence) pending_train_build = false;
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessMoveRailVehicleCommand(int32_t sequence) noexcept
{
	const int32_t source_id = shared_state->request_x;
	const int32_t destination_id = shared_state->request_y;
	const bool detach = (shared_state->request_argument & 0x02u) != 0;
	const bool move_chain = (shared_state->request_argument & 0x01u) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (source_id >= 0 && source_id <= UINT16_MAX && destination_id >= 0 && destination_id <= UINT16_MAX) {
		const VehicleID source{static_cast<uint16_t>(source_id)};
		const Vehicle *source_vehicle = Vehicle::GetIfValid(source);
		const VehicleID destination = detach ? VehicleID::Invalid() : VehicleID{static_cast<uint16_t>(destination_id)};
		const Vehicle *destination_vehicle = detach ? nullptr : Vehicle::GetIfValid(destination);
		if (source_vehicle != nullptr && source_vehicle->type == VehicleType::Train &&
			(detach || (destination_vehicle != nullptr && destination_vehicle->type == VehicleType::Train))) {
			const CommandCost estimate = Command<Commands::MoveRailVehicle>::Do(
				DoCommandFlag::QueryCost, source, destination, move_chain);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::MoveRailVehicle>::Post(callback,
					detach ? source_vehicle->tile : destination_vehicle->tile, source, destination, move_chain);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessSellTrainVehicleCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_id = shared_state->request_x;
	const bool sell_chain = (shared_state->request_argument & Ttd3dBridge::SELL_TRAIN_CHAIN) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_id >= 0 && vehicle_id <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_id)});
		if (vehicle != nullptr && vehicle->type == VehicleType::Train) {
			const CommandCost estimate = Command<Commands::SellVehicle>::Do(
				DoCommandFlag::QueryCost, vehicle->index, sell_chain, false, ClientID::Invalid);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::SellVehicle>::Post(callback, vehicle->tile, vehicle->index,
					sell_chain, false, ClientID::Invalid);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessCloneVehicleCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const bool share_orders = (shared_state->request_argument & Ttd3dBridge::CLONE_VEHICLE_SHARE_ORDERS) != 0;
	const bool use_explicit_tile = (shared_state->request_argument & Ttd3dBridge::CLONE_VEHICLE_USE_EXPLICIT_TILE) != 0;
	const uint32_t dest_x = shared_state->request_width;
	const uint32_t dest_y = shared_state->request_height;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			TileIndex dest_tile = vehicle->tile;
			if (use_explicit_tile) {
				if (Map::SizeX() == 0 || Map::SizeY() == 0 || dest_x >= Map::SizeX() || dest_y >= Map::SizeY()) {
					PublishCommandResponse(sequence);
					return;
				}
				dest_tile = TileXY(dest_x, dest_y);
			}
			const CommandCost estimate = std::get<0>(Command<Commands::CloneVehicle>::Do(
				DoCommandFlag::QueryCost, dest_tile, vehicle->index, share_orders));
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::CloneVehicle>::Post(callback, dest_tile, vehicle->index, share_orders);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessBuildRoadDepotCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t packed = shared_state->request_argument;
	const uint32_t direction = packed & 0xFFu;
	const bool quote_only = (packed & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	const uint32_t road_type_value = (packed >> 8) & 0xFFu;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (x >= 0 && y >= 0 && static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY() &&
		direction < static_cast<uint32_t>(DiagDirection::End) && road_type_value < ROADTYPE_END) {
		const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
		const RoadType road_type = static_cast<RoadType>(road_type_value);
		const DiagDirection depot_direction = static_cast<DiagDirection>(direction);
		const CommandCost estimate = Command<Commands::BuildRoadDepot>::Do(
			DoCommandFlag::QueryCost, tile, road_type, depot_direction);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) { shared_state->command_error = estimate.GetErrorMessage().base(); shared_state->command_extra_error = estimate.GetExtraErrorMessage().base(); }
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		if (estimate.Succeeded()) {
			/* Best effort: if a road of the same type already lies in front of the depot
			 * entrance, add the spur bit facing the depot so it connects automatically. */
			const TileIndex exit_tile = TileAddByDiagDir(tile, depot_direction);
			const RoadTramType rtt = GetRoadTramType(road_type);
			if (IsValidTile(exit_tile) && IsNormalRoadTile(exit_tile) && GetRoadBits(exit_tile, rtt) != RoadBits{}) {
				const RoadBits spur = DiagDirToRoadBits(ReverseDiagDir(depot_direction));
				Command<Commands::BuildRoad>::Post(static_cast<CommandCallback *>(nullptr), exit_tile, spur, road_type,
					DisallowedRoadDirections{}, TownID::Invalid());
			}
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::BuildRoadDepot>::Post(callback, tile, road_type, depot_direction);
		});
		return;
	}
	PublishCommandResponse(sequence);
}

void ProcessBuildRailWaypointCommand(int32_t sequence, bool force_quote_only = false) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t waypoint_options = shared_state->request_argument & 0x7Fu;
	const uint32_t axis_value = waypoint_options & 0x01u;
	const uint32_t track_count = (waypoint_options >> 1) + 1;
	const bool quote_only = force_quote_only || (shared_state->request_argument & 0x80u) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (x < 0 || y < 0 || static_cast<uint32_t>(x) >= Map::SizeX() || static_cast<uint32_t>(y) >= Map::SizeY() ||
		track_count > std::numeric_limits<uint8_t>::max()) {
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	const Axis axis = static_cast<Axis>(axis_value);
	const uint8_t width = static_cast<uint8_t>(axis == Axis::X ? 1 : track_count);
	const uint8_t height = static_cast<uint8_t>(axis == Axis::X ? track_count : 1);
	if (static_cast<uint64_t>(x) + width > Map::SizeX() || static_cast<uint64_t>(y) + height > Map::SizeY()) {
		PublishCommandResponse(sequence);
		return;
	}
	const CommandCost estimate = Command<Commands::BuildRailWaypoint>::Do(
		DoCommandFlag::QueryCost, tile, axis, width, height, STAT_CLASS_WAYP, 0, StationID::Invalid(), false);
	if (quote_only) {
		shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
		shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
		if (estimate.Failed()) {
			shared_state->command_error = estimate.GetErrorMessage().base();
			shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
		}
		SetCommandErrorText(estimate);
		PublishCommandResponse(sequence);
		return;
	}
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::BuildRailWaypoint>::Post(
			callback, tile, axis, width, height, STAT_CLASS_WAYP, 0, StationID::Invalid(), false);
	});
}

void ProcessRemoveRailWaypointCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t waypoint_options = shared_state->request_argument & 0x7Fu;
	const uint32_t axis_value = waypoint_options & 0x01u;
	const uint32_t track_count = (waypoint_options >> 1) + 1;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (x < 0 || y < 0 || static_cast<uint32_t>(x) >= Map::SizeX() || static_cast<uint32_t>(y) >= Map::SizeY() ||
		track_count > std::numeric_limits<uint8_t>::max()) {
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	const uint8_t width = static_cast<uint8_t>(axis_value == 0 ? 1 : track_count);
	const uint8_t height = static_cast<uint8_t>(axis_value == 0 ? track_count : 1);
	if (static_cast<uint64_t>(x) + width > Map::SizeX() || static_cast<uint64_t>(y) + height > Map::SizeY()) {
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex end = TileXY(static_cast<uint32_t>(x) + width - 1, static_cast<uint32_t>(y) + height - 1);
	const bool quote_only = (shared_state->request_argument & (Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY | 0x80u)) != 0;
	const CommandCost estimate = Command<Commands::RemoveFromRailWaypoint>::Do(
		DoCommandFlag::QueryCost, tile, end, true);
	if (quote_only) {
		shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
		shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
		if (estimate.Failed()) {
			shared_state->command_error = estimate.GetErrorMessage().base();
			shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
		}
		SetCommandErrorText(estimate);
		PublishCommandResponse(sequence);
		return;
	}
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::RemoveFromRailWaypoint>::Post(callback, tile, end, true);
	});
}

void ProcessBuyRoadVehicleCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t requested_engine = shared_state->request_argument;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (x >= 0 && y >= 0 && static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY()) {
		EngineID engine_id = EngineID::Invalid();
		const RoadTypes available_road_types = Company::IsValidID(_current_company)
			? GetCompanyRoadTypes(_current_company) : GetRoadTypes(true);
		if (requested_engine == UINT32_MAX) {
			for (const Engine *engine : Engine::IterateType(VehicleType::Road)) {
				if (available_road_types.Test(engine->VehInfo<RoadVehicleInfo>().roadtype) &&
					IsEngineBuildable(engine->index, VehicleType::Road, _current_company)) {
					engine_id = engine->index;
					break;
				}
			}
		} else if (requested_engine <= UINT16_MAX) {
			engine_id = EngineID{static_cast<uint16_t>(requested_engine)};
		}
		const Engine *engine = Engine::GetIfValid(engine_id);
		if (engine != nullptr && engine->type == VehicleType::Road &&
			available_road_types.Test(engine->VehInfo<RoadVehicleInfo>().roadtype) &&
			IsEngineBuildable(engine_id, VehicleType::Road, _current_company)) {
			const TileIndex depot = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
			auto estimate_result = Command<Commands::BuildVehicle>::Do(
				DoCommandFlag::QueryCost, depot, engine_id, true, INVALID_CARGO, ClientID::Invalid);
			const CommandCost &estimate = ExtractCommandCost(estimate_result);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::BuildVehicle>::Post(
					callback, depot, engine_id, true, INVALID_CARGO, ClientID::Invalid);
			});
			return;
		}
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		CopyUtf8Text(shared_state->command_error_text, "Selected road or tram vehicle is not buildable");
	}
	PublishCommandResponse(sequence);
}

void ProcessShipCommand(int32_t sequence, Ttd3dBridge::RequestKind kind) noexcept
{
	shared_state->command_sign_id = Ttd3dBridge::DOCK_QUOTE_NONE;
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t argument = shared_state->request_argument;
	shared_state->command_result = 0; shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base(); shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) { shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED; PublishCommandResponse(sequence); return; }
	if (x < 0 || y < 0 || static_cast<uint32_t>(x) >= Map::SizeX() || static_cast<uint32_t>(y) >= Map::SizeY()) { PublishCommandResponse(sequence); return; }
	const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	if (kind == Ttd3dBridge::RequestKind::BuildDock) {
		const bool quote_only = (argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
		TileIndex target_tile = tile;
		CommandCost estimate = Command<Commands::BuildDock>::Do(DoCommandFlag::QueryCost, target_tile, StationID::Invalid(), false);
		if (estimate.Failed()) {
			/* Auto-snap to an adjacent valid sloped shore tile if the player clicked the water or flat bank beside it. */
			for (DiagDirection d : {DiagDirection::NE, DiagDirection::SE, DiagDirection::SW, DiagDirection::NW}) {
				const TileIndex cand = TileAddByDiagDir(tile, d);
				if (!IsValidTile(cand)) continue;
				const CommandCost cand_est = Command<Commands::BuildDock>::Do(DoCommandFlag::QueryCost, cand, StationID::Invalid(), false);
				if (cand_est.Succeeded()) {
					target_tile = cand;
					estimate = cand_est;
					break;
				}
			}
		}
		if (quote_only) {
			if (estimate.Succeeded()) {
				const DiagDirection direction = ReverseDiagDir(GetInclinedSlopeDirection(GetTileSlope(target_tile)));
				shared_state->command_sign_id = Ttd3dBridge::DOCK_QUOTE_VALID | TileX(target_tile) | (TileY(target_tile) << Ttd3dBridge::DOCK_QUOTE_Y_SHIFT) |
					(static_cast<uint32_t>(direction) << Ttd3dBridge::DOCK_QUOTE_DIRECTION_SHIFT);
			}
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) {
				shared_state->command_error = estimate.GetErrorMessage().base();
				shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
				CopyUtf8Text(shared_state->command_error_text, "Dock requires a sloped shore tile facing water (use Raise Land on the bank)");
			} else {
				SetCommandErrorText(estimate);
			}
			PublishCommandResponse(sequence);
			return;
		}
		if (estimate.Failed()) {
			shared_state->command_error = estimate.GetErrorMessage().base();
			shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
			CopyUtf8Text(shared_state->command_error_text, "Dock requires a sloped shore tile facing water (use Raise Land on the bank)");
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) { return Command<Commands::BuildDock>::Post(callback, target_tile, StationID::Invalid(), false); });
	} else if (kind == Ttd3dBridge::RequestKind::BuildShipDepot && (argument & ~Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) < 2) {
		const bool quote_only = (argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
		const Axis axis = static_cast<Axis>(argument & ~Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY);
		const CommandCost estimate = Command<Commands::BuildShipDepot>::Do(DoCommandFlag::QueryCost, tile, axis);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) { shared_state->command_error = estimate.GetErrorMessage().base(); shared_state->command_extra_error = estimate.GetExtraErrorMessage().base(); }
			SetCommandErrorText(estimate); PublishCommandResponse(sequence); return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) { return Command<Commands::BuildShipDepot>::Post(callback, tile, axis); });
	} else if (kind == Ttd3dBridge::RequestKind::BuyShip) {
		EngineID engine_id = EngineID::Invalid();
		if (argument == UINT32_MAX) {
			for (const Engine *engine : Engine::IterateType(VehicleType::Ship)) if (IsEngineBuildable(engine->index, VehicleType::Ship, _current_company)) { engine_id = engine->index; break; }
		} else if (argument <= UINT16_MAX) engine_id = EngineID{static_cast<uint16_t>(argument)};
		if (engine_id != EngineID::Invalid() && IsEngineBuildable(engine_id, VehicleType::Ship, _current_company)) {
			auto result = Command<Commands::BuildVehicle>::Do(DoCommandFlag::QueryCost, tile, engine_id, true, INVALID_CARGO, ClientID::Invalid);
			const CommandCost &estimate = ExtractCommandCost(result);
			PostNativeCommand(sequence, estimate, [&](auto callback) { return Command<Commands::BuildVehicle>::Post(callback, tile, engine_id, true, INVALID_CARGO, ClientID::Invalid); });
		} else {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			CopyUtf8Text(shared_state->command_error_text, "Selected ship is not buildable");
			PublishCommandResponse(sequence);
		}
	}
}

void ProcessAirCommand(int32_t sequence, Ttd3dBridge::RequestKind kind) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t argument = shared_state->request_argument;
	shared_state->command_result = 0; shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base(); shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) { shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED; PublishCommandResponse(sequence); return; }
	if (x < 0 || y < 0 || static_cast<uint32_t>(x) >= Map::SizeX() || static_cast<uint32_t>(y) >= Map::SizeY()) { PublishCommandResponse(sequence); return; }
	const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	if (kind == Ttd3dBridge::RequestKind::BuildAirport) {
		const bool quote_only = (argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
		if ((argument & ~Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) > UINT16_MAX) { PublishCommandResponse(sequence); return; }
		const uint8_t airport_type = static_cast<uint8_t>(argument & 0xFFu);
		const uint8_t airport_layout = static_cast<uint8_t>((argument >> 8) & 0xFFu);
		const CommandCost estimate = Command<Commands::BuildAirport>::Do(DoCommandFlag::QueryCost, tile, airport_type, airport_layout, StationID::Invalid(), false);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) { shared_state->command_error = estimate.GetErrorMessage().base(); shared_state->command_extra_error = estimate.GetExtraErrorMessage().base(); }
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) { return Command<Commands::BuildAirport>::Post(callback, tile, airport_type, airport_layout, StationID::Invalid(), false); });
	} else if (kind == Ttd3dBridge::RequestKind::BuyAircraft) {
		EngineID engine_id = EngineID::Invalid();
		if (argument == UINT32_MAX) {
			for (const Engine *engine : Engine::IterateType(VehicleType::Aircraft)) if (IsEngineBuildable(engine->index, VehicleType::Aircraft, _current_company)) { engine_id = engine->index; break; }
		} else if (argument <= UINT16_MAX) engine_id = EngineID{static_cast<uint16_t>(argument)};
		if (engine_id != EngineID::Invalid() && IsEngineBuildable(engine_id, VehicleType::Aircraft, _current_company)) {
			TileIndex hangar_tile = tile;
			if (!IsHangarTile(hangar_tile) && IsAirportTile(hangar_tile)) {
				const Station *st = Station::GetByTile(hangar_tile);
				if (st != nullptr && st->airport.GetNumHangars() > 0) {
					hangar_tile = st->airport.GetHangarTile(0);
				}
			}
			auto result = Command<Commands::BuildVehicle>::Do(DoCommandFlag::QueryCost, hangar_tile, engine_id, true, INVALID_CARGO, ClientID::Invalid);
			const CommandCost &estimate = ExtractCommandCost(result);
			PostNativeCommand(sequence, estimate, [&](auto callback) { return Command<Commands::BuildVehicle>::Post(callback, hangar_tile, engine_id, true, INVALID_CARGO, ClientID::Invalid); });
		} else {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			CopyUtf8Text(shared_state->command_error_text, "Selected aircraft is not buildable");
			PublishCommandResponse(sequence);
		}
	}
}

void ProcessBuildRoadStopCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t packed = shared_state->request_argument;
	const bool quote_only = (packed & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	const uint32_t road_type_value = (packed >> 8) & 0xFFu;
	const RoadStopType stop_type = (packed & 1u) != 0 ? RoadStopType::Truck : RoadStopType::Bus;
	const uint32_t direction = (packed >> 1) & 3u;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (x >= 0 && y >= 0 && static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY() && road_type_value < ROADTYPE_END) {
		const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
		const RoadType road_type = static_cast<RoadType>(road_type_value);
		DiagDirection entrance = static_cast<DiagDirection>(direction);
		bool is_drive_through = ((packed & (1u << 3)) != 0) || RoadTypeIsTram(road_type);
		const RoadTramType rtt = GetRoadTramType(road_type);
		if (IsNormalRoadTile(tile)) {
			const RoadBits existing = GetRoadBits(tile, rtt);
			if (existing != RoadBits{}) {
				/* Clicking an existing straight road auto-switches to an axis-aligned
				 * drive-through stop even if the tool was in Bay mode. */
				if ((existing & ROAD_Y) == RoadBits{}) {
					is_drive_through = true;
					entrance = DiagDirection::NE;
				} else if ((existing & ROAD_X) == RoadBits{}) {
					is_drive_through = true;
					entrance = DiagDirection::SE;
				}
			}
		}
		auto has_adjacent_road = [&](DiagDirection dir) -> bool {
			const TileIndex adj = TileAddByDiagDir(tile, dir);
			return IsValidTile(adj) && IsNormalRoadTile(adj) && GetRoadBits(adj, rtt) != RoadBits{};
		};
		if (!is_drive_through && !has_adjacent_road(entrance)) {
			/* Auto-orient bay stop toward an adjacent road of matching type so roadside placement connects cleanly. */
			for (DiagDirection cand : {DiagDirection::NE, DiagDirection::SE, DiagDirection::SW, DiagDirection::NW}) {
				if (!has_adjacent_road(cand)) continue;
				const CommandCost cand_est = Command<Commands::BuildRoadStop>::Do(
					DoCommandFlag::QueryCost, tile, 1, 1, stop_type, false, cand, road_type,
					ROADSTOP_CLASS_DFLT, 0, StationID::Invalid(), false);
				if (cand_est.Succeeded()) {
					entrance = cand;
					break;
				}
			}
		}
		const CommandCost estimate = Command<Commands::BuildRoadStop>::Do(
			DoCommandFlag::QueryCost, tile, 1, 1, stop_type, is_drive_through, entrance, road_type,
			ROADSTOP_CLASS_DFLT, 0, StationID::Invalid(), false);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) { shared_state->command_error = estimate.GetErrorMessage().base(); shared_state->command_extra_error = estimate.GetExtraErrorMessage().base(); }
			SetCommandErrorText(estimate); PublishCommandResponse(sequence); return;
		}
		if (estimate.Succeeded()) {
			/* Best effort: if a normal road of the same type already lies beside the stop
			 * entrance (bay stop) or either axis end (drive-through stop), add the facing
			 * spur bit so the stop connects automatically. */
			auto connect_exit = [&](DiagDirection dir) {
				const TileIndex exit_tile = TileAddByDiagDir(tile, dir);
				if (IsValidTile(exit_tile) && IsNormalRoadTile(exit_tile) && GetRoadBits(exit_tile, rtt) != RoadBits{}) {
					const RoadBits spur = DiagDirToRoadBits(ReverseDiagDir(dir));
					Command<Commands::BuildRoad>::Post(static_cast<CommandCallback *>(nullptr), exit_tile, spur, road_type,
						DisallowedRoadDirections{}, TownID::Invalid());
				}
			};
			if (is_drive_through) {
				if (DiagDirToAxis(entrance) == Axis::X) {
					connect_exit(DiagDirection::NE);
					connect_exit(DiagDirection::SW);
				} else {
					connect_exit(DiagDirection::SE);
					connect_exit(DiagDirection::NW);
				}
			} else {
				connect_exit(entrance);
			}
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::BuildRoadStop>::Post(callback, tile, 1, 1, stop_type, is_drive_through, entrance,
				road_type, ROADSTOP_CLASS_DFLT, 0, StationID::Invalid(), false);
		});
		return;
	}
	PublishCommandResponse(sequence);
}

void ProcessSellRoadVehicleCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->type == VehicleType::Road && vehicle->IsPrimaryVehicle()) {
			const CommandCost estimate = Command<Commands::SellVehicle>::Do(
				DoCommandFlag::QueryCost, vehicle->index, false, false, ClientID::Invalid);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::SellVehicle>::Post(
					callback, vehicle->tile, vehicle->index, false, false, ClientID::Invalid);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessSellShipCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->type == VehicleType::Ship && vehicle->IsPrimaryVehicle()) {
			const CommandCost estimate = Command<Commands::SellVehicle>::Do(
				DoCommandFlag::QueryCost, vehicle->index, false, false, ClientID::Invalid);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::SellVehicle>::Post(
					callback, vehicle->tile, vehicle->index, false, false, ClientID::Invalid);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessSellAircraftCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->type == VehicleType::Aircraft && vehicle->IsPrimaryVehicle()) {
			const CommandCost estimate = Command<Commands::SellVehicle>::Do(
				DoCommandFlag::QueryCost, vehicle->index, false, false, ClientID::Invalid);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::SellVehicle>::Post(
					callback, vehicle->tile, vehicle->index, false, false, ClientID::Invalid);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessRefitVehicleCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const int32_t cargo_value = shared_state->request_y;
	const uint32_t subtype_value = shared_state->request_argument;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && cargo_value >= 0 && cargo_value < static_cast<int32_t>(NUM_CARGO) && subtype_value <= UINT8_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		const CargoType cargo = static_cast<CargoType>(cargo_value);
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle() && CargoSpec::Get(cargo)->IsValid()) {
			auto estimate_result = Command<Commands::RefitVehicle>::Do(
				DoCommandFlag::QueryCost, vehicle->index, cargo, static_cast<uint8_t>(subtype_value), false, false, 0);
			const CommandCost &estimate = ExtractCommandCost(estimate_result);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::RefitVehicle>::Post(callback, vehicle->tile, vehicle->index,
					cargo, static_cast<uint8_t>(subtype_value), false, false, 0);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessListEntities(int32_t sequence) noexcept
{
	const int32_t kind_value = shared_state->request_x;
	const uint32_t offset = static_cast<uint32_t>(std::max(shared_state->request_y, 0));
	const uint32_t limit = std::clamp(shared_state->request_argument, 1u, Ttd3dBridge::MAX_REGION_ENTITIES);
	shared_state->entity_count = 0;
	shared_state->entity_directory_offset = offset;
	shared_state->entity_directory_total_count = 0;
	std::memset(shared_state->entities, 0, sizeof(shared_state->entities));
	auto matches = [kind_value](Ttd3dBridge::EntityKind kind) {
		return kind_value == 0 || kind_value == static_cast<int32_t>(kind);
	};
	if (kind_value < 0 || kind_value > static_cast<int32_t>(Ttd3dBridge::EntityKind::Town)) {
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::InvalidRequest);
		PublishCommandResponse(sequence);
		return;
	}
	for (const Town *town : Town::Iterate()) { (void)town; if (matches(Ttd3dBridge::EntityKind::Town)) ++shared_state->entity_directory_total_count; }
	for (const Industry *industry : Industry::Iterate()) { (void)industry; if (matches(Ttd3dBridge::EntityKind::Industry)) ++shared_state->entity_directory_total_count; }
	for (const Station *station : Station::Iterate()) { (void)station; if (matches(Ttd3dBridge::EntityKind::Station)) ++shared_state->entity_directory_total_count; }
	uint32_t index = 0;
	auto append = [&](Ttd3dBridge::EntityKind kind, uint32_t id, uint32_t parent_id, uint32_t metric_a,
		uint32_t metric_b, uint32_t metric_c, uint32_t metric_d, uint8_t owner, std::string_view name,
		uint64_t accepted, uint64_t rated, int32_t tile_x, int32_t tile_y, uint16_t reserved = 0) {
		if (index++ < offset || shared_state->entity_count >= limit) return;
		auto &record = shared_state->entities[shared_state->entity_count++];
		std::memset(&record, 0, sizeof(record));
		record.id = id; record.parent_id = parent_id; record.metric_a = metric_a; record.metric_b = metric_b;
		record.metric_c = metric_c; record.metric_d = metric_d; record.kind = static_cast<uint8_t>(kind);
		record.owner = owner; record.reserved = reserved; record.cargo_acceptance_mask = accepted; record.cargo_rating_mask = rated;
		record.tile_x = tile_x; record.tile_y = tile_y;
		const size_t length = std::min(name.size(), sizeof(record.name) - 1);
		std::memcpy(record.name, name.data(), length);
	};
	index = 0;
	for (const Town *town : Town::Iterate()) if (matches(Ttd3dBridge::EntityKind::Town)) {
		uint32_t metric_c = 0, metric_d = 0;
		uint16_t flags = 0;
		FillTownEntityMetrics(town, metric_c, metric_d, flags);
		append(Ttd3dBridge::EntityKind::Town, town->index.base(), 0xFFFFFFFFu, town->cache.population,
			town->cache.num_houses, metric_c, metric_d, INVALID_OWNER.base(), town->GetCachedName(), 0, 0,
			TileX(town->xy), TileY(town->xy), flags);
	}
	for (const Industry *industry : Industry::Iterate()) if (matches(Ttd3dBridge::EntityKind::Industry)) {
		uint32_t rate = 0, waiting = 0, metric_c = 0, metric_d = 0;
		uint16_t flags = 0;
		uint64_t accepted_mask = 0, produced_mask = 0;
		FillIndustryEntityMetrics(industry, rate, waiting, metric_c, metric_d, flags, accepted_mask, produced_mask);
		append(Ttd3dBridge::EntityKind::Industry, industry->index.base(), industry->town != nullptr ? industry->town->index.base() : 0xFFFFFFFFu,
			rate, waiting, metric_c, metric_d, industry->owner.base(), industry->GetCachedName(), accepted_mask, produced_mask,
			TileX(industry->location.tile), TileY(industry->location.tile), flags);
	}
	for (const Station *station : Station::Iterate()) if (matches(Ttd3dBridge::EntityKind::Station)) {
		uint64_t accepted = 0, rated = 0, waiting = 0, ratings = 0;
		uint32_t rating_count = 0;
		for (uint8_t cargo = 0; cargo < static_cast<uint8_t>(NUM_CARGO); ++cargo) {
			const GoodsEntry &goods = station->goods[cargo];
			if (station->always_accepted.Test(static_cast<CargoType>(cargo)) || goods.status.Test(GoodsEntry::State::Acceptance)) accepted |= uint64_t{1} << cargo;
			waiting += goods.TotalCount();
			if (goods.HasRating()) { rated |= uint64_t{1} << cargo; ratings += goods.rating; ++rating_count; }
		}
		append(Ttd3dBridge::EntityKind::Station, station->index.base(), station->town != nullptr ? station->town->index.base() : 0xFFFFFFFFu,
			station->facilities.base(), static_cast<uint32_t>(std::min<uint64_t>(waiting, UINT32_MAX)),
			rating_count == 0 ? 0 : static_cast<uint32_t>(ratings / rating_count), rating_count, station->owner.base(),
			station->GetCachedName(), accepted, rated, TileX(station->xy), TileY(station->xy));
	}
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::EntityDirectoryReady);
	PublishCommandResponse(sequence);
}

void ProcessQueryRailStationJoinCandidates(int32_t sequence) noexcept
{
	shared_state->entity_count = 0;
	shared_state->entity_directory_total_count = 0;
	shared_state->entity_directory_offset = 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	std::memset(shared_state->entities, 0, sizeof(shared_state->entities));
	const uint32_t expected_map_generation = shared_state->request_expected_map_generation;
	if (expected_map_generation == 0 || expected_map_generation != map_generation) {
		shared_state->command_error = Ttd3dBridge::RAIL_STATION_MAP_CHANGED;
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::RailStationJoinCandidatesReady);
		PublishCommandResponse(sequence);
		return;
	}
	RailStationBridgeGeometry geometry;
	const bool valid_geometry = TryDecodeRailStationBridgeGeometry(geometry);
	if (_settings_game.station.distant_join_stations && valid_geometry && geometry.adjacent &&
		_game_mode == GameMode::Normal && Company::IsValidID(_local_company)) {
		const CommandCost estimate = Command<Commands::BuildRailStation>::Do(DoCommandFlag::QueryCost,
			geometry.area.tile, RailType{geometry.rail_type}, geometry.axis, geometry.track_count,
			geometry.length, STAT_CLASS_DFLT, 0, StationID::Invalid(), geometry.adjacent);
		shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
		shared_state->command_error = estimate.GetErrorMessage().base();
		shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
		if (!estimate.Succeeded()) {
			SetCommandErrorText(estimate);
			shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::RailStationJoinCandidatesReady);
			PublishCommandResponse(sequence);
			return;
		}
		shared_state->command_result = 1;
		for (StationID id : QueryRailStationJoinCandidates(geometry.area)) {
			const Station *station = Station::Get(id);
			if (shared_state->entity_count >= Ttd3dBridge::MAX_REGION_ENTITIES) break;
			auto &record = shared_state->entities[shared_state->entity_count++];
			record.id = id.base();
			record.parent_id = station->town != nullptr ? station->town->index.base() : UINT32_MAX;
			record.metric_a = station->facilities.base();
			record.kind = static_cast<uint8_t>(Ttd3dBridge::EntityKind::Station);
			record.owner = station->owner.base();
			record.tile_x = TileX(station->xy);
			record.tile_y = TileY(station->xy);
			const std::string_view name = station->GetCachedName();
			const size_t length = std::min(name.size(), sizeof(record.name) - 1);
			std::memcpy(record.name, name.data(), length);
			++shared_state->entity_directory_total_count;
		}
	}
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::RailStationJoinCandidatesReady);
	PublishCommandResponse(sequence);
}

void ProcessQueryTownDetail(int32_t sequence) noexcept
{
	auto &out = shared_state->town_detail;
	std::memset(&out, 0, sizeof(out));
	out.exclusive_company = 0xFFu;
	const int32_t town_value = shared_state->request_x;
	const Town *town = (_game_mode == GameMode::Normal || _game_mode == GameMode::Editor) &&
		town_value >= 0 && town_value <= UINT16_MAX
		? Town::GetIfValid(TownID{static_cast<uint16_t>(town_value)})
		: nullptr;
	if (town == nullptr) {
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::TownDetailReady);
		PublishCommandResponse(sequence);
		return;
	}

	uint32_t metric_c = 0, metric_d = 0;
	uint16_t flags = 0;
	FillTownEntityMetrics(town, metric_c, metric_d, flags);
	if (_settings_game.economy.station_noise_level) flags |= Ttd3dBridge::TOWN_DETAIL_FLAG_NOISE_ENABLED;
	const bool wallclock = TimerGameEconomy::UsingWallclockUnits();
	if (wallclock) flags |= Ttd3dBridge::TOWN_DETAIL_FLAG_WALLCLOCK_UNITS;
	if (town->flags.Test(TownFlag::CustomGrowth)) flags |= Ttd3dBridge::TOWN_DETAIL_FLAG_CUSTOM_GROWTH;

	out.valid = 1;
	out.town_id = town->index.base();
	out.tile_x = static_cast<int32_t>(TileX(town->xy));
	out.tile_y = static_cast<int32_t>(TileY(town->xy));
	out.population = town->cache.population;
	out.num_houses = town->cache.num_houses;
	out.growth_rate = town->growth_rate;
	out.grow_counter = town->grow_counter;
	out.growth_days = town->flags.Test(TownFlag::IsGrowing)
		? static_cast<uint32_t>(std::max(0, RoundDivSU(static_cast<int>(town->growth_rate) + 1, Ticks::DAY_TICKS)))
		: 0u;
	const auto history_capture_date = TimerGameCalendar::ConvertDateToYMD(TimerGameCalendar::date);
	out.history_capture_calendar_year = history_capture_date.year.base();
	out.history_capture_economy_year = TimerGameEconomy::year.base();
	out.history_capture_calendar_month = static_cast<uint8_t>(history_capture_date.month);
	out.history_capture_economy_month = static_cast<uint8_t>(TimerGameEconomy::month);
	out.flags = flags;
	out.noise_reached = town->noise_reached;
	out.max_noise = town->MaxTownNoise();
	out.fund_buildings_months = town->fund_buildings_months;
	out.road_build_months = town->road_build_months;
	out.exclusive_company = town->exclusivity != CompanyID::Invalid() ? town->exclusivity.base() : 0xFFu;
	out.exclusive_counter = town->exclusive_counter;
	out.layout = to_underlying(town->layout);
	out.reserved = static_cast<uint16_t>(_settings_game.economy.dist_local_authority);
	CopyUtf8Text(out.name, town->GetCachedName());

	const bool has_local_company = Company::IsValidID(_local_company);
	if (has_local_company) {
		out.local_unwanted_months = town->unwanted[_local_company];
		if (town->have_ratings.Test(_local_company)) {
			out.local_rating = town->ratings[_local_company];
			try {
				CopyUtf8Text(out.local_rating_label, StripOpenTTDControlCodes(GetString(GetTownRatingStringId(out.local_rating))));
			} catch (...) {
				CopyUtf8Text(out.local_rating_label, "Unknown");
			}
		} else {
			CopyUtf8Text(out.local_rating_label, "None");
		}
	} else {
		CopyUtf8Text(out.local_rating_label, "No active company");
	}

	/* Passengers & Mail supplied history, matching TownViewWindow::DrawWidget. */
	for (auto tpe : {TownProductionEffect::Passengers, TownProductionEffect::Mail}) {
		for (const CargoSpec *cs : CargoSpec::town_production_cargoes[tpe]) {
			if (out.supplied_count >= Ttd3dBridge::MAX_TOWN_SUPPLIED_CARGOS) break;
			const CargoType cargo_type = cs->Index();
			auto &row = out.supplied[out.supplied_count++];
			row.cargo_type = cargo_type;
			CopyCargoLegendColour(*cs, row.legend_r, row.legend_g, row.legend_b, row.legend_a);
			auto it = town->GetCargoSupplied(cargo_type);
			if (it != std::end(town->supplied)) {
				row.production_last_month = it->history[LAST_MONTH].production;
				row.transported_last_month = it->history[LAST_MONTH].transported;
				row.pct_transported_last_month = static_cast<uint8_t>(ToPercent8(it->history[LAST_MONTH].PctTransported()));
				row.production_this_month = it->history[THIS_MONTH].production;
				row.transported_this_month = it->history[THIS_MONTH].transported;
				CopyCargoHistoryRange(it->history, town->valid_history, HISTORY_MONTH,
						row.history_count, row.history_month_valid_mask, row.production_history, row.transported_history,
						row.production_last_month, row.transported_last_month);
				CopyCargoHistoryRange(it->history, town->valid_history, HISTORY_QUARTER,
						row.history_quarter_count, row.history_quarter_valid_mask, row.production_quarter_history, row.transported_quarter_history,
						row.production_last_quarter, row.transported_last_quarter);
				CopyCargoHistoryRange(it->history, town->valid_history, HISTORY_YEAR,
						row.history_year_count, row.history_year_valid_mask, row.production_year_history, row.transported_year_history,
						row.production_last_year, row.transported_last_year);
			}
			try {
				CopyUtf8Text(row.cargo_name, StripOpenTTDControlCodes(GetString(cs->name)));
			} catch (...) {
			}
		}
	}

	/* Town growth cargo goals, matching TownViewWindow::DrawWidget. */
	for (TownAcceptanceEffect effect : EnumRange(TownAcceptanceEffect::End)) {
		if (out.goal_count >= Ttd3dBridge::MAX_TOWN_CARGO_GOALS) break;
		if (town->goal[effect] == 0) continue;
		if (town->goal[effect] == TOWN_GROWTH_WINTER && (TileHeight(town->xy) < LowestSnowLine() || town->cache.population <= 90)) continue;
		if (town->goal[effect] == TOWN_GROWTH_DESERT && (GetTropicZone(town->xy) != TropicZone::Desert || town->cache.population <= 60)) continue;
		const CargoSpec *cargo = FindFirstCargoWithTownAcceptanceEffect(effect);
		if (cargo == nullptr) continue;
		auto &row = out.goals[out.goal_count++];
		row.effect = to_underlying(effect);
		row.cargo_type = cargo->Index();
		row.delivered_last_month = town->received[effect].old_act;
		row.goal = town->goal[effect];
		if (town->goal[effect] == TOWN_GROWTH_DESERT || town->goal[effect] == TOWN_GROWTH_WINTER) {
			row.flags |= 0x01u;
			if (town->received[effect].old_act > 0) row.flags |= 0x02u;
			else if (town->goal[effect] == TOWN_GROWTH_WINTER && TileHeight(town->xy) < GetSnowLine()) row.flags |= 0x04u;
		} else if (town->received[effect].old_act >= town->goal[effect]) {
			row.flags |= 0x02u;
		}
		try {
			CopyUtf8Text(row.cargo_name, StripOpenTTDControlCodes(GetString(cargo->name)));
		} catch (...) {
		}
	}

	/* Company ratings, matching TownAuthorityWindow::DrawRatings. */
	for (const Company *c : Company::Iterate()) {
		if (out.rating_count >= Ttd3dBridge::MAX_TOWN_COMPANY_RATINGS) break;
		if (!town->have_ratings.Test(c->index) && town->exclusivity != c->index) continue;
		auto &row = out.ratings[out.rating_count++];
		row.company_id = c->index.base();
		row.rating = town->ratings[c->index];
		if (has_local_company && c->index == _local_company) row.flags |= 0x01u;
		if (town->exclusivity == c->index && town->exclusive_counter > 0) row.flags |= 0x02u;
		if (town->statues.Test(c->index)) row.flags |= 0x04u;
		if (town->unwanted[c->index] > 0) row.flags |= 0x08u;
		try {
			CopyUtf8Text(row.company_name, StripOpenTTDControlCodes(GetString(STR_COMPANY_NAME, c->index)));
			CopyUtf8Text(row.rating_label, StripOpenTTDControlCodes(GetString(GetTownRatingStringId(row.rating))));
		} catch (...) {
		}
	}

	/* Local Authority actions: enabled in settings, native GetMaskOfTownActions availability, and native cost. */
	TownActions enabled_actions{};
	enabled_actions.Set();
	if (!_settings_game.economy.fund_roads) enabled_actions.Reset(TownAction::RoadRebuild);
	if (!_settings_game.economy.fund_buildings) enabled_actions.Reset(TownAction::FundBuildings);
	if (!_settings_game.economy.exclusive_rights) enabled_actions.Reset(TownAction::BuyRights);
	if (!_settings_game.economy.bribe) enabled_actions.Reset(TownAction::Bribe);

	TownActions available_actions{};
	const bool can_query_company_actions = (_game_mode == GameMode::Normal) && has_local_company && !(_networking && _network_dedicated);
	const Money available_money = can_query_company_actions ? GetAvailableMoney(_local_company) : Money{0};
	if (can_query_company_actions) {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		available_actions = GetMaskOfTownActions(_local_company, town);
		cur_company.Restore();
	}

	const std::array<StringID, to_underlying(TownAction::End)> action_tooltips = {
		STR_LOCAL_AUTHORITY_ACTION_TOOLTIP_SMALL_ADVERTISING,
		STR_LOCAL_AUTHORITY_ACTION_TOOLTIP_MEDIUM_ADVERTISING,
		STR_LOCAL_AUTHORITY_ACTION_TOOLTIP_LARGE_ADVERTISING,
		wallclock ? STR_LOCAL_AUTHORITY_ACTION_TOOLTIP_ROAD_RECONSTRUCTION_MINUTES : STR_LOCAL_AUTHORITY_ACTION_TOOLTIP_ROAD_RECONSTRUCTION_MONTHS,
		STR_LOCAL_AUTHORITY_ACTION_TOOLTIP_STATUE_OF_COMPANY,
		STR_LOCAL_AUTHORITY_ACTION_TOOLTIP_NEW_BUILDINGS,
		wallclock ? STR_LOCAL_AUTHORITY_ACTION_TOOLTIP_EXCLUSIVE_TRANSPORT_MINUTES : STR_LOCAL_AUTHORITY_ACTION_TOOLTIP_EXCLUSIVE_TRANSPORT_MONTHS,
		STR_LOCAL_AUTHORITY_ACTION_TOOLTIP_BRIBE,
	};

	for (TownAction action : EnumRange(TownAction::End)) {
		if (out.action_count >= Ttd3dBridge::MAX_TOWN_ACTIONS) break;
		const uint8_t idx = to_underlying(action);
		auto &row = out.actions[out.action_count++];
		const Money action_cost = _price[Price::TownAction] * GetTownActionCost(action) >> 8;
		row.action = idx;
		row.cost = static_cast<int64_t>(action_cost);
		if (enabled_actions.Test(action)) row.flags |= 0x01u;
		if (available_actions.Test(action)) row.flags |= 0x02u;
		/* Match TownAuthorityWindow::DrawWidget: the action must cost strictly less than available cash. */
		if (can_query_company_actions && action_cost < available_money) row.flags |= 0x04u;
		try {
			CopyUtf8Text(row.name, StripOpenTTDControlCodes(GetString(STR_LOCAL_AUTHORITY_ACTION_SMALL_ADVERTISING_CAMPAIGN + idx)));
			CopyUtf8Text(row.description, StripOpenTTDControlCodes(GetString(action_tooltips[idx], action_cost)));
		} catch (...) {
		}
	}

	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::TownDetailReady);
	PublishCommandResponse(sequence);
}

void ProcessQueryIndustryDetail(int32_t sequence) noexcept
{
	auto &out = shared_state->industry_detail;
	std::memset(&out, 0, sizeof(out));
	out.town_id = 0xFFFFFFFFu;
	out.owner = INVALID_OWNER.base();
	out.founder = INVALID_OWNER.base();
	out.exclusive_supplier = INVALID_OWNER.base();
	out.exclusive_consumer = INVALID_OWNER.base();

	const int32_t industry_value = shared_state->request_x;
	const Industry *industry = (_game_mode == GameMode::Normal || _game_mode == GameMode::Editor) &&
		industry_value >= 0 && industry_value <= UINT16_MAX
		? Industry::GetIfValid(IndustryID{static_cast<uint16_t>(industry_value)})
		: nullptr;
	if (industry == nullptr) {
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::IndustryDetailReady);
		PublishCommandResponse(sequence);
		return;
	}

	const IndustrySpec *spec = GetIndustrySpec(industry->type);
	const bool stockpiling = spec != nullptr &&
		spec->callback_mask.Any({IndustryCallbackMask::ProductionCargoArrival, IndustryCallbackMask::Production256Ticks});

	out.valid = 1;
	out.industry_id = industry->index.base();
	out.town_id = industry->town != nullptr ? industry->town->index.base() : 0xFFFFFFFFu;
	out.tile_x = static_cast<int32_t>(TileX(industry->location.tile));
	out.tile_y = static_cast<int32_t>(TileY(industry->location.tile));
	const TileIndex centre = industry->location.GetCentreTile();
	out.centre_tile_x = static_cast<int32_t>(TileX(centre));
	out.centre_tile_y = static_cast<int32_t>(TileY(centre));
	out.width = industry->location.w;
	out.height = industry->location.h;
	out.industry_type = industry->type;
	out.prod_level = industry->prod_level;
	out.prod_level_pct = static_cast<uint16_t>(std::clamp(
		RoundDivSU(static_cast<int>(industry->prod_level) * 100, PRODLEVEL_DEFAULT), 0, static_cast<int>(UINT16_MAX)));
	out.ctlflags = industry->ctlflags.base();
	out.owner = industry->owner.base();
	out.founder = industry->founder.base();
	out.exclusive_supplier = industry->exclusive_supplier.base();
	out.exclusive_consumer = industry->exclusive_consumer.base();
	if (industry->prod_level == PRODLEVEL_CLOSURE) out.flags |= Ttd3dBridge::INDUSTRY_ENTITY_FLAG_CLOSING;
	if (stockpiling) out.flags |= Ttd3dBridge::INDUSTRY_ENTITY_FLAG_STOCKPILING;
	if (TimerGameEconomy::UsingWallclockUnits()) out.flags |= Ttd3dBridge::INDUSTRY_DETAIL_FLAG_WALLCLOCK_UNITS;
	const auto history_capture_date = TimerGameCalendar::ConvertDateToYMD(TimerGameCalendar::date);
	out.history_capture_calendar_year = history_capture_date.year.base();
	out.history_capture_economy_year = TimerGameEconomy::year.base();
	out.history_capture_calendar_month = static_cast<uint8_t>(history_capture_date.month);
	out.history_capture_economy_month = static_cast<uint8_t>(TimerGameEconomy::month);

	CopyUtf8Text(out.name, industry->GetCachedName());
	if (spec != nullptr) {
		try {
			CopyUtf8Text(out.type_name, StripOpenTTDControlCodes(GetString(spec->name)));
		} catch (...) {
		}
	}
	if (industry->town != nullptr) {
		CopyUtf8Text(out.town_name, industry->town->GetCachedName());
	}

	for (const auto &p : industry->produced) {
		if (!IsValidCargoType(p.cargo)) continue;
		if (out.produced_count >= Ttd3dBridge::MAX_INDUSTRY_PRODUCED_CARGOS) break;
		auto &row = out.produced[out.produced_count++];
		row.cargo_type = p.cargo;
		row.rate = p.rate;
		row.waiting = p.waiting;
		row.production_last_month = p.history[LAST_MONTH].production;
		row.transported_last_month = p.history[LAST_MONTH].transported;
		row.pct_transported_last_month = static_cast<uint8_t>(ToPercent8(p.history[LAST_MONTH].PctTransported()));
		row.production_this_month = p.history[THIS_MONTH].production;
		row.transported_this_month = p.history[THIS_MONTH].transported;
		CopyCargoHistoryRange(p.history, industry->valid_history, HISTORY_MONTH,
				row.history_count, row.history_month_valid_mask, row.production_history, row.transported_history,
				row.production_last_month, row.transported_last_month);
		CopyCargoHistoryRange(p.history, industry->valid_history, HISTORY_QUARTER,
				row.history_quarter_count, row.history_quarter_valid_mask, row.production_quarter_history, row.transported_quarter_history,
				row.production_last_quarter, row.transported_last_quarter);
		CopyCargoHistoryRange(p.history, industry->valid_history, HISTORY_YEAR,
				row.history_year_count, row.history_year_valid_mask, row.production_year_history, row.transported_year_history,
				row.production_last_year, row.transported_last_year);
		if (const CargoSpec *cs = CargoSpec::Get(p.cargo); cs != nullptr) {
			CopyCargoLegendColour(*cs, row.legend_r, row.legend_g, row.legend_b, row.legend_a);
			try {
				CopyUtf8Text(row.cargo_name, StripOpenTTDControlCodes(GetString(cs->name)));
			} catch (...) {
			}
		}
	}

	for (const auto &a : industry->accepted) {
		if (!IsValidCargoType(a.cargo)) continue;
		if (out.accepted_count >= Ttd3dBridge::MAX_INDUSTRY_ACCEPTED_CARGOS) break;
		auto &row = out.accepted[out.accepted_count++];
		row.cargo_type = a.cargo;
		row.waiting = a.waiting;
		if (stockpiling) row.flags |= 0x01u;
		if (a.history != nullptr) {
			row.flags |= 0x02u;
			row.accepted_last_month = (*a.history)[LAST_MONTH].accepted;
			row.accepted_this_month = (*a.history)[THIS_MONTH].accepted;
		}
		if (const CargoSpec *cs = CargoSpec::Get(a.cargo); cs != nullptr) {
			try {
				CopyUtf8Text(row.cargo_name, StripOpenTTDControlCodes(GetString(cs->name)));
			} catch (...) {
			}
		}
	}

	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::IndustryDetailReady);
	PublishCommandResponse(sequence);
}

void ProcessDoTownActionCommand(int32_t sequence) noexcept
{
	const int32_t town_value = shared_state->request_x;
	const uint32_t arg = shared_state->request_argument;
	const uint32_t action_value = arg & 0xFFFFu;
	const bool quote_only = (arg & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;

	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	std::memset(shared_state->command_error_text, 0, sizeof(shared_state->command_error_text));
	std::memset(shared_state->command_extra_error_text, 0, sizeof(shared_state->command_extra_error_text));
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);

	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (_game_mode != GameMode::Normal || !Company::IsValidID(_local_company) || !Company::IsValidID(_current_company)) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	Town *town = (town_value >= 0 && town_value <= UINT16_MAX)
		? Town::GetIfValid(TownID{static_cast<uint16_t>(town_value)})
		: nullptr;
	if (town == nullptr || action_value >= to_underlying(TownAction::End)) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}

	const TownAction action = static_cast<TownAction>(action_value);
	const CommandCost estimate = Command<Commands::TownAction>::Do(DoCommandFlag::QueryCost, town->index, action);
	if (quote_only) {
		shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
		shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
		SetCommandErrorText(estimate);
		if (estimate.Failed()) {
			shared_state->command_error = estimate.GetErrorMessage().base();
			shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
		}
		PublishCommandResponse(sequence);
		return;
	}

	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::TownAction>::Post(callback, town->xy, town->index, action);
	});
}

bool IsMapSignMapCurrent() noexcept
{
	return (_game_mode == GameMode::Normal || _game_mode == GameMode::Editor) &&
			map_generation != 0 && shared_state->request_expected_map_generation == map_generation;
}

bool CanChangeMapSigns() noexcept
{
	return !(_networking && _network_dedicated) &&
			(_game_mode == GameMode::Editor || Company::IsValidID(_local_company));
}

const std::vector<SignID> &GetNativeMapSignOrder()
{
	static uint32_t ordered_revision = 0;
	static uint32_t ordered_map_generation = 0;
	static std::vector<SignID> order;
	if (ordered_revision == map_sign_revision && ordered_map_generation == map_generation) return order;

	order.clear();
	order.reserve(Sign::GetNumItems());
	for (const Sign *sign : Sign::Iterate()) order.push_back(sign->index);
	const std::string default_name = GetString(STR_DEFAULT_SIGN_NAME);
	std::ranges::sort(order, [&default_name](SignID a, SignID b) {
		const std::string &a_name = Sign::Get(a)->name;
		const std::string &b_name = Sign::Get(b)->name;
		const int comparison = StrNaturalCompare(a_name.empty() ? default_name : a_name, b_name.empty() ? default_name : b_name);
		return comparison != 0 ? comparison < 0 : a < b;
	});
	ordered_revision = map_sign_revision;
	ordered_map_generation = map_generation;
	return order;
}

void PublishMapSigns(int32_t sequence) noexcept
{
	const int32_t cursor = shared_state->request_x;
	const uint32_t limit = static_cast<uint32_t>(shared_state->request_y);
	const uint32_t expected_revision = shared_state->request_argument;
	shared_state->sign_count = 0;
	shared_state->sign_next_cursor = Ttd3dBridge::MAP_SIGN_NONE;
	shared_state->sign_revision = map_sign_revision;
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::InvalidRequest);
	if (IsMapSignMapCurrent() && cursor >= 0 && cursor <= SignID::End().base() &&
			limit > 0 && limit <= Ttd3dBridge::MAX_MAP_SIGN_PAGE_RECORDS &&
			(expected_revision == map_sign_revision || (cursor == 0 && expected_revision == 0))) {
		const bool can_edit = CanChangeMapSigns();
		const std::string default_name = GetString(STR_DEFAULT_SIGN_NAME);
		const auto &order = GetNativeMapSignOrder();
		for (uint32_t index = static_cast<uint32_t>(cursor); index < order.size(); ++index) {
			if (shared_state->sign_count >= limit) {
				shared_state->sign_next_cursor = index;
				break;
			}
			const Sign *sign = Sign::Get(order[index]);
			auto &record = shared_state->signs[shared_state->sign_count++];
			record = {};
			record.id = sign->index.base();
			record.x = sign->x;
			record.y = sign->y;
			record.z = sign->z;
			record.owner = sign->owner.base();
			const bool deity = sign->owner == OWNER_DEITY;
			const Colours colour = deity ? sign->text_colour :
					Company::IsValidID(sign->owner) ? _company_colours[sign->owner] : Colours::Grey;
			record.colour = to_underlying(colour);
			if (deity) record.flags |= Ttd3dBridge::MAP_SIGN_DEITY;
			if (!deity && Company::IsValidAiID(sign->owner)) record.flags |= Ttd3dBridge::MAP_SIGN_AI_OWNER;
			if (can_edit && CompanyCanEditSign(sign)) record.flags |= Ttd3dBridge::MAP_SIGN_EDITABLE;
			if (sign->name.empty()) record.flags |= Ttd3dBridge::MAP_SIGN_DEFAULT_NAME;
			CopyUtf8Text(record.name, sign->name.empty() ? default_name : sign->name);
		}
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::MapSignsReady);
	}
	PublishCommandResponse(sequence);
}

void ProcessMapSignCommand(int32_t sequence, Ttd3dBridge::RequestKind kind) noexcept
{
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->command_sign_id = Ttd3dBridge::MAP_SIGN_NONE;
	shared_state->sign_revision = map_sign_revision;
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	ClearCommandErrorText();

	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (!IsMapSignMapCurrent() || !CanChangeMapSigns()) {
		PublishCommandResponse(sequence);
		return;
	}

	if (kind == Ttd3dBridge::RequestKind::PlaceMapSign) {
		const int32_t x = shared_state->request_x;
		const int32_t y = shared_state->request_y;
		if (x >= 0 && y >= 0 && static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY()) {
			const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
			if (IsValidTile(tile)) {
				const auto estimate = std::get<0>(Command<Commands::PlaceSign>::Do(DoCommandFlag::QueryCost, tile, {}));
				PostNativeCommand(sequence, estimate, [&](auto callback) {
					if (_networking) return Command<Commands::PlaceSign>::Post(STR_ERROR_CAN_T_PLACE_SIGN_HERE, callback, tile, {});
					return Command<Commands::PlaceSign>::Post(STR_ERROR_CAN_T_PLACE_SIGN_HERE, &TTD3DBridge::OnMapSignPlaced, tile, {});
				});
				return;
			}
		}
	} else if (shared_state->request_argument == map_sign_revision) {
		const int32_t id = shared_state->request_x;
		const int32_t colour = shared_state->request_y;
		const char *name_end = std::find(shared_state->request_filename,
				shared_state->request_filename + Ttd3dBridge::MAX_MAP_SIGN_NAME_BYTES, '\0');
		const std::string name(shared_state->request_filename, static_cast<size_t>(name_end - shared_state->request_filename));
		const bool colour_valid = colour == to_underlying(Colours::Invalid) ||
				(_game_mode == GameMode::Editor && colour >= 0 && colour < to_underlying(Colours::End));
		if (id >= 0 && id < SignID::End().base() && colour_valid &&
				name.size() < Ttd3dBridge::MAX_MAP_SIGN_NAME_BYTES && StrMakeValid(name) == name) {
			const SignID sign_id{static_cast<uint16_t>(id)};
			const auto text_colour = static_cast<Colours>(colour);
			const CommandCost estimate = Command<Commands::RenameSign>::Do(DoCommandFlag::QueryCost, sign_id, name, text_colour);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::RenameSign>::Post(name.empty() ? STR_ERROR_CAN_T_DELETE_SIGN : STR_ERROR_CAN_T_CHANGE_SIGN_NAME,
						callback, sign_id, name, text_colour);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

StationType GetNativeWaypointType(const Waypoint &waypoint) noexcept
{
	if (waypoint.string_id != STR_SV_STNAME_WAYPOINT) return StationType::Buoy;
	return HasBit(waypoint.waypoint_flags, WPF_ROAD) ? StationType::RoadWaypoint : StationType::RailWaypoint;
}

VehicleType GetNativeWaypointVehicleType(StationType type) noexcept
{
	if (type == StationType::RailWaypoint) return VehicleType::Train;
	if (type == StationType::RoadWaypoint) return VehicleType::Road;
	return VehicleType::Ship;
}

const Waypoint *GetRequestedNativeWaypoint() noexcept
{
	const uint32_t id = shared_state->request_station_id;
	if ((_game_mode != GameMode::Normal && _game_mode != GameMode::Editor) ||
		shared_state->request_expected_map_generation == 0 ||
		shared_state->request_expected_map_generation != map_generation || id >= StationID::End().base()) return nullptr;
	return Waypoint::GetIfValid(StationID{static_cast<uint16_t>(id)});
}

bool CanRenameNativeWaypoint(const Waypoint &waypoint) noexcept
{
	return !(_networking && _network_dedicated) && waypoint.IsInUse() &&
		(_game_mode != GameMode::Normal || Company::IsValidID(_local_company)) &&
		(waypoint.owner == _local_company || waypoint.owner == OWNER_NONE);
}

// Cleared for every independently published snapshot so unit/language changes take effect.
std::unordered_map<int64_t, std::string> speed_text_cache;
const std::string &NativeSpeedText(uint speed, VehicleType type)
{
    const int64_t packed = PackVelocity(speed, type);
    auto [it, inserted] = speed_text_cache.try_emplace(packed);
    if (inserted) it->second = StripOpenTTDControlCodes(GetString(STR_PURCHASE_SORT_DETAILS_SPEED, packed));
    return it->second;
}

void CopyVehicleRecord(const Vehicle &vehicle, Ttd3dBridge::VehicleRecord &out) noexcept
{
	out.id = vehicle.index.base();
	out.x = vehicle.x_pos;
	out.y = vehicle.y_pos;
	out.z = vehicle.z_pos;
	out.speed = vehicle.cur_speed;
	CopyUtf8Text(out.display_speed_text, NativeSpeedText(vehicle.GetDisplaySpeed(), vehicle.type));
	out.engine_id = vehicle.engine_type.base();
	out.cargo_capacity = vehicle.cargo_cap;
	out.cargo_type = static_cast<uint16_t>(vehicle.cargo_type);
	out.vehicle_type = static_cast<uint8_t>(vehicle.type);
	out.direction = static_cast<uint8_t>(vehicle.direction);
	out.owner = vehicle.owner.base();
	out.cargo_subtype = vehicle.cargo_subtype;
	out.role_flags = 0;
	if (vehicle.IsFrontEngine()) out.role_flags |= 0x01;
	if (vehicle.IsArticulatedPart()) out.role_flags |= 0x02;
	if (vehicle.type == VehicleType::Road && RoadVehicle::From(&vehicle)->IsBus()) out.role_flags |= 0x04;
	if (vehicle.type == VehicleType::Train && Train::From(&vehicle)->IsFreeWagon()) out.role_flags |= 0x08;
	out.reserved = 0;
	out.group_id = vehicle.group_id.base();
	if (vehicle.type == VehicleType::Train && vehicle.IsFrontEngine()) {
		if (const Engine *engine = Engine::Get(vehicle.engine_type); engine != nullptr)
			out.reserved = static_cast<uint8_t>(engine->VehInfo<RailVehicleInfo>().engclass);
	}
	out.consist_head_id = vehicle.type == VehicleType::Train
		? Train::From(&vehicle)->First()->index.base() : UINT32_MAX;
	const Vehicle *next_part = vehicle.type == VehicleType::Train ? vehicle.GetNextVehicle() : nullptr;
	out.next_vehicle_id = next_part != nullptr ? next_part->index.base() : UINT32_MAX;
}

uint32_t GetWaypointVehicleRevision(StationID waypoint_id, const VehicleList &vehicles)
{
	/* Fence an ordered page so an order edit, shared-order change, or
	 * replacement cannot shift entries between successive requests. */
	static StationID previous_waypoint = StationID::Invalid();
	static uint32_t previous_map_generation = 0;
	static uint32_t revision = 0;
	static std::vector<VehicleID> previous_ids;
	const auto vehicle_id = [](const Vehicle *vehicle) { return vehicle->index; };
	if (map_generation != previous_map_generation || waypoint_id != previous_waypoint ||
		!std::ranges::equal(previous_ids, vehicles, {}, std::identity{}, vehicle_id)) {
		previous_map_generation = map_generation;
		previous_waypoint = waypoint_id;
		previous_ids.clear();
		previous_ids.reserve(vehicles.size());
		for (const Vehicle *vehicle : vehicles) previous_ids.push_back(vehicle_id(vehicle));
		if (++revision == 0) revision = 1;
	}
	return revision;
}


void PrepareVehicleServiceResponse(Ttd3dBridge::Status status) noexcept
{
	shared_state->vehicle_service = {};
	shared_state->vehicle_service.vehicle_id = UINT32_MAX;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(status);
	ClearCommandErrorText();
}

bool HasVehicleServiceContext() noexcept
{
	return shared_state->request_expected_map_generation != 0 &&
		shared_state->request_expected_map_generation == map_generation &&
		shared_state->request_height != 0 && shared_state->request_height == shared_state->server_epoch;
}

void PublishVehicleService(int32_t sequence) noexcept
{
	PrepareVehicleServiceResponse(Ttd3dBridge::Status::VehicleServiceReady);
	if (!HasVehicleServiceContext()) {
		shared_state->command_error = Ttd3dBridge::VEHICLE_SERVICE_CONTEXT_CHANGED;
		PublishCommandResponse(sequence);
		return;
	}

	const Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{shared_state->request_argument});
	if (_game_mode != GameMode::Normal || vehicle == nullptr || !IsCompanyBuildableVehicleType(vehicle) || !vehicle->IsPrimaryVehicle()) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const Company *company = Company::GetIfValid(vehicle->owner);
	if (company == nullptr) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}

	using namespace Ttd3dBridge;
	auto &service = shared_state->vehicle_service;
	const bool percent = vehicle->ServiceIntervalIsPercent();
	const bool wallclock = TimerGameEconomy::UsingWallclockUnits();
	const bool can_select_mode = !_network_dedicated && vehicle->owner == _local_company;
	service.valid = 1;
	service.vehicle_id = vehicle->index.base();
	service.interval = vehicle->GetServiceInterval();
	service.company_default = CompanyServiceInterval(company, vehicle->type);
	service.flags = VEHICLE_SERVICE_PRIMARY;
	if (vehicle->ServiceIntervalIsCustom()) service.flags |= VEHICLE_SERVICE_CUSTOM;
	if (percent) service.flags |= VEHICLE_SERVICE_PERCENT;
	if (wallclock) service.flags |= VEHICLE_SERVICE_WALLCLOCK;
	if (company->settings.vehicle.servint_ispercent) service.flags |= VEHICLE_SERVICE_COMPANY_DEFAULT_PERCENT;
	if (can_select_mode) {
		service.flags |= VEHICLE_SERVICE_CAN_SELECT_MODE;
		if (service.company_default != 0) service.flags |= VEHICLE_SERVICE_CAN_ADJUST_INTERVAL;
	}
	service.min_interval = GetServiceIntervalClamped(0, percent);
	service.max_interval = GetServiceIntervalClamped(UINT16_MAX, percent);
	service.step = wallclock && !percent ? 5 : 10;
	service.ctrl_step = wallclock && !percent ? 1 : 5;
	try {
		CopyUtf8Text(service.mode_labels[0], StripOpenTTDControlCodes(GetString(STR_VEHICLE_DETAILS_DEFAULT)));
		CopyUtf8Text(service.mode_labels[1], StripOpenTTDControlCodes(GetString(
			wallclock ? STR_VEHICLE_DETAILS_MINUTES : STR_VEHICLE_DETAILS_DAYS)));
		CopyUtf8Text(service.mode_labels[2], StripOpenTTDControlCodes(GetString(STR_VEHICLE_DETAILS_PERCENT)));
		const StringID interval_label = percent ? STR_VEHICLE_DETAILS_SERVICING_INTERVAL_PERCENT :
			wallclock ? STR_VEHICLE_DETAILS_SERVICING_INTERVAL_MINUTES : STR_VEHICLE_DETAILS_SERVICING_INTERVAL_DAYS;
		const std::string label = wallclock
			? GetString(interval_label, service.interval, STR_VEHICLE_DETAILS_LAST_SERVICE_MINUTES_AGO,
				(TimerGameEconomy::date - vehicle->date_of_last_service).base() / EconomyTime::DAYS_IN_ECONOMY_MONTH)
			: GetString(interval_label, service.interval, STR_VEHICLE_DETAILS_LAST_SERVICE_DATE, vehicle->date_of_last_service);
		CopyUtf8Text(service.display_label, StripOpenTTDControlCodes(label));
	} catch (...) {
		/* Numeric state and editability stay available even if label formatting fails. */
	}
	shared_state->command_result = 1;
	PublishCommandResponse(sequence);
}

void RejectPendingNetworkVehicleService() noexcept
{
	const int32_t sequence = pending_vehicle_service.sequence;
	pending_vehicle_service = {};
	active_command_sequence = 0;
	PrepareVehicleServiceResponse(Ttd3dBridge::Status::CommandComplete);
	shared_state->command_error = Ttd3dBridge::VEHICLE_SERVICE_CONTEXT_CHANGED;
	PublishCommandResponse(sequence);
}

void ProcessChangeServiceInterval(int32_t sequence) noexcept
{
	using namespace Ttd3dBridge;
	PrepareVehicleServiceResponse(Status::CommandComplete);
	if (!HasVehicleServiceContext()) {
		shared_state->command_error = VEHICLE_SERVICE_CONTEXT_CHANGED;
		PublishCommandResponse(sequence);
		return;
	}
	if (_networking && _network_dedicated) {
		shared_state->command_error = NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}

	const VehicleID vehicle{shared_state->request_argument};
	const int32_t raw_interval = shared_state->request_x;
	const uint32_t mode = static_cast<uint32_t>(shared_state->request_y);
	const bool custom = (mode & 1) != 0;
	const bool percent = (mode & 2) != 0;
	if (_game_mode != GameMode::Normal || !Company::IsValidID(_local_company) || !IsLocalCompany() ||
			raw_interval < 0 || raw_interval > UINT16_MAX || (mode & ~3u) != 0) {
		shared_state->command_error = INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	if (_pause_mode.Any() && !IsCommandAllowedWhilePaused(Commands::ChangeServiceInterval)) {
		const CommandCost result(STR_ERROR_NOT_ALLOWED_WHILE_PAUSED);
		shared_state->command_error = result.GetErrorMessage().base();
		SetCommandErrorText(result);
		PublishCommandResponse(sequence);
		return;
	}

	uint16_t interval = static_cast<uint16_t>(raw_interval);
	/* Match VehicleDetailsWindow::OnDropdownSelect. Ordinary value edits must
	 * still pass through unchanged for the stock command to validate. */
	if (const Vehicle *v = Vehicle::GetIfValid(vehicle); v != nullptr && IsCompanyBuildableVehicleType(v) &&
			v->IsPrimaryVehicle() && IsVehicleServiceModeSwitch(interval, custom, percent, v->GetServiceInterval(),
				v->ServiceIntervalIsCustom(), v->ServiceIntervalIsPercent())) {
		interval = GetServiceIntervalClamped(interval, percent);
	}
	const CommandCost estimate = Command<Commands::ChangeServiceInterval>::Do(DoCommandFlag::QueryCost,
		vehicle, interval, custom, percent);
	if (_networking && estimate.Succeeded()) {
		pending_vehicle_service = {sequence, shared_state->server_epoch, map_generation, vehicle.base(),
			_current_company.base(), interval, custom, percent};
	}
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		/* Stock service GUI posts STR_ERROR_CAN_T_CHANGE_SERVICING. A different,
		 * parameter-free stock summary tags our network submission without a
		 * custom wire callback. The detailed error still comes from CommandCost. */
		const StringID summary = _networking ? STR_SERVICE_INTERVAL_DROPDOWN_TOOLTIP : STR_ERROR_CAN_T_CHANGE_SERVICING;
		return Command<Commands::ChangeServiceInterval>::Post(summary, callback, vehicle, interval, custom, percent);
	});
	if (active_command_sequence != sequence) pending_vehicle_service = {};
}

void PublishWaypointDetail(int32_t sequence) noexcept
{
	speed_text_cache.clear();
	auto &detail = shared_state->waypoint_detail;
	detail = {};
	detail.id = UINT32_MAX;
	shared_state->waypoint_vehicle_count = 0;
	shared_state->waypoint_vehicle_total_count = 0;
	shared_state->waypoint_vehicle_offset = 0;
	shared_state->waypoint_vehicle_revision = 0;
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::WaypointDetailReady);

	const Waypoint *waypoint = GetRequestedNativeWaypoint();
	const int32_t offset = shared_state->request_x;
	const uint32_t expected_revision = static_cast<uint32_t>(shared_state->request_y);
	const uint32_t limit = shared_state->request_argument;
	if (waypoint == nullptr || !IsValidTile(waypoint->xy) || offset < 0 ||
		limit > Ttd3dBridge::MAX_WAYPOINT_VEHICLE_PAGE || (offset != 0 && (limit == 0 || expected_revision == 0)) ||
		(limit == 0 && expected_revision != 0)) {
		PublishCommandResponse(sequence);
		return;
	}

	const StationType type = GetNativeWaypointType(*waypoint);
	const VehicleType vehicle_type = GetNativeWaypointVehicleType(type);
	const bool in_use = waypoint->IsInUse();
	VehicleList vehicles;
	if (limit != 0) {
		if (in_use) {
			GenerateVehicleSortList(&vehicles, {VehicleListType::Station, vehicle_type, waypoint->owner, waypoint->index.base()});
		}
		const uint32_t revision = GetWaypointVehicleRevision(waypoint->index, vehicles);
		/* offset == size is the valid empty end page. */
		if ((expected_revision != 0 && revision != expected_revision) || static_cast<size_t>(offset) > vehicles.size()) {
			PublishCommandResponse(sequence);
			return;
		}
		shared_state->waypoint_vehicle_revision = revision;
		shared_state->waypoint_vehicle_offset = static_cast<uint32_t>(offset);
		shared_state->waypoint_vehicle_total_count = static_cast<uint32_t>(vehicles.size());
		for (size_t i = static_cast<size_t>(offset); i < vehicles.size() && shared_state->waypoint_vehicle_count < limit; ++i) {
			CopyVehicleRecord(*vehicles[i], shared_state->waypoint_vehicles[shared_state->waypoint_vehicle_count++]);
		}
	}

	const TileIndex center = in_use ? waypoint->GetTileArea(type).GetCentreTile() : waypoint->xy;
	detail.id = waypoint->index.base();
	detail.parent_id = waypoint->town != nullptr ? waypoint->town->index.base() : UINT32_MAX;
	detail.anchor_x = TileX(waypoint->xy);
	detail.anchor_y = TileY(waypoint->xy);
	detail.center_x = TileX(center);
	detail.center_y = TileY(center);
	detail.station_type = to_underlying(type);
	detail.vehicle_type = to_underlying(vehicle_type);
	detail.owner = waypoint->owner.base();
	detail.facilities = waypoint->facilities.base();
	detail.flags = Ttd3dBridge::WAYPOINT_DETAIL_VALID;
	if (in_use) detail.flags |= Ttd3dBridge::WAYPOINT_DETAIL_IN_USE;
	if (CanRenameNativeWaypoint(*waypoint)) detail.flags |= Ttd3dBridge::WAYPOINT_DETAIL_CAN_RENAME;
	CopyUtf8Text(detail.name, waypoint->GetCachedName());
	PublishCommandResponse(sequence);
}

void ProcessRenameNativeWaypoint(int32_t sequence) noexcept
{
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	ClearCommandErrorText();

	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}

	const Waypoint *waypoint = GetRequestedNativeWaypoint();
	const size_t length = strnlen(shared_state->request_filename, sizeof(shared_state->request_filename));
	if (waypoint == nullptr || !CanRenameNativeWaypoint(*waypoint) || length == sizeof(shared_state->request_filename)) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const std::string name(shared_state->request_filename, length);
	if (StrMakeValid(name) != name) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const StationID waypoint_id = waypoint->index;
	const CommandCost estimate = Command<Commands::RenameWaypoint>::Do(DoCommandFlag::QueryCost, waypoint_id, name);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::RenameWaypoint>::Post(STR_ERROR_CAN_T_CHANGE_WAYPOINT_NAME, callback, waypoint_id, name);
	});
}

void ProcessSetNativeSignPresentation(int32_t sequence) noexcept
{
	const uint32_t display = static_cast<uint32_t>(shared_state->request_x);
	const uint32_t facilities = static_cast<uint32_t>(shared_state->request_y);
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	ClearCommandErrorText();

	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
	} else if ((display & ~static_cast<uint32_t>(Ttd3dBridge::LABEL_DISPLAY_MASK)) != 0 ||
		(facilities & ~static_cast<uint32_t>(Ttd3dBridge::LABEL_STATION_FACILITY_MASK)) != 0) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
	} else {
		const uint8_t preserved = _display_opt.base() & ~Ttd3dBridge::LABEL_DISPLAY_MASK;
		_display_opt = DisplayOptions{static_cast<uint8_t>(preserved | display)};
		_facility_display_opt = StationFacilities{static_cast<uint8_t>(facilities)};
		CopyNativeSignPresentation();
		MarkWholeScreenDirty();
		shared_state->command_result = 1;
	}
	PublishCommandResponse(sequence);
}

void ProcessRenameTownCommand(int32_t sequence) noexcept
{
	const int32_t town_value = shared_state->request_x;
	const char *name_end = static_cast<const char *>(std::memchr(
		shared_state->request_filename, '\0', sizeof(shared_state->request_filename)));
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (_game_mode != GameMode::Editor || name_end == nullptr ||
		town_value < 0 || town_value > UINT16_MAX) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
	if (name_length >= Ttd3dBridge::MAX_VEHICLE_NAME_BYTES) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const TownID town_id{static_cast<uint16_t>(town_value)};
	if (Town::GetIfValid(town_id) == nullptr) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const std::string name(shared_state->request_filename, name_length);
	const CommandCost estimate = Command<Commands::RenameTown>::Do(DoCommandFlag::QueryCost, town_id, name);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::RenameTown>::Post(callback, town_id, name);
	});
}

void ProcessTownEditorCommand(int32_t sequence, Ttd3dBridge::RequestKind kind) noexcept
{
	const int32_t town_value = shared_state->request_x;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (_game_mode != GameMode::Editor || town_value < 0 || town_value > UINT16_MAX) {
		PublishCommandResponse(sequence);
		return;
	}
	const TownID town_id{static_cast<uint16_t>(town_value)};
	if (Town::GetIfValid(town_id) == nullptr) {
		PublishCommandResponse(sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::DeleteTown) {
		const CommandCost estimate = Command<Commands::DeleteTown>::Do(DoCommandFlag::QueryCost, town_id);
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::DeleteTown>::Post(callback, town_id);
		});
		return;
	}
	const uint32_t mode = shared_state->request_argument;
	const uint32_t grow_amount = shared_state->request_y < 0 ? UINT32_MAX : static_cast<uint32_t>(shared_state->request_y);
	if (mode > 2 || grow_amount > 1000) {
		PublishCommandResponse(sequence);
		return;
	}
	TownExpandModes modes;
	if (mode != 2) modes.Set(TownExpandMode::Buildings);
	if (mode != 1) modes.Set(TownExpandMode::Roads);
	const CommandCost estimate = Command<Commands::ExpandTown>::Do(DoCommandFlag::QueryCost, town_id, grow_amount, modes);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::ExpandTown>::Post(callback, town_id, grow_amount, modes);
	});
}

void ProcessListNewGRFs(int32_t sequence) noexcept
{
	const uint32_t kind = static_cast<uint32_t>(std::max(shared_state->request_y, 0));
	const uint32_t offset = static_cast<uint32_t>(std::max(shared_state->request_x, 0));
	const uint32_t limit = std::clamp(shared_state->request_argument, 1u, Ttd3dBridge::MAX_NEWGRF_RECORDS);
	if (kind > 1) {
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::InvalidRequest);
		PublishCommandResponse(sequence);
		return;
	}
	CopyNewGRFCatalog(kind, offset, limit);
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::NewGRFCatalogReady);
	PublishCommandResponse(sequence);
}

void ProcessModifyNewGRFs(int32_t sequence) noexcept
{
	const int32_t operation = shared_state->request_x;
	const int32_t index = shared_state->request_y;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (_game_mode != GameMode::Menu) {
		PublishCommandResponse(sequence);
		return;
	}
	BeginStagedNewGRFChanges();
	if (operation == 0 && index >= 0 && static_cast<size_t>(index) < _all_grfs.size()) {
		const GRFConfig &available = *_all_grfs[index];
		const bool duplicate = std::ranges::any_of(staged_newgame_grfs, [&available](const auto &active) {
			return active->ident.grfid == available.ident.grfid;
		});
		const GRFConfig *best = FindGRFConfig(available.ident.grfid,
			available.flags.Test(GRFConfigFlag::Invalid) ? FindGRFConfigMode::Newest : FindGRFConfigMode::NewestValid);
		const bool preferred_version = best != nullptr && (best->version == 0 ||
			best->ident.HasGrfIdentifier(available.ident.grfid, &available.ident.md5sum));
		const size_t count = std::ranges::count_if(staged_newgame_grfs, [](const auto &active) {
			return !active->flags.Test(GRFConfigFlag::Static);
		});
		if (!available.flags.Test(GRFConfigFlag::Invalid) && !duplicate && preferred_version &&
			count < NETWORK_MAX_GRF_COUNT) {
			auto copy = std::make_unique<GRFConfig>(available);
			copy->SetParameterDefaults();
			staged_newgame_grfs.push_back(std::move(copy));
			shared_state->command_error = INVALID_STRING_ID.base();
			shared_state->command_result = 1;
		}
	} else if ((operation == 1 || operation == 2 || operation == 3) &&
		index >= 0 && static_cast<size_t>(index) < staged_newgame_grfs.size()) {
		if (operation == 1) {
			staged_newgame_grfs.erase(std::next(staged_newgame_grfs.begin(), index));
			shared_state->command_result = 1;
		} else if (operation == 2 && index > 0) {
			std::swap(staged_newgame_grfs[index - 1], staged_newgame_grfs[index]);
			shared_state->command_result = 1;
		} else if (operation == 3 && static_cast<size_t>(index + 1) < staged_newgame_grfs.size()) {
			std::swap(staged_newgame_grfs[index], staged_newgame_grfs[index + 1]);
			shared_state->command_result = 1;
		}
		if (shared_state->command_result != 0) shared_state->command_error = INVALID_STRING_ID.base();
	} else if (operation == 6 && index >= 0 && static_cast<size_t>(index) < staged_newgame_grfs.size() &&
		shared_state->request_width < Ttd3dBridge::MAX_NEWGRF_PARAMETERS) {
		GRFConfig &config = *staged_newgame_grfs[index];
		const uint32_t parameter_index = shared_state->request_width;
		const bool has_action14 = config.num_valid_params != GRFConfig::MAX_NUM_PARAMS || !config.param_info.empty();
		const uint32_t parameter_count = has_action14 ? config.num_valid_params : static_cast<uint32_t>(config.param.size());
		if (parameter_index < parameter_count) {
			GRFParameterInfo fallback_info(parameter_index);
			const GRFParameterInfo *info = &fallback_info;
			if (parameter_index < config.param_info.size() && config.param_info[parameter_index].has_value())
				info = &*config.param_info[parameter_index];
			if (info->type != GRFParameterType::Bool || shared_state->request_argument <= 1) {
				config.SetValue(*info, shared_state->request_argument);
				shared_state->command_error = INVALID_STRING_ID.base();
				shared_state->command_result = 1;
			}
		}
	} else if ((operation == 7 || operation == 8) && index >= 0 && static_cast<size_t>(index) < staged_newgame_grfs.size()) {
		GRFConfig &config = *staged_newgame_grfs[index];
		const bool has_action14 = config.num_valid_params != GRFConfig::MAX_NUM_PARAMS || !config.param_info.empty();
		if (!has_action14 && operation == 7 && config.param.size() < config.num_valid_params) {
			config.param.emplace_back(0);
			shared_state->command_error = INVALID_STRING_ID.base();
			shared_state->command_result = 1;
		} else if (!has_action14 && operation == 8 && !config.param.empty()) {
			config.param.pop_back();
			shared_state->command_error = INVALID_STRING_ID.base();
			shared_state->command_result = 1;
		}
	} else if (operation == 4 && index == 0) {
		std::unordered_set<uint32_t> identifiers;
		bool valid = staged_newgame_grfs.size() <= NETWORK_MAX_GRF_COUNT;
		for (const auto &config : staged_newgame_grfs) {
			if (config->flags.Test(GRFConfigFlag::Static)) continue;
			valid &= identifiers.insert(FlattenNewGRFLabel(config->ident.grfid)).second;
		}
		if (valid) {
			CopyGRFConfigList(_grfconfig_newgame, staged_newgame_grfs, true);
			ResetGRFConfig(false);
			ReloadNewGRFData();
			staged_newgame_grfs.clear();
			staged_newgame_grfs_ready = false;
			shared_state->command_error = INVALID_STRING_ID.base();
			shared_state->command_result = 1;
		}
	} else if (operation == 5 && index == 0) {
		staged_newgame_grfs.clear();
		staged_newgame_grfs_ready = false;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_result = 1;
	}
	PublishCommandResponse(sequence);
}

void ProcessListNewGRFParameters(int32_t sequence) noexcept
{
	const uint32_t grf_index = static_cast<uint32_t>(std::max(shared_state->request_x, 0));
	const uint32_t offset = static_cast<uint32_t>(std::max(shared_state->request_y, 0));
	const uint32_t limit = std::clamp(shared_state->request_argument, 1u, Ttd3dBridge::MAX_NEWGRF_PARAMETERS);
	CopyNewGRFParameterCatalog(grf_index, offset, limit);
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::NewGRFParametersReady);
	PublishCommandResponse(sequence);
}

void ProcessRefreshNewGRFContent(int32_t sequence) noexcept
{
	shared_state->command_result = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking || _game_mode != GameMode::Menu ||
		newgrf_content_state == Ttd3dBridge::NewGRFContentDownloading) {
		shared_state->command_error = _networking ? Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED : INVALID_STRING_ID.base();
		PublishCommandResponse(sequence);
		return;
	}

	EnsureNewGRFContentCallback();
	CloseWindowById(WindowClass::Network, NetworkWindowNumber::ContentList);
	_network_content_client.Clear();
	newgrf_content_state = Ttd3dBridge::NewGRFContentLoading;
	newgrf_content_received_rows = 0;
	newgrf_content_request_time = std::chrono::steady_clock::now();
	newgrf_content_last_row_time = newgrf_content_request_time;
	newgrf_content_download_total_files = 0;
	newgrf_content_download_completed_files = 0;
	newgrf_content_download_total_bytes = 0;
	newgrf_content_downloaded_bytes = 0;
	_network_content_client.RequestContentList(ContentType::NewGRF);
	shared_state->command_result = 1;
	PublishCommandResponse(sequence);
}

void CopyNewGRFContentCatalog(uint32_t offset, uint32_t limit)
{
	const auto now = std::chrono::steady_clock::now();
	if (newgrf_content_state == Ttd3dBridge::NewGRFContentLoading) {
		if (newgrf_content_received_rows != 0 && now - newgrf_content_last_row_time > std::chrono::milliseconds(1500)) {
			newgrf_content_state = Ttd3dBridge::NewGRFContentReadyState;
		} else if (newgrf_content_received_rows == 0 && now - newgrf_content_request_time > std::chrono::seconds(30)) {
			newgrf_content_state = Ttd3dBridge::NewGRFContentFailed;
		}
	}
	std::vector<const ContentInfo *> content;
	for (const ContentInfo &info : _network_content_client.Info()) {
		if (info.type == ContentType::NewGRF && info.filesize != 0) content.push_back(&info);
	}
	std::ranges::sort(content, [](const ContentInfo *a, const ContentInfo *b) {
		const int name_order = StrNaturalCompare(a->name, b->name, true);
		if (name_order != 0) return name_order < 0;
		return StrNaturalCompare(a->version, b->version, true) < 0;
	});

	shared_state->newgrf_content_state = newgrf_content_state;
	shared_state->newgrf_content_total_count = static_cast<uint32_t>(content.size());
	shared_state->newgrf_content_offset = offset;
	shared_state->newgrf_content_count = 0;
	shared_state->newgrf_content_truncated = 0;
	shared_state->newgrf_content_download_total_files = newgrf_content_download_total_files;
	shared_state->newgrf_content_download_completed_files = newgrf_content_download_completed_files;
	shared_state->newgrf_content_download_total_bytes = newgrf_content_download_total_bytes;
	shared_state->newgrf_content_downloaded_bytes = newgrf_content_downloaded_bytes;
	std::memset(shared_state->newgrf_content, 0, sizeof(shared_state->newgrf_content));
	for (uint32_t i = offset; i < content.size() && shared_state->newgrf_content_count < limit; ++i) {
		const ContentInfo &info = *content[i];
		auto &record = shared_state->newgrf_content[shared_state->newgrf_content_count++];
		record.content_id = info.id;
		record.grfid = info.unique_id;
		record.file_size = info.filesize;
		record.state = to_underlying(info.state);
		if (info.upgrade) record.flags |= 1u << 0;
		if (info.state == ContentInfo::State::Selected) record.flags |= 1u << 1;
		if (info.state == ContentInfo::State::Autoselected) record.flags |= 1u << 2;
		std::copy(info.md5sum.begin(), info.md5sum.end(), record.md5sum);
		CopyUtf8Text(record.name, info.name);
		CopyUtf8Text(record.version, info.version);
		CopyUtf8Text(record.description, StripOpenTTDControlCodes(info.description));
		CopyUtf8Text(record.url, info.url);
	}
	shared_state->newgrf_content_truncated = offset + shared_state->newgrf_content_count < shared_state->newgrf_content_total_count ? 1u : 0u;
}

void ProcessListNewGRFContent(int32_t sequence) noexcept
{
	const uint32_t offset = static_cast<uint32_t>(std::max(shared_state->request_x, 0));
	const uint32_t limit = std::clamp(shared_state->request_argument, 1u, Ttd3dBridge::MAX_NEWGRF_CONTENT_RECORDS);
	CopyNewGRFContentCatalog(offset, limit);
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::NewGRFContentReady);
	PublishCommandResponse(sequence);
}

void ProcessSelectNewGRFContent(int32_t sequence) noexcept
{
	shared_state->command_result = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	const ContentID content_id = shared_state->request_argument;
	if (!_networking && _game_mode == GameMode::Menu && newgrf_content_state != Ttd3dBridge::NewGRFContentDownloading) {
		for (const ContentInfo &info : _network_content_client.Info()) {
			if (info.type != ContentType::NewGRF || info.id != content_id) continue;
			if (shared_state->request_width != 0) _network_content_client.Select(content_id);
			else _network_content_client.Unselect(content_id);
			shared_state->command_result = 1;
			break;
		}
	}
	if (_networking) shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
	PublishCommandResponse(sequence);
}

void ProcessDownloadNewGRFContent(int32_t sequence) noexcept
{
	shared_state->command_result = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking || _game_mode != GameMode::Menu || newgrf_content_state == Ttd3dBridge::NewGRFContentDownloading) {
		if (_networking) shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	EnsureNewGRFContentCallback();
	_network_content_client.DownloadSelectedContent(newgrf_content_download_total_files, newgrf_content_download_total_bytes);
	newgrf_content_downloaded_bytes = 0;
	newgrf_content_download_completed_files = 0;
	if (newgrf_content_download_total_files != 0) {
		newgrf_content_state = Ttd3dBridge::NewGRFContentDownloading;
		shared_state->command_result = 1;
	} else {
		newgrf_content_state = Ttd3dBridge::NewGRFContentReadyState;
	}
	shared_state->newgrf_content_state = newgrf_content_state;
	shared_state->newgrf_content_download_total_files = newgrf_content_download_total_files;
	shared_state->newgrf_content_download_completed_files = newgrf_content_download_completed_files;
	shared_state->newgrf_content_download_total_bytes = newgrf_content_download_total_bytes;
	shared_state->newgrf_content_downloaded_bytes = newgrf_content_downloaded_bytes;
	PublishCommandResponse(sequence);
}

void ProcessCancelNewGRFContentDownload(int32_t sequence) noexcept
{
	shared_state->command_result = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (newgrf_content_state == Ttd3dBridge::NewGRFContentDownloading) {
		_network_content_client.Cancel();
		newgrf_content_state = Ttd3dBridge::NewGRFContentReadyState;
		shared_state->command_result = 1;
	}
	PublishCommandResponse(sequence);
}

void ProcessListRefitOptions(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	shared_state->refit_option_count = 0;
	shared_state->refit_options_vehicle_id = vehicle_value < 0 ? UINT32_MAX : static_cast<uint32_t>(vehicle_value);
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::RefitOptionsReady);
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			for (const auto &cargo_spec : _sorted_cargo_specs) {
				const CargoType cargo = cargo_spec->Index();
				struct NativeSubtype { uint8_t id; StringID name; };
				std::vector<NativeSubtype> subtypes;
				bool first_eligible_part = true;
				bool cargo_supported = false;
				for (Vehicle *part = vehicle; part != nullptr; part = part->Next()) {
					if (part != vehicle && !vehicle->IsGroundVehicle()) break;
					const Engine *engine = part->GetEngine();
					if (!engine->CanCarryCargo() || !engine->info.refit_mask.Test(cargo)) continue;
					cargo_supported = true;
					if (engine->info.callback_mask.Test(VehicleCallbackMask::CargoSuffix)) {
						CargoType old_cargo = part->cargo_type;
						uint8_t old_subtype = part->cargo_subtype;
						part->cargo_type = cargo;
						for (uint refit_cycle = 0; refit_cycle < 256; ++refit_cycle) {
							part->cargo_subtype = static_cast<uint8_t>(refit_cycle);
							part->First()->InvalidateNewGRFCache();
							part->InvalidateNewGRFCache();
							const StringID subtype_name = GetCargoSubtypeText(part);
							if (subtype_name == STR_EMPTY) {
								if (!first_eligible_part) {
									std::erase_if(subtypes, [refit_cycle](const NativeSubtype &candidate) { return candidate.id >= refit_cycle; });
								}
								break;
							}
							if (first_eligible_part) {
								subtypes.push_back({static_cast<uint8_t>(refit_cycle), subtype_name});
							} else {
								auto found = std::find_if(subtypes.begin(), subtypes.end(), [refit_cycle](const NativeSubtype &candidate) { return candidate.id == refit_cycle; });
								if (found != subtypes.end() && found->name != subtype_name) subtypes.erase(found);
							}
						}
						part->cargo_type = old_cargo;
						part->cargo_subtype = old_subtype;
						part->First()->InvalidateNewGRFCache();
						part->InvalidateNewGRFCache();
					}
					first_eligible_part = false;
				}
				if (!cargo_supported) continue;
				auto append_option = [&](uint8_t subtype, StringID subtype_name) {
					if (shared_state->refit_option_count >= Ttd3dBridge::MAX_REFIT_OPTIONS) return;
					auto [cost, capacity, mail_capacity, cargo_capacities] = Command<Commands::RefitVehicle>::Do(
						DoCommandFlag::QueryCost, vehicle->index, cargo, subtype, false, false, 0);
					if (cost.Failed()) return;
					auto &record = shared_state->refit_options[shared_state->refit_option_count++];
					std::memset(&record, 0, sizeof(record));
					record.cargo_type = cargo;
					record.subtype = subtype;
					record.cost = cost.GetCost();
					record.capacity = capacity;
					record.mail_capacity = mail_capacity;
					record.subtype_string_id = subtype_name.base();
					if (subtype != UINT8_MAX) {
						const std::string display_name = GetString(subtype_name);
						std::memcpy(record.subtype_name, display_name.data(), std::min(display_name.size(), sizeof(record.subtype_name) - 1));
					}
				};
				append_option(UINT8_MAX, STR_EMPTY); // Native "keep current subtype" option.
				for (const NativeSubtype &subtype : subtypes) append_option(subtype.id, subtype.name);
			}
		}
	}
	std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
}

void ProcessListAutoReplaceCandidates(int32_t sequence) noexcept
{
	const int32_t from_value = shared_state->request_x;
	shared_state->autoreplace_candidate_from_engine = from_value < 0 ? UINT32_MAX : static_cast<uint32_t>(from_value);
	shared_state->autoreplace_candidate_count = 0;
	shared_state->autoreplace_candidates_truncated = 0;
	std::memset(shared_state->autoreplace_candidate_source_name, 0, sizeof(shared_state->autoreplace_candidate_source_name));
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::AutoReplaceCandidatesReady);
	const EngineID from_id{static_cast<uint16_t>(from_value)};
	const Engine *from = from_value >= 0 && from_value <= UINT16_MAX ? Engine::GetIfValid(from_id) : nullptr;
	if (from != nullptr) {
		const std::string name = GetString(STR_ENGINE_NAME, PackEngineNameDParam(
			from->index, EngineNameContext::AutoreplaceVehicleInUse));
		CopyUtf8Text(shared_state->autoreplace_candidate_source_name, name);
	}
	if (from != nullptr && Company::IsValidID(_local_company) && !_networking && _game_mode == GameMode::Normal) {
		for (const Engine *to : Engine::IterateType(from->type)) {
			if (to->index == from->index || !CheckAutoreplaceValidity(from->index, to->index, _local_company)) continue;
			if (shared_state->autoreplace_candidate_count >= Ttd3dBridge::MAX_AUTOREPLACE_CANDIDATES) {
				shared_state->autoreplace_candidates_truncated = 1;
				break;
			}
			shared_state->autoreplace_candidates[shared_state->autoreplace_candidate_count++] = to->index.base();
		}
	}
	std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
}

void ProcessReplaceVehicleCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const bool quote_only = (shared_state->request_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if ((_networking && _network_dedicated) || _game_mode != GameMode::Normal || !Company::IsValidID(_local_company)) {
		shared_state->command_error = (_networking && _network_dedicated) ? Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED : Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		const VehicleID vehicle_id{static_cast<uint16_t>(vehicle_value)};
		const CommandCost estimate = Command<Commands::AutoreplaceVehicle>::Do(DoCommandFlag::QueryCost, vehicle_id);
		if (quote_only) {
			shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
			shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
			if (estimate.Failed()) {
				shared_state->command_error = estimate.GetErrorMessage().base();
				shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
			}
			SetCommandErrorText(estimate);
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::AutoreplaceVehicle>::Post(callback, vehicle_id);
		});
		return;
	}
	shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
	PublishCommandResponse(sequence);
}

void ProcessReplaceDepotVehiclesCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const bool quote_only = (shared_state->request_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if ((_networking && _network_dedicated) || _game_mode != GameMode::Normal || !Company::IsValidID(_local_company)) {
		shared_state->command_error = (_networking && _network_dedicated) ? Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED : Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		const Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->owner == _local_company && vehicle->IsStoppedInDepot()) {
			const TileIndex depot = vehicle->tile;
			const VehicleType type = vehicle->type;
			const CommandCost estimate = Command<Commands::DepotMassAutoreplace>::Do(DoCommandFlag::QueryCost, depot, type);
			if (quote_only) {
				shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
				shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
				if (estimate.Failed()) {
					shared_state->command_error = estimate.GetErrorMessage().base();
					shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
				}
				SetCommandErrorText(estimate);
				PublishCommandResponse(sequence);
				return;
			}
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::DepotMassAutoreplace>::Post(callback, depot, type);
			});
			return;
		}
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
	}
	PublishCommandResponse(sequence);
}

void ProcessInsertStationOrderCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const int32_t station_value = shared_state->request_y;
	const uint32_t order_index = shared_state->request_argument;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && station_value >= 0 && station_value <= UINT16_MAX &&
		order_index <= UINT8_MAX) {
		const Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		const StationID station_id{static_cast<uint16_t>(station_value)};
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle() && Station::GetIfValid(station_id) != nullptr) {
			Order order;
			order.MakeGoToStation(station_id);
			/* Road vehicles do not support train platform near/middle stop locations. */
			order.SetStopLocation(OrderStopLocation::FarEnd);
			const VehicleID vehicle_id = vehicle->index;
			const VehicleOrderID insert_at = order_index == UINT8_MAX
				? vehicle->GetNumOrders()
				: static_cast<VehicleOrderID>(order_index);
			const CommandCost estimate = Command<Commands::InsertOrder>::Do(
				DoCommandFlag::QueryCost, vehicle_id, insert_at, order);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::InsertOrder>::Post(callback, vehicle->tile, vehicle_id, insert_at, order);
			});
			return;
		}
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		CopyUtf8Text(shared_state->command_error_text, "Vehicle or station is no longer valid");
	}
	PublishCommandResponse(sequence);
}

void ProcessStartStopVehicleCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const CommandCost estimate = Command<Commands::StartStopVehicle>::Do(
				DoCommandFlag::QueryCost, vehicle->index, false);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::StartStopVehicle>::Post(
					callback, vehicle->tile, vehicle->index, false);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessInsertConditionalOrderCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const uint32_t order_index = shared_state->request_argument;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && order_index <= UINT8_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			Order order;
			order.MakeConditional(0);
			const VehicleOrderID insert_at = static_cast<VehicleOrderID>(order_index);
			const CommandCost estimate = Command<Commands::InsertOrder>::Do(
				DoCommandFlag::QueryCost, vehicle->index, insert_at, order);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::InsertOrder>::Post(callback, vehicle->tile, vehicle->index, insert_at, order);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessInsertNearestDepotOrderCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const uint32_t order_index = shared_state->request_argument;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && order_index <= UINT8_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			Order order{};
			order.MakeGoToDepot(DepotID::Invalid(), OrderDepotTypeFlag::PartOfOrders, OrderNonStopFlags{});
			order.SetDepotActionType(OrderDepotActionFlag::NearestDepot);
			const VehicleOrderID insert_at = static_cast<VehicleOrderID>(order_index);
			const CommandCost estimate = Command<Commands::InsertOrder>::Do(
				DoCommandFlag::QueryCost, vehicle->index, insert_at, order);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::InsertOrder>::Post(callback, vehicle->tile, vehicle->index, insert_at, order);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessVehicleGroupCommand(int32_t sequence, Ttd3dBridge::RequestKind kind) noexcept
{
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}

	if (kind == Ttd3dBridge::RequestKind::CreateGroup) {
		if (shared_state->request_x < 0 || shared_state->request_x >= static_cast<int32_t>(VehicleType::CompanyEnd) ||
			shared_state->request_y < 0 || shared_state->request_y > UINT16_MAX) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			PublishCommandResponse(sequence);
			return;
		}
		const VehicleType type = static_cast<VehicleType>(shared_state->request_x);
		const GroupID parent{static_cast<uint16_t>(shared_state->request_y)};
		const auto [estimate, ignored_group] = Command<Commands::CreateGroup>::Do(DoCommandFlag::QueryCost, type, parent);
		(void)ignored_group;
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::CreateGroup>::Post(callback, type, parent);
		});
		return;
	}

	if (kind == Ttd3dBridge::RequestKind::RenameGroup) {
		if (shared_state->request_x < 0 || shared_state->request_x > UINT16_MAX) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			PublishCommandResponse(sequence);
			return;
		}
		const GroupID group{static_cast<uint16_t>(shared_state->request_x)};
		const size_t name_length = strnlen(shared_state->request_filename, sizeof(shared_state->request_filename));
		const std::string name(shared_state->request_filename, name_length);
		const CommandCost estimate = Command<Commands::AlterGroup>::Do(
			DoCommandFlag::QueryCost, AlterGroupMode::Rename, group, GroupID::Invalid(), name);
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::AlterGroup>::Post(callback, AlterGroupMode::Rename, group, GroupID::Invalid(), name);
		});
		return;
	}

	if (kind == Ttd3dBridge::RequestKind::DeleteGroup) {
		if (shared_state->request_x < 0 || shared_state->request_x > UINT16_MAX) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			PublishCommandResponse(sequence);
			return;
		}
		const GroupID group{static_cast<uint16_t>(shared_state->request_x)};
		const CommandCost estimate = Command<Commands::DeleteGroup>::Do(DoCommandFlag::QueryCost, group);
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::DeleteGroup>::Post(callback, group);
		});
		return;
	}

	if (kind == Ttd3dBridge::RequestKind::AssignVehicleGroup) {
		if (shared_state->request_x < 0 || shared_state->request_x > UINT16_MAX ||
			shared_state->request_y < 0 || shared_state->request_y > UINT16_MAX || shared_state->request_argument > 1) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			PublishCommandResponse(sequence);
			return;
		}
		const GroupID group{static_cast<uint16_t>(shared_state->request_y)};
		const VehicleID vehicle{static_cast<uint16_t>(shared_state->request_x)};
		const bool add_shared = shared_state->request_argument != 0;
		const auto [estimate, ignored_group] = Command<Commands::AddVehicleToGroup>::Do(
			DoCommandFlag::QueryCost, group, vehicle, add_shared, VehicleListIdentifier{});
		(void)ignored_group;
		Vehicle *vehicle_instance = Vehicle::GetIfValid(vehicle);
		if (vehicle_instance == nullptr) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			PublishCommandResponse(sequence);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::AddVehicleToGroup>::Post(
				callback, group, vehicle, add_shared, VehicleListIdentifier{});
		});
		return;
	}

	if (kind == Ttd3dBridge::RequestKind::SetAutoreplace) {
		if (shared_state->request_x < 0 || shared_state->request_x > UINT16_MAX ||
			shared_state->request_y < 0 || shared_state->request_y > UINT16_MAX ||
			shared_state->request_width > UINT16_MAX || shared_state->request_argument > 1) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			PublishCommandResponse(sequence);
			return;
		}
		const GroupID group{static_cast<uint16_t>(shared_state->request_x)};
		const EngineID from{static_cast<uint16_t>(shared_state->request_y)};
		const EngineID to{static_cast<uint16_t>(shared_state->request_width)};
		const bool when_old = shared_state->request_argument != 0;
		const CommandCost estimate = Command<Commands::SetAutoreplace>::Do(
			DoCommandFlag::QueryCost, group, from, to, when_old);
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::SetAutoreplace>::Post(callback, group, from, to, when_old);
		});
		return;
	}

	if (kind == Ttd3dBridge::RequestKind::SetGroupFlag) {
		if (shared_state->request_x < 0 || shared_state->request_x > UINT16_MAX ||
			shared_state->request_y < 0 || shared_state->request_y > 1 ||
			shared_state->request_width > 1 || shared_state->request_argument > 1) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			PublishCommandResponse(sequence);
			return;
		}
		const GroupID group{static_cast<uint16_t>(shared_state->request_x)};
		const GroupFlag flag = shared_state->request_y == 0 ? GroupFlag::ReplaceProtection : GroupFlag::ReplaceWagonRemoval;
		const bool value = shared_state->request_argument != 0;
		const bool recursive = shared_state->request_width != 0;
		const CommandCost estimate = Command<Commands::SetGroupFlag>::Do(
			DoCommandFlag::QueryCost, group, flag, value, recursive);
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::SetGroupFlag>::Post(callback, group, flag, value, recursive);
		});
		return;
	}

	if (kind == Ttd3dBridge::RequestKind::SetGroupParent) {
		if (shared_state->request_x < 0 || shared_state->request_x > UINT16_MAX ||
			shared_state->request_y < 0 || shared_state->request_y > UINT16_MAX) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			PublishCommandResponse(sequence);
			return;
		}
		const GroupID group{static_cast<uint16_t>(shared_state->request_x)};
		const GroupID parent{static_cast<uint16_t>(shared_state->request_y)};
		const CommandCost estimate = Command<Commands::AlterGroup>::Do(
			DoCommandFlag::QueryCost, AlterGroupMode::SetParent, group, parent, std::string{});
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::AlterGroup>::Post(
				callback, AlterGroupMode::SetParent, group, parent, std::string{});
		});
		return;
	}

	shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
	PublishCommandResponse(sequence);
}

void ProcessReverseTrainCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const CommandCost estimate = Command<Commands::ReverseTrainDirection>::Do(
				DoCommandFlag::QueryCost, vehicle->index, false);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::ReverseTrainDirection>::Post(
					callback, vehicle->tile, vehicle->index, false);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessSendTrainToDepotCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const uint32_t packed = shared_state->request_argument;
	const DepotCommandFlags base_flags = (packed & Ttd3dBridge::SEND_TO_DEPOT_SERVICE) != 0
		? DepotCommandFlag::Service
		: DepotCommandFlags{};
	const bool mass_send = (packed & Ttd3dBridge::SEND_TO_DEPOT_MASS) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (mass_send) {
		const uint32_t raw_vtype = (packed >> Ttd3dBridge::SEND_TO_DEPOT_VTYPE_SHIFT) & 0xFFu;
		const uint32_t raw_list_type = (packed >> Ttd3dBridge::SEND_TO_DEPOT_LIST_TYPE_SHIFT) & 0xFFu;
		if (Map::SizeX() == 0 || Map::SizeY() == 0 || raw_vtype >= 4u ||
			raw_list_type >= to_underlying(VehicleListType::End)) {
			PublishCommandResponse(sequence);
			return;
		}
		const VehicleListType list_type = static_cast<VehicleListType>(raw_list_type);
		uint32_t list_index = 0;
		if (list_type != VehicleListType::Company) {
			if (vehicle_value < 0 || vehicle_value > UINT16_MAX) {
				PublishCommandResponse(sequence);
				return;
			}
			list_index = static_cast<uint32_t>(vehicle_value);
		}
		const VehicleListIdentifier vli(list_type, static_cast<VehicleType>(raw_vtype), _current_company, list_index);
		if (vli.Valid()) {
			const DepotCommandFlags depot_flags = base_flags | DepotCommandFlag::MassSend;
			const CommandCost estimate = Command<Commands::SendVehicleToDepot>::Do(
				DoCommandFlag::QueryCost, VehicleID::Invalid(), depot_flags, vli);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::SendVehicleToDepot>::Post(
					callback, VehicleID::Invalid(), depot_flags, vli);
			});
			return;
		}
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const CommandCost estimate = Command<Commands::SendVehicleToDepot>::Do(
				DoCommandFlag::QueryCost, vehicle->index, base_flags, VehicleListIdentifier{});
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::SendVehicleToDepot>::Post(
					callback, vehicle->index, base_flags, VehicleListIdentifier{});
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessRenameVehicleCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const char *name_end = static_cast<const char *>(std::memchr(
		shared_state->request_filename, '\0', sizeof(shared_state->request_filename)));
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value < 0 || vehicle_value > UINT16_MAX || name_end == nullptr) {
		PublishCommandResponse(sequence);
		return;
	}
	const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
	if (name_length >= Ttd3dBridge::MAX_VEHICLE_NAME_BYTES) {
		PublishCommandResponse(sequence);
		return;
	}
	Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
	if (vehicle == nullptr || !vehicle->IsPrimaryVehicle()) {
		PublishCommandResponse(sequence);
		return;
	}
	const std::string name(shared_state->request_filename, name_length);
	const CommandCost estimate = Command<Commands::RenameVehicle>::Do(
		DoCommandFlag::QueryCost, vehicle->index, name);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::RenameVehicle>::Post(callback, vehicle->index, name);
	});
}

void ProcessRenameCompanyIdentityCommand(int32_t sequence, bool president) noexcept
{
	const char *name_end = static_cast<const char *>(std::memchr(
		shared_state->request_filename, '\0', sizeof(shared_state->request_filename)));
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (!Company::IsValidID(_local_company) || name_end == nullptr) {
		PublishCommandResponse(sequence);
		return;
	}
	const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
	const size_t name_capacity = president ? Ttd3dBridge::MAX_PRESIDENT_NAME_BYTES : Ttd3dBridge::MAX_COMPANY_NAME_BYTES;
	if (name_length >= name_capacity) {
		PublishCommandResponse(sequence);
		return;
	}
	const std::string name(shared_state->request_filename, name_length);
	if (president) {
		const CommandCost estimate = Command<Commands::RenamePresident>::Do(DoCommandFlag::QueryCost, name);
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::RenamePresident>::Post(callback, name);
		});
	} else {
		const CommandCost estimate = Command<Commands::RenameCompany>::Do(DoCommandFlag::QueryCost, name);
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::RenameCompany>::Post(callback, name);
		});
	}
}

void ProcessClearVehicleOrdersCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	ClearCommandErrorText();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const uint16_t original_order_count = vehicle->GetNumManualOrders();
			for (uint16_t removed = 0; removed < original_order_count && vehicle->GetNumManualOrders() > 0; ++removed) {
				const CommandCost result = Command<Commands::DeleteOrder>::Do(
					DoCommandFlag::Execute, vehicle->index, VehicleOrderID{0});
				if (result.Failed()) {
					shared_state->command_error = result.GetErrorMessage().base();
					shared_state->command_extra_error = result.GetExtraErrorMessage().base();
					SetCommandErrorText(result);
					PublishCommandResponse(sequence);
					return;
				}
				shared_state->command_cost += static_cast<int64_t>(result.GetCost());
			}
			shared_state->command_result = 1;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessMoveVehicleOrderCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const uint16_t moving_order = static_cast<uint16_t>(shared_state->request_argument & 0xFFFFu);
	const uint16_t target_order = static_cast<uint16_t>(shared_state->request_argument >> 16);
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && moving_order <= UINT8_MAX && target_order <= UINT8_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const VehicleOrderID from = static_cast<VehicleOrderID>(moving_order);
			const VehicleOrderID to = static_cast<VehicleOrderID>(target_order);
			const CommandCost estimate = Command<Commands::MoveOrder>::Do(
				DoCommandFlag::QueryCost, vehicle->index, from, to);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::MoveOrder>::Post(callback, vehicle->tile, vehicle->index, from, to);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessDeleteVehicleOrderCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const uint32_t order_value = shared_state->request_y;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && order_value <= UINT8_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const VehicleOrderID order = static_cast<VehicleOrderID>(order_value);
			const CommandCost estimate = Command<Commands::DeleteOrder>::Do(
				DoCommandFlag::QueryCost, vehicle->index, order);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::DeleteOrder>::Post(callback, vehicle->tile, vehicle->index, order);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessSkipToVehicleOrderCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const uint32_t order_value = shared_state->request_y;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && order_value <= UINT8_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const VehicleOrderID order = static_cast<VehicleOrderID>(order_value);
			const CommandCost estimate = Command<Commands::SkipToOrder>::Do(
				DoCommandFlag::QueryCost, vehicle->index, order);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::SkipToOrder>::Post(callback, vehicle->tile, vehicle->index, order);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessModifyVehicleOrderCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const uint32_t order_value = shared_state->request_y;
	const uint8_t modify_flag = static_cast<uint8_t>(shared_state->request_argument & 0xFFu);
	const uint16_t data = static_cast<uint16_t>((shared_state->request_argument >> 8) & 0xFFFFu);
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && order_value <= UINT8_MAX && modify_flag < MOF_END) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const VehicleOrderID order_index = static_cast<VehicleOrderID>(order_value);
			const ModifyOrderFlags flag = static_cast<ModifyOrderFlags>(modify_flag);
			const CommandCost estimate = Command<Commands::ModifyOrder>::Do(
				DoCommandFlag::QueryCost, vehicle->index, order_index, flag, data);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::ModifyOrder>::Post(callback, vehicle->tile, vehicle->index, order_index, flag, data);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessChangeVehicleTimetableCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const uint32_t order_value = shared_state->request_y;
	const uint8_t timetable_flag = static_cast<uint8_t>(shared_state->request_argument & 0xFFu);
	const uint16_t display_value = static_cast<uint16_t>((shared_state->request_argument >> 8) & 0xFFFFu);
	const uint32_t ticks_per_unit = _settings_client.gui.timetable_mode == TimetableMode::Days ? Ticks::DAY_TICKS :
		_settings_client.gui.timetable_mode == TimetableMode::Seconds ? Ticks::TICKS_PER_SECOND : 1u;
	const uint16_t data = static_cast<uint16_t>(std::min<uint32_t>(
		static_cast<uint32_t>(display_value) * ticks_per_unit, UINT16_MAX));
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && order_value <= UINT8_MAX && timetable_flag <= MTF_TRAVEL_TIME) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const VehicleOrderID order_index = static_cast<VehicleOrderID>(order_value);
			const ModifyTimetableFlags flag = static_cast<ModifyTimetableFlags>(timetable_flag);
			const CommandCost estimate = Command<Commands::ChangeTimetable>::Do(
				DoCommandFlag::QueryCost, vehicle->index, order_index, flag, data);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::ChangeTimetable>::Post(callback, vehicle->index, order_index, flag, data);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessBulkChangeVehicleTimetableCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const uint8_t timetable_flag = static_cast<uint8_t>(shared_state->request_argument & 0xFFu);
	const uint16_t display_value = static_cast<uint16_t>((shared_state->request_argument >> 8) & 0xFFFFu);
	const uint32_t ticks_per_unit = _settings_client.gui.timetable_mode == TimetableMode::Days ? Ticks::DAY_TICKS :
		_settings_client.gui.timetable_mode == TimetableMode::Seconds ? Ticks::TICKS_PER_SECOND : 1u;
	const uint16_t data = static_cast<uint16_t>(std::min<uint32_t>(static_cast<uint32_t>(display_value) * ticks_per_unit, UINT16_MAX));
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && timetable_flag <= 1) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const ModifyTimetableFlags flag = timetable_flag == 0 ? MTF_WAIT_TIME : MTF_TRAVEL_TIME;
			const CommandCost estimate = Command<Commands::ChangeTimetableBulk>::Do(DoCommandFlag::QueryCost, vehicle->index, flag, data);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::ChangeTimetableBulk>::Post(callback, vehicle->index, flag, data);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessSetVehicleTimetableAutofillCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const bool autofill = (shared_state->request_argument & 1u) != 0;
	const bool preserve_wait_time = (shared_state->request_argument & 2u) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && (shared_state->request_argument & ~3u) == 0) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const CommandCost estimate = Command<Commands::AutofillTimetable>::Do(
				DoCommandFlag::QueryCost, vehicle->index, autofill, preserve_wait_time);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::AutofillTimetable>::Post(callback, vehicle->index, autofill, preserve_wait_time);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessSetVehicleOnTimeCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const bool apply_to_group = (shared_state->request_argument & 1u) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && (shared_state->request_argument & ~1u) == 0) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const CommandCost estimate = Command<Commands::SetVehicleOnTime>::Do(
				DoCommandFlag::QueryCost, vehicle->index, apply_to_group);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::SetVehicleOnTime>::Post(callback, vehicle->index, apply_to_group);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessSetTimetableStartCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const int32_t start_year_value = shared_state->request_y;
	const uint8_t start_month_value = static_cast<uint8_t>(shared_state->request_argument & 0xFFu);
	const uint8_t start_day_value = static_cast<uint8_t>((shared_state->request_argument >> 8) & 0xFFu);
	const bool timetable_all = (shared_state->request_argument & (1u << 16)) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && start_year_value >= 0 &&
		start_year_value <= EconomyTime::MAX_YEAR.base() &&
		start_month_value < 12 && start_day_value >= 1 && start_day_value <= 31 &&
		(shared_state->request_argument & ~0x1FFFFu) == 0) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		const TimerGameEconomy::Year start_year{start_year_value};
		const TimerGameEconomy::Date start_date = TimerGameEconomy::ConvertYMDToDate(
			start_year, start_month_value, start_day_value);
		const auto validated_ymd = TimerGameEconomy::ConvertDateToYMD(start_date);
		const int64_t days_from_now = (start_date - TimerGameEconomy::date).base();
		/* Bound conversion before multiplying to game ticks. The native command
		 * applies the exact OpenTTD start-date limits and timetable validation. */
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle() &&
			validated_ymd.year == start_year && validated_ymd.month == start_month_value && validated_ymd.day == start_day_value &&
			days_from_now >= -366 && days_from_now <= 6000) {
			const TimerGameTick::Ticks tick_offset = static_cast<TimerGameTick::Ticks>(days_from_now * Ticks::DAY_TICKS) - TimerGameEconomy::date_fract;
			const TimerGameTick::TickCounter start_tick = TimerGameTick::counter + tick_offset;
			const CommandCost estimate = Command<Commands::SetTimetableStart>::Do(
				DoCommandFlag::QueryCost, vehicle->index, timetable_all, start_tick);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::SetTimetableStart>::Post(callback, vehicle->index, timetable_all, start_tick);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessSetVehicleOrderRefitCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	const uint32_t order_value = shared_state->request_y;
	const CargoType cargo = static_cast<CargoType>(shared_state->request_argument & 0xFFu);
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX && order_value <= UINT8_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle()) {
			const VehicleOrderID order_index = static_cast<VehicleOrderID>(order_value);
			const CommandCost estimate = Command<Commands::OrderRefit>::Do(
				DoCommandFlag::QueryCost, vehicle->index, order_index, cargo);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::OrderRefit>::Post(callback, vehicle->tile, vehicle->index, order_index, cargo);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessRemoveSingleRoadCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
	const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
	const uint32_t packed_argument = shared_state->request_argument;
	const uint32_t axis_value = packed_argument & 0xFFu;
	const uint32_t road_type_value = (packed_argument >> 8) & 0xFFu;
	const bool quote_only = (packed_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
		return;
	}

	if (Map::SizeX() != 0 && Map::SizeY() != 0 && x >= 0 && y >= 0 && end_x >= 0 && end_y >= 0 &&
		static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY() &&
		static_cast<uint32_t>(end_x) < Map::SizeX() && static_cast<uint32_t>(end_y) < Map::SizeY() &&
		axis_value < 2 && road_type_value < ROADTYPE_END) {
		TileIndex start_tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
		TileIndex end_tile = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
		const RoadType road_type{static_cast<uint8_t>(road_type_value)};
		const Axis axis = axis_value == 0 ? Axis::X : Axis::Y;
		if ((axis == Axis::X && static_cast<uint32_t>(y) != static_cast<uint32_t>(end_y)) ||
			(axis == Axis::Y && static_cast<uint32_t>(x) != static_cast<uint32_t>(end_x))) {
			shared_state->command_error = INVALID_STRING_ID.base();
		} else {
			auto estimate_result = Command<Commands::RemoveRoadLong>::Do(
				DoCommandFlag::QueryCost, end_tile, start_tile, road_type, axis, true, false);
			const CommandCost &estimate = ExtractCommandCost(estimate_result);
			if (quote_only) {
				shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
				shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
				if (estimate.Failed()) {
					shared_state->command_error = estimate.GetErrorMessage().base();
					shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
				}
				SetCommandErrorText(estimate);
				PublishCommandResponse(sequence);
				return;
			}
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::RemoveRoadLong>::Post(
					callback, end_tile, start_tile, road_type, axis, true, false);
			});
			return;
		}
	}

	PublishCommandResponse(sequence);
}

void ClearMultiplayerFailure() noexcept
{
	multiplayer_error_latched = static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::None);
	multiplayer_password_required = false;
	multiplayer_connect_pending = false;
	multiplayer_reconnect_scheduled = false;
}

void PopulateMultiplayerStatus() noexcept
{
	if (shared_state == nullptr) return;
	auto &status = shared_state->multiplayer;
	status.error = multiplayer_error_latched;
	status.waiting_clients = _network_join_waiting;
	status.bytes_received = _network_join_bytes;
	status.bytes_total = _network_join_bytes_total;
	status.attempt_id = multiplayer_attempt_id;

	if (multiplayer_reconnect_scheduled) {
		status.error = static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::None);
		status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::Connecting);
		return;
	}
	if (multiplayer_error_latched != static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::None)) {
		status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::Failed);
		return;
	}
	if (multiplayer_password_required && _networking) {
		status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::PasswordRequired);
		return;
	}
	if (!_networking && multiplayer_connect_pending) {
		status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::Connecting);
		return;
	}
	if (!_networking) {
		status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::Disconnected);
		status.waiting_clients = 0;
		status.bytes_received = 0;
		status.bytes_total = 0;
		return;
	}
	if (_network_server || ClientNetworkGameSocketHandler::IsConnected()) {
		multiplayer_connect_pending = false;
		status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::Connected);
		return;
	}

	switch (_network_join_status) {
		case NetworkJoinStatus::Connecting:
			status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::Connecting);
			break;
		case NetworkJoinStatus::Authorizing:
			status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::Authorizing);
			break;
		case NetworkJoinStatus::Waiting:
			status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::WaitingForClients);
			break;
		case NetworkJoinStatus::Downloading:
			status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::DownloadingMap);
			break;
		case NetworkJoinStatus::Processing:
			status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::ProcessingMap);
			break;
		case NetworkJoinStatus::Registering:
			status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::RegisteringCompany);
			break;
		case NetworkJoinStatus::End:
			status.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::Connected);
			break;
	}
}

void PopulateMultiplayerLobbySnapshot() noexcept
{
	if (shared_state == nullptr) return;
	static_assert(to_underlying(ServerGameType::Local) == 0);
	static_assert(to_underlying(ServerGameType::Public) == 1);
	static_assert(to_underlying(ServerGameType::InviteOnly) == 2);
	shared_state->multiplayer_is_server = _networking && _network_server && !_network_dedicated ? 1u : 0u;
	if (shared_state->multiplayer_is_server) shared_state->multiplayer_host_state = 2;
	if (shared_state->multiplayer_host_visibility == to_underlying(ServerGameType::InviteOnly) && _network_server) {
		if (!_network_server_invite_code.empty()) {
			CopyUtf8Text(shared_state->multiplayer_host_invite_code, _network_server_invite_code);
			shared_state->multiplayer_host_code_state = 2;
		} else if (shared_state->multiplayer_host_code_state != 3) {
			shared_state->multiplayer_host_code_state = 1;
		}
	}
	shared_state->multiplayer_local_client_id = 0;
	shared_state->multiplayer_company_count = 0;
	shared_state->multiplayer_client_count = 0;
	shared_state->multiplayer_can_create_company = 0;
	std::memset(shared_state->multiplayer_companies, 0, sizeof(shared_state->multiplayer_companies));
	std::memset(shared_state->multiplayer_clients, 0, sizeof(shared_state->multiplayer_clients));
	if (_networking) {
		const NetworkClientInfo *own_client = _network_server
			? NetworkClientInfo::GetByClientID(_network_own_client_id)
			: (ClientNetworkGameSocketHandler::IsConnected() ? NetworkClientInfo::GetByClientID(_network_own_client_id) : nullptr);
		if (own_client != nullptr) shared_state->multiplayer_local_client_id = to_underlying(own_client->client_id);
		for (const Company *company : Company::Iterate()) {
			if (shared_state->multiplayer_company_count >= Ttd3dBridge::MAX_MULTIPLAYER_COMPANIES) break;
			auto &record = shared_state->multiplayer_companies[shared_state->multiplayer_company_count++];
			record.company_id = company->index.base();
			if (company->is_ai) record.flags |= Ttd3dBridge::MULTIPLAYER_COMPANY_FLAG_AI;
			if (own_client != nullptr && company->index != own_client->client_playas && !company->is_ai &&
				own_client->CanJoinCompany(company->index)) {
				record.flags |= Ttd3dBridge::MULTIPLAYER_COMPANY_FLAG_CAN_JOIN;
			}
			for (const NetworkClientInfo *client : NetworkClientInfo::Iterate()) {
				if (client->client_playas == company->index && record.client_count < UINT16_MAX) ++record.client_count;
			}
			CopyUtf8Text(record.name, StripOpenTTDControlCodes(GetString(STR_COMPANY_NAME, company->index)));
			CopyUtf8Text(record.president_name, StripOpenTTDControlCodes(GetString(STR_PRESIDENT_NAME, company->index)));
		}
		for (const NetworkClientInfo *client : NetworkClientInfo::Iterate()) {
			if (shared_state->multiplayer_client_count >= Ttd3dBridge::MAX_MULTIPLAYER_CLIENTS) break;
			auto &record = shared_state->multiplayer_clients[shared_state->multiplayer_client_count++];
			record.client_id = to_underlying(client->client_id);
			record.company_id = client->client_playas.base();
			if (client->client_id == _network_own_client_id) record.flags |= Ttd3dBridge::MULTIPLAYER_CLIENT_FLAG_LOCAL;
			if (client->client_playas == COMPANY_SPECTATOR) record.flags |= Ttd3dBridge::MULTIPLAYER_CLIENT_FLAG_SPECTATOR;
			const Company *client_company = Company::GetIfValid(client->client_playas);
			if (client_company != nullptr && client_company->is_ai) record.flags |= Ttd3dBridge::MULTIPLAYER_CLIENT_FLAG_AI;
			if (own_client != nullptr && client_company != nullptr && client_company->index != own_client->client_playas &&
				!client_company->is_ai && own_client->CanJoinCompany(client->client_playas)) {
				record.flags |= Ttd3dBridge::MULTIPLAYER_CLIENT_FLAG_CAN_JOIN;
			}
			CopyUtf8Text(record.client_name, client->client_name);
		}
		if (own_client != nullptr && own_client->client_playas == COMPANY_SPECTATOR && !NetworkMaxCompaniesReached()) {
			shared_state->multiplayer_can_create_company = 1;
		}
	}
	shared_state->multiplayer_chat_count = multiplayer_chat_count;
	if (!_networking) {
		ClearMultiplayerChatHistory();
		shared_state->multiplayer_chat_count = 0;
	}
	shared_state->multiplayer_chat_next_sequence = multiplayer_chat_next_sequence;
	std::memset(shared_state->multiplayer_chat, 0, sizeof(shared_state->multiplayer_chat));
	const uint32_t first_sequence = multiplayer_chat_next_sequence - multiplayer_chat_count;
	for (uint32_t i = 0; i < multiplayer_chat_count; ++i) {
		const uint32_t sequence = first_sequence + i;
		shared_state->multiplayer_chat[i] = multiplayer_chat_history[(sequence - 1) % Ttd3dBridge::MAX_MULTIPLAYER_CHAT_MESSAGES];
	}
}

void CopyMultiplayerServerPage(uint32_t offset, uint32_t limit) noexcept
{
	if (shared_state == nullptr) return;
	limit = std::clamp(limit, 1u, Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS);
	std::vector<const NetworkGame *> current_search_games;
	current_search_games.reserve(_network_game_list.size());
	for (const auto &game : _network_game_list) {
		if (game->ttd3d_search_generation == multiplayer_server_generation) current_search_games.push_back(game.get());
	}
	const uint32_t total = static_cast<uint32_t>(std::min<size_t>(
		current_search_games.size(), std::numeric_limits<uint32_t>::max()));
	shared_state->multiplayer_server_state = multiplayer_server_search_state;
	shared_state->multiplayer_server_source = multiplayer_server_source;
	shared_state->multiplayer_server_generation = multiplayer_server_generation;
	shared_state->multiplayer_server_total_count = total;
	shared_state->multiplayer_server_offset = offset;
	shared_state->multiplayer_server_count = 0;
	shared_state->multiplayer_servers_truncated = 0;
	std::memset(shared_state->multiplayer_servers, 0, sizeof(shared_state->multiplayer_servers));

	if (offset >= total) return;
	const uint32_t end = offset + std::min<uint32_t>(limit, total - offset);
	for (uint32_t index = offset; index < end; ++index) {
		const NetworkGame &game = *current_search_games[index];
		auto &record = shared_state->multiplayer_servers[shared_state->multiplayer_server_count++];
		record.status = to_underlying(game.status);
		if (game.refreshing) record.flags |= Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_REFRESHING;
		if (game.info.version_compatible) record.flags |= Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_VERSION_COMPATIBLE;
		if (game.info.compatible) record.flags |= Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_CONTENT_COMPATIBLE;
		if (game.info.use_password) record.flags |= Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_PASSWORD;
		if (game.info.dedicated) record.flags |= Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_DEDICATED;
		record.map_width = game.info.map_width;
		record.map_height = game.info.map_height;
		record.clients_on = game.info.clients_on;
		record.clients_max = game.info.clients_max;
		record.companies_on = game.info.companies_on;
		record.companies_max = game.info.companies_max;
		record.spectators_on = game.info.spectators_on;
		record.landscape = to_underlying(game.info.landscape);
		record.calendar_date = game.info.calendar_date.base();
		record.ticks_playing = game.info.ticks_playing;
		CopyUtf8Text(record.address, game.connection_string);
		CopyUtf8Text(record.server_name, StripOpenTTDControlCodes(game.info.server_name));
		CopyUtf8Text(record.revision, game.info.server_revision);
		record.address[sizeof(record.address) - 1] = '\0';
		record.server_name[sizeof(record.server_name) - 1] = '\0';
		record.revision[sizeof(record.revision) - 1] = '\0';
	}
	shared_state->multiplayer_servers_truncated = end < total ? 1u : 0u;
}

void MaybeRefreshMultiplayerServerListing() noexcept
{
	if (multiplayer_server_source != static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSource::Internet) ||
		(multiplayer_server_search_state != static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSearchState::Ready) &&
			multiplayer_server_search_state != static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSearchState::Failed)) ||
		multiplayer_server_next_refresh == std::chrono::steady_clock::time_point{} ||
		std::chrono::steady_clock::now() < multiplayer_server_next_refresh) return;

	multiplayer_server_search_state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSearchState::Searching);
	if (++multiplayer_server_generation == 0) ++multiplayer_server_generation;
	if (shared_state != nullptr) { shared_state->multiplayer_server_state = multiplayer_server_search_state; shared_state->multiplayer_server_generation = multiplayer_server_generation; }
	CopyMultiplayerServerPage(0, Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS);
	_network_coordinator_client.GetListing(multiplayer_server_generation);
}

void PublishTileCatenary(TileIndex index, Ttd3dBridge::TileRecord &out)
{
	const Tile tile(index);
	const TileType type = GetTileType(index);
	if (type != TileType::Railway && type != TileType::Road &&
			type != TileType::Station && type != TileType::TunnelBridge) return;

	out.rail_catenary_track_bits = GetNativeRailCatenaryTracks(index).base();
	if (out.rail_catenary_track_bits != 0 && HasStationTileRail(index) && !CanStationTileHavePylons(tile)) {
		out.catenary_flags |= Ttd3dBridge::CATENARY_NO_RAIL_MASTS;
	}

	RoadBits road{};
	RoadBits tram{};
	if (IsNormalRoadTile(tile)) {
		road = GetRoadBits(tile, RoadTramType::Road);
		tram = GetRoadBits(tile, RoadTramType::Tram);
	} else if (IsLevelCrossingTile(tile)) {
		road = tram = GetCrossingRoadBits(tile);
	} else if (IsAnyRoadStopTile(tile)) {
		const RoadStopSpec *spec = GetRoadStopSpec(index);
		if (spec != nullptr && spec->flags.Test(RoadStopSpecFlag::NoCatenary)) return;
		road = tram = IsDriveThroughStopTile(tile)
			? AxisToRoadBits(GetDriveThroughStopAxis(tile))
			: RoadBits{DiagDirToRoadBits(GetBayRoadStopDir(tile))};
	} else if (type == TileType::TunnelBridge && GetTunnelBridgeTransportType(tile) == TransportType::Road) {
		const DiagDirection direction = GetTunnelBridgeDirection(tile);
		/* Only the visible approach belongs to a tunnel head. Bridge heads
		 * retain the axis so the renderer can join the elevated span. */
		road = tram = IsTunnel(tile) ? RoadBits{DiagDirToRoadBits(ReverseDiagDir(direction))}
			: AxisToRoadBits(DiagDirToAxis(direction));
	}

	const auto catenary_edges = [index](RoadType road_type, RoadBits bits) -> uint8_t {
		return road_type != INVALID_ROADTYPE && HasRoadCatenary(road_type)
			? GetNativeRoadCatenaryEdges(index, bits).base() : 0;
	};
	if (road.Any()) out.road_catenary_bits = catenary_edges(GetRoadTypeRoad(tile), road);
	if (tram.Any()) out.tram_catenary_bits = catenary_edges(GetRoadTypeTram(tile), tram);

	/* Preserve directions independently of the helper's UI preferences.
	 * The 3D client applies its own rail and road visibility rules. */
	const bool has_wires = (out.rail_catenary_track_bits | out.road_catenary_bits | out.tram_catenary_bits) != 0;
	if (has_wires && type != TileType::TunnelBridge && IsBridgeAbove(index) &&
			GetBridgeHeight(GetNorthernBridgeEnd(index)) <= GetTileMaxZ(index) + 1) {
		out.catenary_flags |= Ttd3dBridge::CATENARY_UNDER_LOW_BRIDGE;
	}
}

bool IsWaypointLabelStationType(StationType type) noexcept
{
	return type == StationType::RailWaypoint || type == StationType::RoadWaypoint || type == StationType::Buoy;
}

void PublishRegionStation(const Station &station) noexcept
{
	const bool publish_cargo_details = !HasNativeEntity(Ttd3dBridge::EntityKind::Station, station.index.base());
	uint64_t supplied_mask = 0;
	if (publish_cargo_details) {
		Station *mutable_st = const_cast<Station *>(&station);
		for (const Industry *ind : Industry::Iterate()) {
			if (ind != station.industry && !ind->stations_near.contains(mutable_st)) continue;
			for (const auto &prod : ind->produced) {
				if (IsValidCargoType(prod.cargo) && prod.cargo < 64) {
					supplied_mask |= (uint64_t{1} << prod.cargo);
				}
			}
		}
		for (const Town *t : Town::Iterate()) {
			if (!t->stations_near.contains(mutable_st)) continue;
			for (const auto &sup : t->supplied) {
				if (IsValidCargoType(sup.cargo) && sup.cargo < 64) {
					supplied_mask |= (uint64_t{1} << sup.cargo);
				}
			}
		}
	}
	uint64_t accepted_mask = 0;
	uint64_t rated_mask = 0;
	uint64_t waiting_total = 0;
	uint64_t rating_total = 0;
	uint32_t rating_count = 0;
	for (uint8_t cargo = 0; cargo < static_cast<uint8_t>(NUM_CARGO); ++cargo) {
		const GoodsEntry &goods = station.goods[cargo];
		const uint64_t bit = uint64_t{1} << cargo;
		const bool accepted = station.always_accepted.Test(static_cast<CargoType>(cargo)) || goods.status.Test(GoodsEntry::State::Acceptance);
		const uint32_t waiting = goods.TotalCount();
		const bool has_rating = goods.HasRating();
		const bool supplied = (supplied_mask & bit) != 0;
		if (accepted) accepted_mask |= bit;
		waiting_total += waiting;
		if (has_rating) { rated_mask |= bit; rating_total += goods.rating; ++rating_count; }
		if (publish_cargo_details && (accepted || waiting != 0 || has_rating || supplied)) {
			if (shared_state->station_cargo_count < Ttd3dBridge::MAX_STATION_CARGO_RECORDS) {
				auto &cargo_out = shared_state->station_cargo[shared_state->station_cargo_count++];
				cargo_out.station_id = station.index.base();
				cargo_out.waiting = waiting;
				cargo_out.cargo_type = cargo;
				cargo_out.rating = goods.rating;
				cargo_out.flags = (accepted ? Ttd3dBridge::STATION_CARGO_FLAG_ACCEPTED : 0) |
					(has_rating ? Ttd3dBridge::STATION_CARGO_FLAG_RATED : 0) |
					(supplied ? Ttd3dBridge::STATION_CARGO_FLAG_SUPPLIED : 0);
				cargo_out.reserved = 0;
			} else {
				shared_state->station_cargo_truncated = 1;
			}
		}
	}
	AddNativeEntity(Ttd3dBridge::EntityKind::Station, station.index.base(),
		station.town != nullptr ? station.town->index.base() : 0xFFFFFFFFu,
		station.facilities.base(), static_cast<uint32_t>(std::min<uint64_t>(waiting_total, UINT32_MAX)),
		station.owner.base(), station.GetCachedName(),
		rating_count == 0 ? 0 : static_cast<uint32_t>(rating_total / rating_count), rating_count,
		accepted_mask, rated_mask, TileX(station.xy), TileY(station.xy));
}

void AppendRegionWaypoint(Ttd3dBridge::SharedState &state, const Waypoint &waypoint, StationType type) noexcept
{
	auto &out = state.entities[state.entity_count++];
	std::memset(&out, 0, sizeof(out));
	out.kind = static_cast<uint8_t>(Ttd3dBridge::EntityKind::Waypoint);
	out.id = waypoint.index.base();
	out.parent_id = waypoint.town != nullptr ? waypoint.town->index.base() : UINT32_MAX;
	out.metric_a = waypoint.facilities.base();
	out.metric_b = to_underlying(type);
	out.owner = waypoint.owner.base();
	out.tile_x = TileX(waypoint.xy);
	out.tile_y = TileY(waypoint.xy);
	CopyUtf8Text(out.name, waypoint.GetCachedName());
}

void PublishRegionWaypoints(Ttd3dBridge::SharedState &state, uint32_t tile_count) noexcept
{
	/* Keep the existing station, industry and town rows ahead of waypoint
	 * labels when the bounded region buffer fills. A waypoint can occupy
	 * several tiles, but its native StationID identifies one label. */
	std::bitset<static_cast<size_t>(UINT16_MAX) + 1> published;
	for (uint32_t i = 0; i < tile_count && state.entity_count < Ttd3dBridge::MAX_REGION_ENTITIES; ++i) {
		const auto &tile = state.tiles[i];
		if (tile.tile_type != to_underlying(TileType::Station)) continue;
		const auto type = static_cast<StationType>(tile.station_type);
		if (!IsWaypointLabelStationType(type)) continue;

		const auto id = static_cast<uint16_t>(tile.entity_id);
		if (published.test(id)) continue;
		const Waypoint *waypoint = Waypoint::GetIfValid(StationID{id});
		if (waypoint == nullptr) continue;

		published.set(id);
		AppendRegionWaypoint(state, *waypoint, type);
	}
}

void AppendRegionDepot(Ttd3dBridge::SharedState &state, const Depot &depot) noexcept
{
	const VehicleType vtype = GetDepotVehicleType(depot.xy);
	auto &out = state.entities[state.entity_count++];
	std::memset(&out, 0, sizeof(out));
	out.kind = static_cast<uint8_t>(Ttd3dBridge::EntityKind::Depot);
	out.id = depot.index.base();
	out.parent_id = depot.town != nullptr ? depot.town->index.base() : UINT32_MAX;
	out.metric_a = to_underlying(vtype);
	out.owner = GetTileOwner(depot.xy).base();
	out.tile_x = TileX(depot.xy);
	out.tile_y = TileY(depot.xy);
	out.reserved = depot.name.empty() ? 0u : Ttd3dBridge::DEPOT_ENTITY_FLAG_CUSTOM_NAME;
	CopyUtf8Text(out.name, GetString(STR_DEPOT_NAME, vtype, depot.index));
}

void PublishRegionDepots(Ttd3dBridge::SharedState &state, uint32_t tile_count) noexcept
{
	/* Publish visible rail/road/ship depots only in RegionSnapshot, after
	 * stations, industries, towns and waypoints, so NativeEntityDirectory stays
	 * unchanged and bounded region buffers keep existing kinds first. */
	std::bitset<static_cast<size_t>(UINT16_MAX) + 1> published;
	for (uint32_t i = 0; i < tile_count && state.entity_count < Ttd3dBridge::MAX_REGION_ENTITIES; ++i) {
		const auto &tile = state.tiles[i];
		const bool is_depot_tile =
			(tile.feature_flags & (0x08u | 0x10u)) != 0 ||
			(tile.tile_type == to_underlying(TileType::Water) &&
				(tile.reserved & 0x07u) == to_underlying(WaterTileType::Depot));
		if (!is_depot_tile) continue;

		const auto id = static_cast<uint16_t>(tile.entity_id);
		if (published.test(id)) continue;
		const Depot *depot = Depot::GetIfValid(DepotID{id});
		if (depot == nullptr || !IsDepotTile(depot->xy)) continue;

		published.set(id);
		AppendRegionDepot(state, *depot);
	}
}

void PublishRegionAnchorLabels(int32_t x, int32_t y, uint32_t width, uint32_t height) noexcept
{
	if (shared_state->entity_count >= Ttd3dBridge::MAX_REGION_ENTITIES || _game_mode == GameMode::Menu) return;

	std::bitset<static_cast<size_t>(UINT16_MAX) + 1> published;
	for (uint32_t i = 0; i < shared_state->entity_count; ++i) {
		const auto &row = shared_state->entities[i];
		if (row.kind == to_underlying(Ttd3dBridge::EntityKind::Station) ||
			row.kind == to_underlying(Ttd3dBridge::EntityKind::Waypoint)) published.set(row.id);
	}

	const int32_t max_x = x + static_cast<int32_t>(width) - 1;
	const int32_t max_y = y + static_cast<int32_t>(height) - 1;
	const int32_t x_min_world = x * TILE_SIZE;
	const int32_t y_min_world = y * TILE_SIZE;
	const int32_t x_max_world = max_x * TILE_SIZE;
	const int32_t y_max_world = max_y * TILE_SIZE;
	/* The viewport index stores projected label origins. Bound the entire
	 * tile rectangle across terrain heights and include the classic 48-pixel
	 * maximum sign lift. The final anchor test removes projection overreach. */
	const Point left = RemapCoords(x_max_world, y_min_world, 0);
	const Point right = RemapCoords(x_min_world, y_max_world, 0);
	const Point top = RemapCoords(x_min_world, y_min_world, (MAX_TILE_HEIGHT + 2) * TILE_HEIGHT);
	const Point bottom = RemapCoords(x_max_world, y_max_world, 0);
	_viewport_sign_kdtree.FindContained(left.x, top.y - 48 * ZOOM_BASE, right.x + 1, bottom.y + 1,
		[&](const ViewportSignKdtreeItem &item) {
			if (shared_state->entity_count >= Ttd3dBridge::MAX_REGION_ENTITIES ||
				(item.type != ViewportSignKdtreeItem::VKI_STATION && item.type != ViewportSignKdtreeItem::VKI_WAYPOINT)) return;

			const StationID id = std::get<StationID>(item.id);
			if (published.test(id.base())) return;
			const BaseStation *station = BaseStation::GetIfValid(id);
			if (station == nullptr || !IsValidTile(station->xy)) return;
			const int32_t anchor_x = TileX(station->xy);
			const int32_t anchor_y = TileY(station->xy);
			if (anchor_x < x || anchor_x > max_x || anchor_y < y || anchor_y > max_y) return;

			published.set(id.base());
			if (Station::IsExpected(station)) {
				PublishRegionStation(*Station::From(station));
			} else {
				const auto &waypoint = *Waypoint::From(station);
				AppendRegionWaypoint(*shared_state, waypoint, GetNativeWaypointType(waypoint));
			}
		});
}

void PublishRegion(int32_t sequence, bool fleet_only = false) noexcept
{
	speed_text_cache.clear();
	CopyNativeSignPresentation();
	shared_state->industry_type_count = 0;
	shared_state->industry_types_truncated = 0;
	shared_state->group_count = 0;
	shared_state->groups_truncated = 0;
	shared_state->autoreplace_rule_count = 0;
	shared_state->autoreplace_rules_truncated = 0;
	shared_state->native_game_mode = static_cast<uint32_t>(_game_mode) | (_networking ? Ttd3dBridge::NATIVE_NETWORKING_FLAG : 0u);
	PopulateMultiplayerStatus();
	shared_state->native_vehicle_breakdowns = to_underlying(_settings_game.difficulty.vehicle_breakdowns);
	shared_state->native_economy_inflation = _settings_game.economy.inflation ? 1 : 0;
	shared_state->native_difficulty_disasters = _settings_game.difficulty.disasters ? 1 : 0;
	CopyNativeGameOptions();
	CopyNativeStringGameOptions();
	CopyNativeObjectSpecs();
	CopyNativeSubsidies();
	shared_state->native_paused = _pause_mode.Test(PauseMode::Normal) ? 1u : 0u;
	shared_state->native_game_speed = _game_speed;
	shared_state->native_timetable_mode = static_cast<uint8_t>(_settings_client.gui.timetable_mode);
	CopyNativeCreationSettings();
	CopyNativeNews();
	const auto date = TimerGameCalendar::ConvertDateToYMD(TimerGameCalendar::date);
	shared_state->calendar_year = date.year.base();
	shared_state->calendar_month = static_cast<uint8_t>(date.month);
	shared_state->calendar_day = static_cast<uint8_t>(date.day);
	shared_state->local_company = _local_company.base();
	shared_state->company_valid = Company::IsValidID(_local_company) ? 1 : 0;
	shared_state->company_money = 0;
	shared_state->company_loan = 0;
	std::memset(shared_state->native_company_name, 0, sizeof(shared_state->native_company_name));
	std::memset(shared_state->native_president_name, 0, sizeof(shared_state->native_president_name));
	shared_state->finance_year_count = 0;
	std::memset(shared_state->finance_years, 0, sizeof(shared_state->finance_years));
	if (shared_state->company_valid != 0) {
		const Company *company = Company::Get(_local_company);
		CopyUtf8Text(shared_state->native_company_name, StripOpenTTDControlCodes(GetString(STR_COMPANY_NAME, company->index)));
		CopyUtf8Text(shared_state->native_president_name, StripOpenTTDControlCodes(GetString(STR_PRESIDENT_NAME, company->index)));
		shared_state->company_money = company->money;
		shared_state->company_loan = company->current_loan;
		shared_state->finance_year_count = Ttd3dBridge::FINANCE_YEAR_COUNT;
		for (uint32_t year_index = 0; year_index < Ttd3dBridge::FINANCE_YEAR_COUNT; ++year_index) {
			auto &record = shared_state->finance_years[year_index];
			record.economy_year = static_cast<int32_t>(TimerGameEconomy::year.base()) - static_cast<int32_t>(year_index);
			for (uint32_t category = 0; category < Ttd3dBridge::FINANCE_CATEGORY_COUNT; ++category) {
				record.category_amounts[category] = company->yearly_expenses[year_index][static_cast<ExpensesType>(category)];
			}
		}
	}
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t width = shared_state->request_width;
	const uint32_t height = shared_state->request_height;

	if (Map::SizeX() == 0 || Map::SizeY() == 0 || Map::Size() == 0) {
		shared_state->map_width = 0;
		shared_state->map_height = 0;
		PublishUnavailable(Ttd3dBridge::Status::MapUnavailable, sequence);
		return;
	}

	shared_state->map_width = Map::SizeX();
	shared_state->map_height = Map::SizeY();
	if (!fleet_only && (x < 0 || y < 0 || width == 0 || height == 0 ||
		width > Ttd3dBridge::MAX_REGION_SIDE || height > Ttd3dBridge::MAX_REGION_SIDE ||
		static_cast<uint64_t>(width) * height > Ttd3dBridge::MAX_REGION_TILES ||
		static_cast<uint64_t>(x) + width > Map::SizeX() ||
		static_cast<uint64_t>(y) + height > Map::SizeY())) {
		PublishUnavailable(Ttd3dBridge::Status::InvalidRequest, sequence);
		return;
	}
	const Town *catchment_town = nullptr;
	if ((shared_state->request_argument & Ttd3dBridge::REQUEST_FLAG_TOWN_CATCHMENT) != 0 && _game_mode != GameMode::Menu) {
		catchment_town = Town::GetIfValid(TownID{static_cast<uint16_t>(shared_state->request_argument & 0xFFFFu)});
	}

	uint32_t tile_count = 0;
	bool has_waypoint_tiles = false;
	bool has_depot_tiles = false;
	shared_state->entity_count = 0;
	shared_state->station_cargo_count = 0;
	shared_state->station_cargo_truncated = 0;
	shared_state->vehicle_detail_count = 0;
	shared_state->vehicle_details_truncated = 0;
	shared_state->vehicle_order_count = 0;
	shared_state->vehicle_orders_truncated = 0;
	shared_state->engine_count = 0;
	shared_state->engines_truncated = 0;
	shared_state->cargo_count = 0;
	shared_state->airport_count = 0;
	shared_state->airports_truncated = 0;
	shared_state->rail_type_count = 0;
	shared_state->rail_types_truncated = 0;
	shared_state->road_type_count = 0;
	shared_state->road_types_truncated = 0;
	std::memset(shared_state->entities, 0, sizeof(shared_state->entities));
	if (!fleet_only) {
	for (uint32_t dy = 0; dy < height; ++dy) {
		for (uint32_t dx = 0; dx < width; ++dx) {
			const TileIndex tile_index = TileXY(static_cast<uint32_t>(x) + dx, static_cast<uint32_t>(y) + dy);
			Tile tile(tile_index);
			Ttd3dBridge::TileRecord &out = shared_state->tiles[tile_count++];
			std::memset(&out, 0, sizeof(out));
			PublishTileCatenary(tile_index, out);
			out.x = static_cast<uint16_t>(x + static_cast<int32_t>(dx));
			out.y = static_cast<uint16_t>(y + static_cast<int32_t>(dy));
			const TileType tile_type = GetTileType(tile_index);
			out.tile_type = static_cast<uint8_t>(tile_type);
			out.slope = tile_type == TileType::Void ? 0 : static_cast<uint8_t>(GetTileSlope(tile_index));
			const uint32_t tile_x = static_cast<uint32_t>(out.x);
			const uint32_t tile_y = static_cast<uint32_t>(out.y);
			const uint32_t west_x = std::min(tile_x + 1, Map::MaxX());
			const uint32_t south_y = std::min(tile_y + 1, Map::MaxY());
			out.corner_north_height = static_cast<uint8_t>(TileHeight(TileXY(tile_x, tile_y)));
			out.corner_east_height = static_cast<uint8_t>(TileHeight(TileXY(tile_x, south_y)));
			out.corner_south_height = static_cast<uint8_t>(TileHeight(TileXY(west_x, south_y)));
			out.corner_west_height = static_cast<uint8_t>(TileHeight(TileXY(west_x, tile_y)));
			out.owner = tile_type != TileType::Void && tile_type != TileType::House && tile_type != TileType::Industry
				? GetTileOwner(tile_index).base()
				: INVALID_OWNER.base();
			out.rail_track_bits = 0;
			out.rail_type = 0xFF;
			out.road_bits = 0;
			out.road_type = INVALID_ROADTYPE;
			out.station_type = 0xFF;
			out.raw_type = tile.type();
			out.feature_flags = 0;
			out.reserved = 0;
			if (tile_type == TileType::Water) {
				out.reserved = static_cast<uint8_t>(GetWaterTileType(tile));
				if (IsLock(tile)) {
					out.reserved |= static_cast<uint8_t>(to_underlying(GetLockPart(tile)) << 3);
					out.reserved |= static_cast<uint8_t>(to_underlying(GetLockDirection(tile)) << 5);
				} else {
					out.reserved |= static_cast<uint8_t>(to_underlying(GetWaterClass(tile)) << 3);
				}
			}
			out.signal_trackdirs = 0;
			out.signal_green_trackdirs = 0;
			out.signal_semaphore_trackdirs = 0;
			out.signal_reserved = 0;
			out.signal_type_by_trackdir = 0;
			out.entity_id = 0xFFFFFFFFu;
			out.parent_id = 0xFFFFFFFFu;
			if (tile_type == TileType::Clear) {
				const uint8_t clear_ground = static_cast<uint8_t>(GetClearGround(tile));
				const uint8_t clear_density = static_cast<uint8_t>(GetClearDensity(tile));
				out.reserved = static_cast<uint8_t>(clear_ground | (clear_density << Ttd3dBridge::CLEAR_DENSITY_SHIFT));
				if (GetClearGround(tile) == ClearGround::Fields) {
					/* Clear tile kind data: entity_id=field stage; parent_id=[farm ID:20][NE/SE/SW/NW fences:3 each]. */
					out.entity_id = GetFieldType(tile);
					uint32_t fences = 0;
					for (uint8_t dir = 0; dir < static_cast<uint8_t>(DiagDirection::End); ++dir) {
						fences |= (GetFence(tile, static_cast<DiagDirection>(dir)) & 0x07u) << (dir * 3);
					}
					out.parent_id = (GetIndustryIndexOfField(tile).base() << 12) | fences;
				}
				if (IsSnowTile(tile)) out.feature_flags |= Ttd3dBridge::SurfaceSnow;
			}
			if (tile_type != TileType::Water && tile_type != TileType::Void) {
				if (_settings_game.game_creation.landscape == LandscapeType::Tropic) {
					const TropicZone zone = GetTropicZone(tile_index);
					if (zone == TropicZone::Desert) out.feature_flags |= Ttd3dBridge::SurfaceDesert;
					else if (zone == TropicZone::Rainforest) out.feature_flags |= Ttd3dBridge::SurfaceRainforest;
				} else if (_settings_game.game_creation.landscape == LandscapeType::Arctic) {
					if (Ttd3dBridge::IsTileAboveSnowLine(out.corner_north_height, out.corner_east_height,
							out.corner_south_height, out.corner_west_height, GetSnowLine())) {
						out.feature_flags |= Ttd3dBridge::SurfaceSnow;
					}
				}
			}

			if (IsPlainRailTile(tile)) {
				out.rail_track_bits = GetTrackBits(tile).base();
				out.rail_type = static_cast<uint8_t>(GetRailType(tile));
				if (HasSignals(tile)) {
					out.feature_flags |= 0x01;
					for (uint8_t trackdir = 0; trackdir < static_cast<uint8_t>(Trackdir::End); ++trackdir) {
						if (trackdir == 6 || trackdir == 7 || trackdir == 14 || trackdir == 15) continue;
						const Trackdir td = static_cast<Trackdir>(trackdir);
						if (!HasSignalOnTrackdir(tile, td)) continue;
						const uint16_t bit = static_cast<uint16_t>(1u << trackdir);
						out.signal_trackdirs |= bit;
						if (GetSignalStateByTrackdir(tile, td) == SignalState::Green) out.signal_green_trackdirs |= bit;
						out.signal_type_by_trackdir |= static_cast<uint64_t>(to_underlying(GetSignalType(tile, TrackdirToTrack(td)))) << (to_underlying(td) * 3);
						if (GetSignalVariant(tile, TrackdirToTrack(td)) == SignalVariant::Semaphore) out.signal_semaphore_trackdirs |= bit;
					}
				}
			} else if (IsLevelCrossingTile(tile)) {
				out.rail_track_bits = static_cast<uint8_t>(1u << static_cast<uint8_t>(GetCrossingRailTrack(tile)));
				out.rail_type = static_cast<uint8_t>(GetRailType(tile));
				out.road_bits = GetCrossingRoadBits(tile).base();
				out.road_type = GetRoadTypeRoad(tile);
				out.feature_flags |= 0x04;
			} else if (IsNormalRoadTile(tile)) {
				out.road_bits = GetAllRoadBits(tile).base();
				out.road_type = GetRoadTypeRoad(tile);
				if (GetRoadTypeTram(tile) != INVALID_ROADTYPE) {
					out.feature_flags |= 0x02;
					out.reserved = GetRoadTypeTram(tile);
					out.signal_reserved = GetRoadBits(tile, RoadTramType::Tram).base();
				}
			}
			if (tile_type == TileType::Road && !IsRoadDepot(tile)) {
				const TownID town_id = GetTownIndex(tile);
				if (Town::IsValidID(town_id)) {
					out.parent_id = Ttd3dBridge::ROAD_PARENT_HAS_TOWN_FLAG |
						(HasTownOwnedRoad(tile) ? Ttd3dBridge::ROAD_PARENT_TOWN_OWNED_FLAG : 0u) |
						town_id.base();
				}
			}
			if (IsRailDepotTile(tile)) {
				out.feature_flags |= 0x08;
				out.reserved = static_cast<uint8_t>(GetRailDepotDirection(tile));
				out.entity_id = GetDepotIndex(tile).base();
				has_depot_tiles = true;
			}
			if (IsRoadDepotTile(tile)) {
				out.feature_flags |= 0x10;
				out.reserved = static_cast<uint8_t>(GetRoadDepotDirection(tile));
				out.entity_id = GetDepotIndex(tile).base();
				has_depot_tiles = true;
			}
			if (IsShipDepotTile(tile)) {
				out.reserved |= static_cast<uint8_t>(to_underlying(GetShipDepotAxis(tile)) << 5);
				out.entity_id = GetDepotIndex(tile).base();
				has_depot_tiles = true;
			}
			if (tile_type == TileType::TunnelBridge) {
				/* Tile-specific metadata: low 2 bits direction, next 2 transport,
				 * bit 4 tunnel (otherwise bridge), bit 5 snow/desert entrance. */
				out.reserved = static_cast<uint8_t>(to_underlying(GetTunnelBridgeDirection(tile)) |
					(to_underlying(GetTunnelBridgeTransportType(tile)) << 2) |
					(IsTunnel(tile) ? 0x10 : 0) | (HasTunnelBridgeSnowOrDesert(tile) ? 0x20 : 0));
				out.entity_id = GetOtherTunnelBridgeEnd(tile).base();
				if (!IsTunnel(tile)) out.parent_id = GetBridgeType(tile);
			}

			if (tile_type == TileType::Station) {
				const StationType station_type = GetStationType(tile);
				out.station_type = static_cast<uint8_t>(station_type);
				has_waypoint_tiles |= IsWaypointLabelStationType(station_type);
				if (HasStationRail(tile)) {
					out.rail_track_bits = static_cast<uint8_t>(1u << to_underlying(GetRailStationAxis(tile)));
					out.rail_type = static_cast<uint8_t>(GetRailType(tile));
				}
				if (IsAnyRoadStopTile(tile)) {
					const bool drive_through = IsDriveThroughStopTile(tile);
					const Axis axis = drive_through ? GetDriveThroughStopAxis(tile) : Axis::X;
					const DiagDirection direction = drive_through
						? (axis == Axis::X ? DiagDirection::SW : DiagDirection::SE)
						: GetBayRoadStopDir(tile);
					out.reserved = static_cast<uint8_t>(to_underlying(direction) |
						(drive_through ? Ttd3dBridge::ROAD_STOP_DRIVE_THROUGH : 0));
					const RoadBits edges = drive_through ? AxisToRoadBits(axis) : RoadBits{DiagDirToRoadBits(direction)};
					const RoadType road = GetRoadTypeRoad(tile);
					const RoadType tram = GetRoadTypeTram(tile);
					out.road_type = static_cast<uint8_t>(road);
					if (road != INVALID_ROADTYPE || tram != INVALID_ROADTYPE) out.road_bits = edges.base();
					if (tram != INVALID_ROADTYPE) {
						out.feature_flags |= 0x02;
						out.signal_reserved = edges.base();
					}
				}
				if (GetStationType(tile) == StationType::Dock && IsDock(tile) &&
					GetStationGfx(tile) < GFX_DOCK_BASE_WATER_PART)
					out.reserved = static_cast<uint8_t>(GetDockDirection(tile));
				out.entity_id = GetStationIndex(tile).base();
				/* Stations and waypoints share the BaseStation pool. Get() only casts
				 * that pool entry; it is unsafe for waypoint IDs because Waypoint and
				 * Station have different layouts. The separate waypoint pass
				 * uses the native IDs; cargo belongs only to validated stations. */
				if (const Station *station = Station::GetIfValid(GetStationIndex(tile_index)); station != nullptr) {
					if (GetStationType(tile) == StationType::Airport) {
						out.raw_type = station->airport.type;
						out.reserved = static_cast<uint8_t>(station->airport.rotation);
					}
					PublishRegionStation(*station);
				}
			} else if (tile_type == TileType::Industry) {
				out.entity_id = GetIndustryIndex(tile).base();
				if (const Industry *industry = Industry::Get(GetIndustryIndex(tile)); industry != nullptr) {
					out.reserved = industry->type;
					uint32_t rate = 0, waiting = 0, metric_c = 0, metric_d = 0;
					uint16_t ind_flags = 0;
					uint64_t accepted_mask = 0, produced_mask = 0;
					FillIndustryEntityMetrics(industry, rate, waiting, metric_c, metric_d, ind_flags, accepted_mask, produced_mask);
					AddNativeEntity(Ttd3dBridge::EntityKind::Industry, industry->index.base(),
						industry->town != nullptr ? industry->town->index.base() : 0xFFFFFFFFu,
						rate, waiting, industry->owner.base(), industry->GetCachedName(), metric_c, metric_d,
						accepted_mask, produced_mask, TileX(industry->location.tile), TileY(industry->location.tile), ind_flags);
				}
			} else if (tile_type == TileType::House) {
				HouseID house_id = GetHouseType(tile);
				const TileIndexDiff north_part = GetHouseNorthPart(house_id);
				out.entity_id = GetHouseType(tile);
				out.reserved = GetHouseBuildingStage(tile) & Ttd3dBridge::HOUSE_STAGE_MASK;
				if (north_part == TileDiffXY(0, 0)) {
					out.reserved |= Ttd3dBridge::HOUSE_NORTH_TILE;
					const HouseSpec *spec = HouseSpec::Get(house_id);
					uint8_t footprint = 0;
					if (spec->building_flags.Test(BuildingFlag::Size2x2)) footprint = 3;
					else if (spec->building_flags.Test(BuildingFlag::Size2x1)) footprint = 1;
					else if (spec->building_flags.Test(BuildingFlag::Size1x2)) footprint = 2;
					out.reserved |= static_cast<uint8_t>(footprint << Ttd3dBridge::HOUSE_FOOTPRINT_SHIFT);
					if (spec->building_flags.Test(BuildingFlag::IsStadium)) out.reserved |= Ttd3dBridge::HOUSE_STADIUM;
					if (spec->building_flags.Test(BuildingFlag::IsChurch)) out.reserved |= Ttd3dBridge::HOUSE_CHURCH;
				}
				const Town *town = Town::GetByTile(tile_index);
				if (town != nullptr) {
					out.parent_id = town->index.base();
					uint32_t metric_c = 0, metric_d = 0;
					uint16_t town_flags = 0;
					FillTownEntityMetrics(town, metric_c, metric_d, town_flags);
					AddNativeEntity(Ttd3dBridge::EntityKind::Town, town->index.base(), 0xFFFFFFFFu,
						town->cache.population, town->cache.num_houses, INVALID_OWNER.base(), town->GetCachedName(),
						metric_c, metric_d, 0, 0, TileX(town->xy), TileY(town->xy), town_flags);
				}
			} else if (tile_type == TileType::Trees) {
				// Preserve the native tree identity and growth state for the 3D fallback renderer.
				out.entity_id = static_cast<uint32_t>(GetTreeType(tile));
				out.parent_id = static_cast<uint32_t>(GetTreeGrowth(tile)) |
					(static_cast<uint32_t>(GetTreeCount(tile) - 1) << 3) |
					(static_cast<uint32_t>(GetTreeGround(tile)) << 5) |
					(static_cast<uint32_t>(GetTreeDensity(tile)) << 8);
			} else if (tile_type == TileType::Object) {
				out.raw_type = static_cast<uint8_t>(GetObjectType(tile));
				if (const Object *object = Object::GetByTile(tile_index); object != nullptr) {
					out.parent_id = object->location.tile.base();
					out.reserved = object->view;
				}
			}
			if (catchment_town != nullptr) {
				if (tile_type == TileType::House && GetTownIndex(tile) == catchment_town->index) {
					const bool served = std::ranges::any_of(catchment_town->stations_near, [tile_index](const Station *station) {
						return station->owner == _local_company && station->TileIsInCatchment(tile_index);
					});
					out.town_catchment = static_cast<uint8_t>(served
						? Ttd3dBridge::TownCatchmentHighlight::ServedHouse
						: Ttd3dBridge::TownCatchmentHighlight::UnservedHouse);
				} else if (tile_type == TileType::Station) {
					const StationID station_id = GetStationIndex(tile_index);
					const bool nearby_owned_station = std::ranges::any_of(catchment_town->stations_near, [station_id](const Station *station) {
						return station->index == station_id && station->owner == _local_company;
					});
					if (nearby_owned_station) out.town_catchment = static_cast<uint8_t>(Ttd3dBridge::TownCatchmentHighlight::OwnedStation);
				}
			}
			/* The upper signal_reserved byte is available on every tile and keeps
			 * the TileRecord ABI fixed. Publish OpenTTD PBS track occupancy so the
			 * 3D client can render the actual reserved path, including platforms,
			 * depots, crossings and railway tunnel/bridge tiles. */
			out.signal_reserved |= static_cast<uint16_t>(GetReservedTrackbits(tile_index).base() & 0x3Fu) << 8;
		}
	}
	}

	if (has_waypoint_tiles) PublishRegionWaypoints(*shared_state, tile_count);
	if (!fleet_only) PublishRegionAnchorLabels(x, y, width, height);
	if (has_depot_tiles) PublishRegionDepots(*shared_state, tile_count);

	uint32_t vehicle_count = 0;
	bool vehicles_truncated = false;
	const int32_t max_x = x + static_cast<int32_t>(width);
	const int32_t max_y = y + static_cast<int32_t>(height);
	for (Vehicle *vehicle : Vehicle::Iterate()) {
		if (vehicle->type == VehicleType::Aircraft && !vehicle->IsPrimaryVehicle()) continue;
		const int32_t tile_x = vehicle->x_pos / static_cast<int32_t>(TILE_SIZE);
		const int32_t tile_y = vehicle->y_pos / static_cast<int32_t>(TILE_SIZE);
		if (!fleet_only && (tile_x < x || tile_x >= max_x || tile_y < y || tile_y >= max_y)) continue;
		if (vehicle_count >= Ttd3dBridge::MAX_VEHICLES) {
			vehicles_truncated = true;
			break;
		}

		CopyVehicleRecord(*vehicle, shared_state->vehicles[vehicle_count++]);
		if (vehicle->IsPrimaryVehicle()) {
			if (shared_state->vehicle_detail_count < Ttd3dBridge::MAX_VEHICLE_DETAILS) {
				auto &detail = shared_state->vehicle_details[shared_state->vehicle_detail_count++];
				std::memset(&detail, 0, sizeof(detail));
				detail.id = vehicle->index.base();
				const size_t vehicle_name_length = std::min(vehicle->name.size(), sizeof(detail.name) - 1);
				std::memcpy(detail.name, vehicle->name.data(), vehicle_name_length);
				detail.profit_this_year = vehicle->GetDisplayProfitThisYear();
				detail.profit_last_year = vehicle->GetDisplayProfitLastYear();
				detail.reliability = vehicle->reliability;
				detail.order_count = vehicle->GetNumOrders();
				detail.manual_order_count = vehicle->GetNumManualOrders();
				detail.timetable_start_year = -1;
				if (vehicle->orders != nullptr && (vehicle->timetable_start != TimerGameTick::TickCounter{} ||
					vehicle->vehicle_flags.Test(VehicleFlag::TimetableStarted))) {
					TimerGameTick::Ticks tick_offset = vehicle->timetable_start - TimerGameTick::counter;
					tick_offset += TimerGameEconomy::date_fract;
					const auto start_date = TimerGameEconomy::ConvertDateToYMD(
						TimerGameEconomy::date + (tick_offset / Ticks::DAY_TICKS));
					detail.timetable_start_year = start_date.year.base();
					detail.timetable_start_month = start_date.month;
					detail.timetable_start_day = start_date.day;
				}
				detail.lateness_counter = vehicle->lateness_counter;
				detail.unit_number = vehicle->unitnumber;
				detail.age_days = vehicle->age.base();
				const int64_t remaining_lifetime = static_cast<int64_t>(vehicle->max_age.base()) -
					static_cast<int64_t>(vehicle->age.base());
				detail.time_to_live_days = static_cast<uint32_t>(std::clamp<int64_t>(remaining_lifetime, 0, UINT32_MAX));
				detail.max_speed = vehicle->vcache.cached_max_speed;
				CopyUtf8Text(detail.display_max_speed_text, NativeSpeedText(vehicle->GetDisplayMaxSpeed(), vehicle->type));
				if (vehicle->IsGroundVehicle()) {
					const auto *cache = vehicle->GetGroundVehicleCache();
					detail.total_length = static_cast<uint16_t>(std::min<uint32_t>(cache->cached_total_length, UINT16_MAX));
				}
				for (Vehicle *part = vehicle; part != nullptr && part->type == vehicle->type; part = part->GetNextVehicle()) {
					detail.total_value += part->value;
					const CargoType cargo = part->cargo_type;
					if (cargo < NUM_CARGO) detail.cargo_capacity_by_type[static_cast<uint8_t>(cargo)] += part->cargo_cap;
				}
				CopyUtf8Text(detail.display_name, GetString(STR_VEHICLE_NAME, vehicle->index));
				detail.current_order_type = static_cast<uint8_t>(vehicle->current_order.GetType());
				detail.current_order_index = vehicle->cur_real_order_index;
				if (vehicle->type == VehicleType::Train) {
					for (Vehicle *part = vehicle; part != nullptr && part->type == VehicleType::Train; part = part->GetNextVehicle()) {
						detail.refit_mask |= Engine::Get(part->engine_type)->info.refit_mask.base();
					}
				} else {
					detail.refit_mask = Engine::Get(vehicle->engine_type)->info.refit_mask.base();
				}
				detail.order_destination = vehicle->current_order.IsGotoOrder()
					? vehicle->current_order.GetDestination().base() : UINT16_MAX;
				if (vehicle->current_order.IsType(OT_GOTO_DEPOT)) {
					detail.reserved = static_cast<uint8_t>(vehicle->current_order.GetDepotOrderType().base() & 0x07) |
						static_cast<uint8_t>((vehicle->current_order.GetDepotActionType().base() & 0x07) << 3);
				}
				if (vehicle->vehstatus.Test(VehState::Stopped)) detail.state_flags |= 0x01;
				if (vehicle->vehstatus.Test(VehState::Hidden)) detail.state_flags |= 0x02;
				if (vehicle->vehstatus.Test(VehState::Crashed)) detail.state_flags |= 0x04;
				if (vehicle->vehstatus.Test(VehState::AircraftBroken)) detail.state_flags |= 0x08;
				if (vehicle->IsStoppedInDepot()) detail.state_flags |= 0x10;
				if (vehicle->IsOrderListShared()) detail.state_flags |= 0x20;
				if (vehicle->vehicle_flags.Test(VehicleFlag::AutofillTimetable)) detail.state_flags |= 0x40;
				if (vehicle->vehicle_flags.Test(VehicleFlag::TimetableStarted)) detail.state_flags |= 0x80;
				const auto orders = vehicle->Orders();
				for (uint32_t order_index = 0; order_index < orders.size(); ++order_index) {
					if (shared_state->vehicle_order_count >= Ttd3dBridge::MAX_VEHICLE_ORDERS) {
						shared_state->vehicle_orders_truncated = 1;
						break;
					}
					const Order &order = orders[order_index];
					auto &order_out = shared_state->vehicle_orders[shared_state->vehicle_order_count++];
					std::memset(&order_out, 0, sizeof(order_out));
					order_out.vehicle_id = vehicle->index.base();
					order_out.destination = order.IsGotoOrder() ? order.GetDestination().base() : UINT16_MAX;
					order_out.max_speed = order.GetMaxSpeed();
					order_out.wait_time = order.GetTimetabledWait();
					order_out.travel_time = order.GetTimetabledTravel();
					order_out.order_index = static_cast<uint8_t>(order_index);
					order_out.order_type = static_cast<uint8_t>(order.GetType());
					order_out.load_type = static_cast<uint8_t>(order.GetLoadType());
					order_out.unload_type = static_cast<uint8_t>(order.GetUnloadType());
					order_out.non_stop_flags = order.GetNonStopType().base();
					order_out.stop_location = static_cast<uint8_t>(order.GetStopLocation());
					if (order.IsWaitTimetabled()) order_out.flags |= 0x01;
					if (order.IsTravelTimetabled()) order_out.flags |= 0x02;
					if (order.IsRefit()) order_out.flags |= 0x04;
					if (order.IsAutoRefit()) order_out.flags |= 0x08;
					order_out.refit_cargo = static_cast<uint8_t>(order.GetRefitCargo());
					if (order.IsType(OT_CONDITIONAL)) {
						order_out.condition_variable = static_cast<uint8_t>(order.GetConditionVariable());
						order_out.condition_comparator = static_cast<uint8_t>(order.GetConditionComparator());
						order_out.condition_value = order.GetConditionValue();
						order_out.condition_skip_to_order = order.GetConditionSkipToOrder();
					}
					if (order.IsType(OT_GOTO_DEPOT)) {
						order_out.depot_order_type = order.GetDepotOrderType().base();
						order_out.depot_action_type = order.GetDepotActionType().base();
					}
				}
			} else {
				shared_state->vehicle_details_truncated = 1;
			}
		}
	}
		for (const CargoSpec *cargo : CargoSpec::Iterate()) {
			if (shared_state->cargo_count >= Ttd3dBridge::MAX_CARGO_RECORDS) break;
			auto &out = shared_state->cargos[shared_state->cargo_count++];
			std::memset(&out, 0, sizeof(out));
			out.cargo_type = static_cast<uint8_t>(cargo->Index());
			const uint16_t cargo_classes = cargo->classes.base();
			out.reserved[0] = static_cast<uint8_t>(cargo_classes & 0xFF);
			out.reserved[1] = static_cast<uint8_t>(cargo_classes >> 8);
			const std::string name = GetString(cargo->name);
			const size_t length = std::min(name.size(), static_cast<size_t>(Ttd3dBridge::MAX_CARGO_NAME_BYTES - 1));
			std::memcpy(out.name, name.data(), length);
		}
		for (uint32_t airport_type = 0; airport_type < NUM_AIRPORTS; ++airport_type) {
			const AirportSpec *airport = AirportSpec::Get(static_cast<uint8_t>(airport_type));
			if (airport == nullptr || !airport->enabled) continue;
			if (shared_state->airport_count >= Ttd3dBridge::MAX_AIRPORT_RECORDS) {
				shared_state->airports_truncated = 1;
				break;
			}
			auto &out = shared_state->airports[shared_state->airport_count++];
			std::memset(&out, 0, sizeof(out));
			out.type = static_cast<uint8_t>(airport_type);
			out.layout_count = static_cast<uint8_t>(std::min<size_t>(airport->layouts.size(), UINT8_MAX));
			out.size_x = airport->size_x;
			out.size_y = airport->size_y;
			out.flags = 0x01 | (airport->IsAvailable() ? 0x02 : 0x00);
			const std::string name = GetString(airport->name);
			const size_t length = std::min(name.size(), static_cast<size_t>(Ttd3dBridge::MAX_AIRPORT_NAME_BYTES - 1));
			std::memcpy(out.name, name.data(), length);
		}
		const RailTypes available_rail_types = Company::IsValidID(_local_company)
			? GetCompanyRailTypes(_local_company) : GetRailTypes(true);
		for (const RailType rail_type : _sorted_railtypes) {
			if (rail_type >= RAILTYPE_END || GetRailTypeInfo(rail_type)->label.Empty()) continue;
			if (shared_state->rail_type_count >= Ttd3dBridge::MAX_RAIL_TYPE_RECORDS) {
				shared_state->rail_types_truncated = 1;
				break;
			}
			auto &out = shared_state->rail_types[shared_state->rail_type_count++];
			std::memset(&out, 0, sizeof(out));
			out.type = rail_type;
			out.flags = 0x01 | (available_rail_types.Test(rail_type) ? 0x02 : 0x00);
			const std::string name = GetString(GetRailTypeInfo(rail_type)->strings.name);
			const size_t length = std::min(name.size(), static_cast<size_t>(Ttd3dBridge::MAX_RAIL_TYPE_NAME_BYTES - 1));
			std::memcpy(out.name, name.data(), length);
		}
		const RoadTypes available_road_types = Company::IsValidID(_local_company)
			? GetCompanyRoadTypes(_local_company) : GetRoadTypes(true);
		for (const RoadType road_type : _sorted_roadtypes) {
			if (road_type >= ROADTYPE_END || GetRoadTypeInfo(road_type)->label.Empty()) continue;
			if (shared_state->road_type_count >= Ttd3dBridge::MAX_ROAD_TYPE_RECORDS) {
				shared_state->road_types_truncated = 1;
				break;
			}
			auto &out = shared_state->road_types[shared_state->road_type_count++];
			std::memset(&out, 0, sizeof(out));
			out.type = static_cast<uint8_t>(road_type);
			out.flags = 0x01 | (available_road_types.Test(road_type) ? 0x02 : 0x00) |
				(RoadTypeIsTram(road_type) ? 0x04 : 0x00);
			const std::string name = GetString(GetRoadTypeInfo(road_type)->strings.name);
			const size_t length = std::min(name.size(), static_cast<size_t>(Ttd3dBridge::MAX_ROAD_TYPE_NAME_BYTES - 1));
			std::memcpy(out.name, name.data(), length);
		}
		for (uint32_t industry_type = 0; industry_type < NUM_INDUSTRYTYPES; ++industry_type) {
			if (shared_state->industry_type_count >= Ttd3dBridge::MAX_INDUSTRY_TYPE_RECORDS) {
				shared_state->industry_types_truncated = 1;
				break;
			}
			const IndustrySpec *spec = GetIndustrySpec(static_cast<IndustryType>(industry_type));
			if (spec == nullptr) continue;
			auto &out = shared_state->industry_types[shared_state->industry_type_count++];
			std::memset(&out, 0, sizeof(out));
			out.type = static_cast<uint8_t>(industry_type);
			out.layout_count = static_cast<uint8_t>(std::min<size_t>(spec->layouts.size(), UINT8_MAX));
			out.flags = (spec->enabled ? 0x01 : 0x00) |
				((spec->enabled && (spec->climate_availability.Test(_settings_game.game_creation.landscape))) ? 0x02 : 0x00);
			out.reserved = spec->map_colour.p;
			const std::string name = GetString(spec->name);
			const size_t length = std::min(name.size(), static_cast<size_t>(Ttd3dBridge::MAX_INDUSTRY_TYPE_NAME_BYTES - 1));
			std::memcpy(out.name, name.data(), length);
		}

	if (fleet_only && Company::IsValidID(_current_company)) {
		for (const Group *group : Group::Iterate()) {
			if (group->owner != _local_company) continue;
			if (shared_state->group_count >= Ttd3dBridge::MAX_GROUPS) {
				shared_state->groups_truncated = 1;
				break;
			}
			auto &out = shared_state->groups[shared_state->group_count++];
			std::memset(&out, 0, sizeof(out));
			out.id = group->index.base();
			out.parent_id = group->parent.base();
			out.vehicle_type = static_cast<uint8_t>(group->vehicle_type);
			if (group->flags.Test(GroupFlag::ReplaceProtection)) out.flags |= 0x01;
			if (group->flags.Test(GroupFlag::ReplaceWagonRemoval)) out.flags |= 0x02;
			out.vehicle_count = static_cast<uint16_t>(std::min<uint>(
				GetGroupNumVehicle(group->owner, group->index, group->vehicle_type), UINT16_MAX));
			const size_t name_length = std::min(group->name.size(), sizeof(out.name) - 1);
			std::memcpy(out.name, group->name.data(), name_length);
		}
		const Company *company = Company::Get(_local_company);
		for (const EngineRenew *rule = company->engine_renew_list; rule != nullptr; rule = rule->next) {
			if (shared_state->autoreplace_rule_count >= Ttd3dBridge::MAX_AUTOREPLACE_RULES) {
				shared_state->autoreplace_rules_truncated = 1;
				break;
			}
			auto &out = shared_state->autoreplace_rules[shared_state->autoreplace_rule_count++];
			std::memset(&out, 0, sizeof(out));
			out.group_id = rule->group_id.base();
			out.from_engine = rule->from.base();
			out.to_engine = rule->to.base();
			if (rule->replace_when_old) out.flags |= 0x01;
			if (const Engine *from = Engine::GetIfValid(rule->from); from != nullptr) {
				const std::string name = GetString(STR_ENGINE_NAME, PackEngineNameDParam(
					from->index, EngineNameContext::AutoreplaceVehicleInUse));
				CopyUtf8Text(out.from_name, name);
			}
			if (const Engine *to = Engine::GetIfValid(rule->to); to != nullptr) {
				const std::string name = GetString(STR_ENGINE_NAME, PackEngineNameDParam(
					to->index, EngineNameContext::PurchaseList));
				CopyUtf8Text(out.to_name, name);
			}
		}
		const RoadTypes available_vehicle_road_types = Company::IsValidID(_local_company)
			? GetCompanyRoadTypes(_local_company) : GetRoadTypes(true);
		for (const Engine *engine : Engine::Iterate()) {
			if ((engine->type != VehicleType::Train && engine->type != VehicleType::Road && engine->type != VehicleType::Ship && engine->type != VehicleType::Aircraft) ||
				!IsEngineBuildable(engine->index, engine->type, _current_company)) continue;
			if (engine->type == VehicleType::Road && !available_vehicle_road_types.Test(engine->VehInfo<RoadVehicleInfo>().roadtype)) continue;
			if (shared_state->engine_count >= Ttd3dBridge::MAX_ENGINE_RECORDS) {
				shared_state->engines_truncated = 1;
				break;
			}
			auto &out = shared_state->engines[shared_state->engine_count++];
			std::memset(&out, 0, sizeof(out));
			out.id = engine->index.base();
			out.vehicle_type = engine->type == VehicleType::Train ? 0 : engine->type == VehicleType::Road ? 1 : engine->type == VehicleType::Ship ? 2 : 3;
			if (engine->type == VehicleType::Train && engine->VehInfo<RailVehicleInfo>().railveh_type == RailVehicleType::Wagon) out.flags |= 0x01;
			if (engine->CanCarryCargo()) out.flags |= 0x02;
			if (engine->type == VehicleType::Train)
				out.reserved[0] = static_cast<uint8_t>(engine->VehInfo<RailVehicleInfo>().engclass);
			if (engine->type == VehicleType::Road)
				out.reserved[1] = engine->VehInfo<RoadVehicleInfo>().roadtype;
			out.purchase_cost = engine->GetCost();
			out.running_cost = engine->GetRunningCost();
			out.max_speed = engine->GetDisplayMaxSpeed();
			CopyUtf8Text(out.display_max_speed_text, NativeSpeedText(engine->GetDisplayMaxSpeed(), engine->type));
			out.power = (engine->type == VehicleType::Ship || engine->type == VehicleType::Aircraft) ? 0 : engine->GetPower();
			out.capacity = engine->GetDisplayDefaultCapacity();
			out.cargo_type = static_cast<uint8_t>(engine->GetDefaultCargoType());
			const std::string name = GetString(STR_ENGINE_NAME, PackEngineNameDParam(engine->index, EngineNameContext::PurchaseList));
			const size_t length = std::min(name.size(), static_cast<size_t>(Ttd3dBridge::MAX_ENGINE_NAME_BYTES - 1));
			std::memcpy(out.name, name.data(), length);
			out.refit_mask = engine->info.refit_mask.base();
		}
	}
	shared_state->tile_count = tile_count;
	shared_state->vehicle_count = vehicle_count;
	shared_state->vehicles_truncated = vehicles_truncated ? 1u : 0u;
	shared_state->status = static_cast<uint32_t>(fleet_only ? Ttd3dBridge::Status::FleetReady : Ttd3dBridge::Status::Ready);
	std::atomic_ref<int32_t>(shared_state->response_sequence).store(sequence, std::memory_order_release);
}

} // namespace

void OnCommandComplete(Commands command, const CommandCost &result, TileIndex tile)
{
	if (shared_state == nullptr || active_command_sequence == 0) return;
	const int32_t sequence = active_command_sequence;
	active_command_sequence = 0;
	const auto kind = static_cast<Ttd3dBridge::RequestKind>(shared_state->request_kind);
	if (kind == Ttd3dBridge::RequestKind::PlaceMapSign || kind == Ttd3dBridge::RequestKind::RenameMapSign) {
		shared_state->sign_revision = map_sign_revision;
	}
	if (kind == Ttd3dBridge::RequestKind::BuildBridge && command == Commands::BuildBridge && result.Succeeded() &&
			std::atomic_ref<int32_t>(shared_state->request_sequence).load(std::memory_order_acquire) == sequence &&
			shared_state->request_expected_map_generation == map_generation && (!_networking || IsLocalCompany())) {
		BridgeRequestGeometry geometry{};
		if (DecodeBridgeRequest(geometry) && geometry.end == tile) {
			/* Run after the bridge command settles. Separate road posts leave its result and cost intact. */
			OnBridgeBuilt(geometry.end, geometry.start, geometry.transport, geometry.road_type);
		}
	}
	shared_state->command_result = result.Succeeded() ? 1u : 0u;
	const bool wagon_move_failed = pending_wagon_move && result.Failed();
	pending_train_build = false;
	shared_state->command_cost = pending_wagon_move ? wagon_purchase_cost : static_cast<int64_t>(result.GetCost());
	pending_wagon_move = false;
	shared_state->command_error = result.Failed() ? result.GetErrorMessage().base() : INVALID_STRING_ID.base();
	shared_state->command_extra_error = result.Failed() ? result.GetExtraErrorMessage().base() : INVALID_STRING_ID.base();
	SetCommandErrorText(result);
	if (wagon_move_failed) CopyUtf8Text(shared_state->command_error_text, wagon_move_outcome_unknown
		? "Wagon purchased; coupling could not be confirmed. Check the depot before buying again."
		: "Wagon purchased but coupling failed; the wagon remains in the depot.");
	wagon_move_outcome_unknown = false;
	if (train_build_outcome_unknown) CopyUtf8Text(shared_state->command_error_text,
		"Train purchase could not be confirmed. Check the depot before buying again.");
	train_build_outcome_unknown = false;
	PublishCommandResponse(sequence);
}

void OnTrainBuilt(Commands cmd, const CommandCost &result, VehicleID new_id, uint, uint16_t, CargoArray,
		TileIndex tile, EngineID engine, bool, CargoType, ClientID)
{
	if (shared_state == nullptr || active_command_sequence == 0 ||
			shared_state->request_kind != static_cast<uint32_t>(Ttd3dBridge::RequestKind::BuyTrain)) return;
	pending_train_build = false;
	if (result.Failed() || RailVehInfo(engine)->railveh_type != RailVehicleType::Wagon) {
		OnCommandComplete(cmd, result, tile);
		return;
	}
	WagonCouplingSelection selection{new_id.base()};
	for (const Vehicle *v : VehiclesOnTile(tile)) {
		if (v->type != VehicleType::Train) continue;
		const Train *t = Train::From(v);
		if (t->IsFrontEngine() && t->IsStoppedInDepot()) {
			selection.AddFront(t->index.base());
		}
	}
	if (!selection.ShouldMove()) { OnCommandComplete(cmd, result, tile); return; }
	const Train *found = Train::Get(VehicleID{selection.front});
	const int32_t sequence = active_command_sequence;
	wagon_purchase_cost = static_cast<int64_t>(result.GetCost());
	pending_wagon_move = true;
	const Train *last = found->Last();
	wagon_move_source = selection.wagon;
	wagon_move_destination = last->index.base();
	wagon_move_epoch = shared_state->server_epoch;
	wagon_move_generation = map_generation;
	wagon_move_company = _current_company.base();
	wagon_move_network = _networking;
	wagon_move_outcome_unknown = false;
	const bool posted = _networking
		? Command<Commands::MoveRailVehicle>::Post(static_cast<CommandCallback *>(nullptr), last->tile, VehicleID{selection.wagon}, last->index, false)
		: Command<Commands::MoveRailVehicle>::Post(&TTD3DBridge::OnCommandComplete, last->tile, VehicleID{selection.wagon}, last->index, false);
	if (!posted && active_command_sequence == sequence) OnCommandComplete(Commands::MoveRailVehicle, CMD_ERROR, tile);
}

void CaptureMultiplayerChat(uint32_t packed_colour, uint32_t duration, std::string_view message) noexcept
{
	PushMultiplayerChatRecord(packed_colour, duration, message);
}

void NotifyMultiplayerFailure(uint32_t attempt_id, uint32_t error) noexcept
{
	if (!Ttd3dBridge::IsCurrentMultiplayerAttempt(attempt_id, multiplayer_attempt_id)) return;
	if (!multiplayer_connect_pending && !_networking) return;
	if (error == static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::None) ||
		error > static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::MalformedPacket)) {
		error = static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::ServerRejected);
	}
	multiplayer_error_latched = error;
	multiplayer_password_required = false;
	multiplayer_connect_pending = false;
	multiplayer_reconnect_scheduled = false;
	PopulateMultiplayerStatus();
}

void NotifyMultiplayerReconnectScheduled() noexcept
{
	/* Do not manufacture bridge state for a client joined through another UI. */
	if (shared_state == nullptr || multiplayer_attempt_id == 0 || !_networking) return;
	multiplayer_error_latched = static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::None);
	multiplayer_password_required = false;
	multiplayer_connect_pending = false;
	multiplayer_reconnect_scheduled = true;
	PopulateMultiplayerStatus();
}

void NotifyMultiplayerReconnectStarted() noexcept
{
	if (!multiplayer_reconnect_scheduled) return;
	multiplayer_reconnect_scheduled = false;
	multiplayer_error_latched = static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::None);
	multiplayer_password_required = false;
	multiplayer_connect_pending = true;
	PopulateMultiplayerStatus();
}

void NotifyMultiplayerReconnectFailed() noexcept
{
	NotifyMultiplayerFailure(multiplayer_attempt_id, static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::ConnectionFailed));
}

void NotifyMultiplayerPasswordRequired(uint32_t attempt_id) noexcept
{
	if (!Ttd3dBridge::IsCurrentMultiplayerAttempt(attempt_id, multiplayer_attempt_id)) return;
	if (!multiplayer_connect_pending && !_networking) return;
	multiplayer_password_required = true;
	PopulateMultiplayerStatus();
}

uint32_t GetMultiplayerAttemptId() noexcept
{
	return multiplayer_attempt_id;
}

void NotifyMultiplayerPasswordSubmitted() noexcept
{
	multiplayer_password_required = false;
	PopulateMultiplayerStatus();
}

void NotifyMultiplayerServerSearchComplete(uint32_t source, uint32_t generation, bool success) noexcept
{
	if (multiplayer_server_search_state != static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSearchState::Searching) ||
		!Ttd3dBridge::IsCurrentMultiplayerServerSearchCompletion(multiplayer_server_source, multiplayer_server_generation, source, generation)) return;
	multiplayer_server_search_state = static_cast<uint32_t>(success
		? Ttd3dBridge::MultiplayerServerSearchState::Ready
		: Ttd3dBridge::MultiplayerServerSearchState::Failed);
	multiplayer_server_next_refresh = source == static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSource::Internet)
		? std::chrono::steady_clock::now() + std::chrono::seconds(30)
		: std::chrono::steady_clock::time_point{};
	if (shared_state != nullptr) { shared_state->multiplayer_server_state = multiplayer_server_search_state; shared_state->multiplayer_server_generation = multiplayer_server_generation; }
}

void NotifyMapSignsChanged() noexcept
{
	if (++map_sign_revision == 0) map_sign_revision = 1;
}

void OnMapSignPlaced(Commands cmd, const CommandCost &result, SignID id)
{
	if (shared_state == nullptr || active_command_sequence == 0 ||
			shared_state->request_kind != static_cast<uint32_t>(Ttd3dBridge::RequestKind::PlaceMapSign)) return;
	if (result.Succeeded()) shared_state->command_sign_id = id.base();
	OnCommandComplete(cmd, result, INVALID_TILE);
}

void NetworkCommandComplete(Commands cmd, const CommandCost &result, TileIndex tile, uint32_t created_sign_id, uint32_t created_vehicle_id, uint16_t engine_id)
{
	if (shared_state == nullptr || active_command_sequence == 0 || pending_vehicle_service.sequence != 0) return;
	const auto kind = static_cast<Ttd3dBridge::RequestKind>(shared_state->request_kind);
	if (kind == Ttd3dBridge::RequestKind::BuyTrain) {
		if (!pending_wagon_move && cmd == Commands::BuildVehicle && tile.base() == train_build_tile &&
				engine_id == train_build_engine && _current_company.base() == train_build_company &&
				train_build_epoch == shared_state->server_epoch && train_build_generation == map_generation &&
				std::atomic_ref<int32_t>(shared_state->request_sequence).load(std::memory_order_acquire) == active_command_sequence) {
			OnTrainBuilt(cmd, result, VehicleID{created_vehicle_id}, 0, 0, {}, tile, EngineID{engine_id}, true, INVALID_CARGO, ClientID::Invalid);
		}
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::PlaceMapSign) {
		if (cmd == Commands::PlaceSign) OnMapSignPlaced(cmd, result, SignID{static_cast<uint16_t>(created_sign_id)});
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::RenameMapSign && cmd != Commands::RenameSign) return;
	if (kind == Ttd3dBridge::RequestKind::RenameWaypoint && cmd != Commands::RenameWaypoint) return;
	if (kind == Ttd3dBridge::RequestKind::BuildBridge && cmd != Commands::BuildBridge) return;
	OnCommandComplete(cmd, result, tile);
}

void NetworkWagonMoveComplete(const CommandCost &result, uint32_t source, uint32_t destination, bool move_chain)
{
	if (!pending_wagon_move || shared_state == nullptr || active_command_sequence == 0) return;
	if (shared_state->request_kind != static_cast<uint32_t>(Ttd3dBridge::RequestKind::BuyTrain) ||
			std::atomic_ref<int32_t>(shared_state->request_sequence).load(std::memory_order_acquire) != active_command_sequence ||
			wagon_move_epoch != shared_state->server_epoch || wagon_move_generation != map_generation ||
			wagon_move_company != _current_company.base() || wagon_move_source != source ||
			wagon_move_destination != destination || move_chain) return;
	OnCommandComplete(Commands::MoveRailVehicle, result, INVALID_TILE);
}

void NetworkVehicleServiceComplete(const CommandCost &result, StringID err_message, uint32_t vehicle_id,
		uint16_t interval, bool custom, bool percent)
{
	const auto pending = pending_vehicle_service;
	if (shared_state == nullptr || pending.sequence != active_command_sequence ||
			!pending.MatchesCommand(STR_SERVICE_INTERVAL_DROPDOWN_TOOLTIP.base(), err_message.base(), vehicle_id,
				_current_company.base(), interval, custom, percent)) return;
	const int32_t sequence = std::atomic_ref<int32_t>(shared_state->request_sequence).load(std::memory_order_acquire);
	if (!pending.MatchesContext(sequence, shared_state->server_epoch, map_generation) ||
			shared_state->request_kind != static_cast<uint32_t>(Ttd3dBridge::RequestKind::ChangeServiceInterval)) {
		RejectPendingNetworkVehicleService();
		return;
	}
	pending_vehicle_service = {};
	OnCommandComplete(Commands::ChangeServiceInterval, result, INVALID_TILE);
}

void PublishQuoteOnlyResponse(int32_t sequence, const CommandCost &estimate) noexcept
{
	shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
	shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
	if (estimate.Failed()) {
		shared_state->command_error = estimate.GetErrorMessage().base();
		shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
	}
	SetCommandErrorText(estimate);
	PublishCommandResponse(sequence);
}

void ProcessRemoveRoadStopCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t width = shared_state->request_width == 0 ? 1u : shared_state->request_width;
	const uint32_t height = shared_state->request_height == 0 ? 1u : shared_state->request_height;
	const uint32_t packed = shared_state->request_argument;
	const RoadStopType stop_type = (packed & 1u) != 0 ? RoadStopType::Truck : RoadStopType::Bus;
	const bool remove_road = (packed & Ttd3dBridge::REQUEST_FLAG_REMOVE_ROAD) != 0;
	const bool quote_only = (packed & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (Map::SizeX() == 0 || Map::SizeY() == 0 || x < 0 || y < 0 ||
		width > UINT8_MAX || height > UINT8_MAX ||
		static_cast<uint64_t>(x) + width > Map::SizeX() ||
		static_cast<uint64_t>(y) + height > Map::SizeY()) {
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	const CommandCost estimate = Command<Commands::RemoveRoadStop>::Do(
		DoCommandFlag::QueryCost, tile, static_cast<uint8_t>(width), static_cast<uint8_t>(height), stop_type, remove_road);
	if (quote_only) {
		PublishQuoteOnlyResponse(sequence, estimate);
		return;
	}
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::RemoveRoadStop>::Post(
			callback, tile, static_cast<uint8_t>(width), static_cast<uint8_t>(height), stop_type, remove_road);
	});
}

void ProcessBuildBuoyCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const bool quote_only = (shared_state->request_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (Map::SizeX() == 0 || Map::SizeY() == 0 || x < 0 || y < 0 ||
		static_cast<uint32_t>(x) >= Map::SizeX() || static_cast<uint32_t>(y) >= Map::SizeY()) {
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	const CommandCost estimate = Command<Commands::BuildBuoy>::Do(DoCommandFlag::QueryCost, tile);
	if (quote_only) {
		PublishQuoteOnlyResponse(sequence, estimate);
		return;
	}
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::BuildBuoy>::Post(callback, tile);
	});
}

void ProcessBuildRoadWaypointCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t width = shared_state->request_width == 0 ? 1u : shared_state->request_width;
	const uint32_t height = shared_state->request_height == 0 ? 1u : shared_state->request_height;
	const uint32_t packed = shared_state->request_argument;
	const uint32_t axis_value = packed & 0xFFu;
	const bool adjacent = (packed & Ttd3dBridge::REQUEST_FLAG_JOIN_ADJACENT) != 0;
	const bool quote_only = (packed & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	const uint32_t requested_station_id = shared_state->request_station_id;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (Map::SizeX() == 0 || Map::SizeY() == 0 || x < 0 || y < 0 || axis_value >= 2 ||
		width > UINT8_MAX || height > UINT8_MAX ||
		static_cast<uint64_t>(x) + width > Map::SizeX() ||
		static_cast<uint64_t>(y) + height > Map::SizeY()) {
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	const Axis axis = axis_value == 0 ? Axis::X : Axis::Y;
	const StationID join_id = requested_station_id == Ttd3dBridge::RAIL_STATION_JOIN_CREATE_NEW
		? NEW_STATION
		: (requested_station_id < UINT16_MAX ? StationID{static_cast<uint16_t>(requested_station_id)} : StationID::Invalid());
	const CommandCost estimate = Command<Commands::BuildRoadWaypoint>::Do(
		DoCommandFlag::QueryCost, tile, axis, static_cast<uint8_t>(width), static_cast<uint8_t>(height),
		ROADSTOP_CLASS_WAYP, 0, join_id, adjacent);
	if (quote_only) {
		PublishQuoteOnlyResponse(sequence, estimate);
		return;
	}
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::BuildRoadWaypoint>::Post(
			callback, tile, axis, static_cast<uint8_t>(width), static_cast<uint8_t>(height),
			ROADSTOP_CLASS_WAYP, 0, join_id, adjacent);
	});
}

void ProcessRemoveRoadWaypointCommand(int32_t sequence) noexcept
{
	const int32_t start_x = shared_state->request_x;
	const int32_t start_y = shared_state->request_y;
	const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
	const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
	const bool quote_only = (shared_state->request_argument & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (Map::SizeX() == 0 || Map::SizeY() == 0 || start_x < 0 || start_y < 0 || end_x < 0 || end_y < 0 ||
		static_cast<uint32_t>(start_x) >= Map::SizeX() || static_cast<uint32_t>(start_y) >= Map::SizeY() ||
		static_cast<uint32_t>(end_x) >= Map::SizeX() || static_cast<uint32_t>(end_y) >= Map::SizeY()) {
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex start = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
	const TileIndex end = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
	const CommandCost estimate = Command<Commands::RemoveFromRoadWaypoint>::Do(DoCommandFlag::QueryCost, start, end);
	if (quote_only) {
		PublishQuoteOnlyResponse(sequence, estimate);
		return;
	}
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::RemoveFromRoadWaypoint>::Post(callback, start, end);
	});
}

void ProcessRenameStationCommand(int32_t sequence) noexcept
{
	const int32_t station_value = shared_state->request_x;
	const char *name_end = static_cast<const char *>(std::memchr(
		shared_state->request_filename, '\0', sizeof(shared_state->request_filename)));
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (station_value < 0 || station_value > UINT16_MAX || name_end == nullptr) {
		PublishCommandResponse(sequence);
		return;
	}
	const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
	if (name_length >= Ttd3dBridge::MAX_ENTITY_NAME_BYTES) {
		PublishCommandResponse(sequence);
		return;
	}
	const StationID station_id{static_cast<uint16_t>(station_value)};
	if (Station::GetIfValid(station_id) == nullptr) {
		PublishCommandResponse(sequence);
		return;
	}
	const std::string name(shared_state->request_filename, name_length);
	const CommandCost estimate = Command<Commands::RenameStation>::Do(DoCommandFlag::QueryCost, station_id, name);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::RenameStation>::Post(callback, station_id, name);
	});
}

void ProcessRenameDepotCommand(int32_t sequence) noexcept
{
	const int32_t depot_value = shared_state->request_x;
	const char *name_end = static_cast<const char *>(std::memchr(
		shared_state->request_filename, '\0', sizeof(shared_state->request_filename)));
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (depot_value < 0 || depot_value > UINT16_MAX || name_end == nullptr) {
		PublishCommandResponse(sequence);
		return;
	}
	const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
	if (name_length >= Ttd3dBridge::MAX_ENTITY_NAME_BYTES) {
		PublishCommandResponse(sequence);
		return;
	}
	const DepotID depot_id{static_cast<uint16_t>(depot_value)};
	if (Depot::GetIfValid(depot_id) == nullptr) {
		PublishCommandResponse(sequence);
		return;
	}
	const std::string name(shared_state->request_filename, name_length);
	const CommandCost estimate = Command<Commands::RenameDepot>::Do(DoCommandFlag::QueryCost, depot_id, name);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::RenameDepot>::Post(callback, depot_id, name);
	});
}

void ProcessCloneOrderCommand(int32_t sequence) noexcept
{
	const int32_t dst_value = shared_state->request_x;
	const uint32_t packed = shared_state->request_argument;
	const uint16_t src_value = static_cast<uint16_t>(packed & 0xFFFFu);
	const uint32_t raw_mode = (packed >> 16) & 0xFFu;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (dst_value < 0 || dst_value > UINT16_MAX || raw_mode > static_cast<uint32_t>(CO_UNSHARE)) {
		PublishCommandResponse(sequence);
		return;
	}
	Vehicle *dst = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(dst_value)});
	if (dst == nullptr || !dst->IsPrimaryVehicle()) {
		PublishCommandResponse(sequence);
		return;
	}
	const CloneOptions action = static_cast<CloneOptions>(raw_mode);
	const VehicleID src_id = action == CO_UNSHARE ? VehicleID::Invalid() : VehicleID{src_value};
	const CommandCost estimate = Command<Commands::CloneOrder>::Do(DoCommandFlag::QueryCost, action, dst->index, src_id);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::CloneOrder>::Post(callback, dst->tile, action, dst->index, src_id);
	});
}

void ProcessForceTrainProceedCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle() && vehicle->type == VehicleType::Train) {
			const CommandCost estimate = Command<Commands::ForceTrainProceed>::Do(DoCommandFlag::QueryCost, vehicle->index);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::ForceTrainProceed>::Post(callback, vehicle->tile, vehicle->index);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessTurnRoadVehicleCommand(int32_t sequence) noexcept
{
	const int32_t vehicle_value = shared_state->request_x;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (vehicle_value >= 0 && vehicle_value <= UINT16_MAX) {
		Vehicle *vehicle = Vehicle::GetIfValid(VehicleID{static_cast<uint16_t>(vehicle_value)});
		if (vehicle != nullptr && vehicle->IsPrimaryVehicle() && vehicle->type == VehicleType::Road) {
			const CommandCost estimate = Command<Commands::TurnRoadVehicle>::Do(DoCommandFlag::QueryCost, vehicle->index);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::TurnRoadVehicle>::Post(callback, vehicle->tile, vehicle->index);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessOpenCloseAirportCommand(int32_t sequence) noexcept
{
	const int32_t station_value = shared_state->request_x;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (station_value >= 0 && station_value <= UINT16_MAX) {
		const StationID station_id{static_cast<uint16_t>(station_value)};
		if (Station::GetIfValid(station_id) != nullptr) {
			const CommandCost estimate = Command<Commands::OpenCloseAirport>::Do(DoCommandFlag::QueryCost, station_id);
			PostNativeCommand(sequence, estimate, [&](auto callback) {
				return Command<Commands::OpenCloseAirport>::Post(callback, station_id);
			});
			return;
		}
	}
	PublishCommandResponse(sequence);
}

void ProcessMassStartStopCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t packed = shared_state->request_argument;
	const bool do_start = (packed & 1u) != 0;
	const bool vehicle_list_window = (packed & 2u) != 0;
	const uint32_t raw_vtype = (packed >> 8) & 0xFFu;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (Map::SizeX() == 0 || Map::SizeY() == 0 || raw_vtype >= 4u) {
		PublishCommandResponse(sequence);
		return;
	}
	TileIndex tile = TileIndex{0};
	if (!vehicle_list_window) {
		if (x < 0 || y < 0 || static_cast<uint32_t>(x) >= Map::SizeX() || static_cast<uint32_t>(y) >= Map::SizeY()) {
			PublishCommandResponse(sequence);
			return;
		}
		tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	}
	const VehicleType vtype = static_cast<VehicleType>(raw_vtype);
	const VehicleListIdentifier vli(
		vehicle_list_window ? VehicleListType::Company : VehicleListType::Depot, vtype, _current_company);
	const CommandCost estimate = Command<Commands::MassStartStop>::Do(
		DoCommandFlag::QueryCost, tile, do_start, vehicle_list_window, vli);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::MassStartStop>::Post(callback, tile, do_start, vehicle_list_window, vli);
	});
}

void ProcessDepotMassSellCommand(int32_t sequence) noexcept
{
	const int32_t x = shared_state->request_x;
	const int32_t y = shared_state->request_y;
	const uint32_t raw_vtype = shared_state->request_argument & 0xFFu;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if (Map::SizeX() == 0 || Map::SizeY() == 0 || raw_vtype >= 4u || x < 0 || y < 0 ||
		static_cast<uint32_t>(x) >= Map::SizeX() || static_cast<uint32_t>(y) >= Map::SizeY()) {
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
	const VehicleType vtype = static_cast<VehicleType>(raw_vtype);
	const CommandCost estimate = Command<Commands::DepotMassSell>::Do(DoCommandFlag::QueryCost, tile, vtype);
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::DepotMassSell>::Post(callback, tile, vtype);
	});
}

void ProcessBuildObjectAreaCommand(int32_t sequence) noexcept
{
	const int32_t start_x = shared_state->request_x;
	const int32_t start_y = shared_state->request_y;
	const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
	const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
	const uint32_t packed = shared_state->request_argument;
	const ObjectType type = static_cast<ObjectType>(packed & 0xFFFFu);
	const uint8_t view = static_cast<uint8_t>((packed >> 20) & 0x0Fu);
	const bool diagonal = (packed & Ttd3dBridge::REQUEST_FLAG_DIAGONAL) != 0;
	const bool quote_only = (packed & Ttd3dBridge::REQUEST_FLAG_QUOTE_ONLY) != 0;
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(sequence);
		return;
	}
	if ((_game_mode != GameMode::Normal && _game_mode != GameMode::Editor) ||
		Map::SizeX() == 0 || Map::SizeY() == 0 || start_x < 0 || start_y < 0 || end_x < 0 || end_y < 0 ||
		static_cast<uint32_t>(start_x) >= Map::SizeX() || static_cast<uint32_t>(start_y) >= Map::SizeY() ||
		static_cast<uint32_t>(end_x) >= Map::SizeX() || static_cast<uint32_t>(end_y) >= Map::SizeY() ||
		type >= ObjectSpec::Count()) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const ObjectSpec *spec = ObjectSpec::Get(type);
	if (spec == nullptr || !spec->IsEnabled() || !spec->IsEverAvailable() || view >= spec->views) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(sequence);
		return;
	}
	const TileIndex start_tile = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
	const TileIndex end_tile = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
	if (start_tile == end_tile) {
		const CommandCost estimate = Command<Commands::BuildObject>::Do(DoCommandFlag::QueryCost, start_tile, type, view);
		if (quote_only) {
			PublishQuoteOnlyResponse(sequence, estimate);
			return;
		}
		PostNativeCommand(sequence, estimate, [&](auto callback) {
			return Command<Commands::BuildObject>::Post(callback, start_tile, type, view);
		});
		return;
	}
	const CommandCost estimate = Command<Commands::BuildObjectArea>::Do(
		DoCommandFlag::QueryCost, end_tile, start_tile, type, view, diagonal);
	if (quote_only) {
		PublishQuoteOnlyResponse(sequence, estimate);
		return;
	}
	PostNativeCommand(sequence, estimate, [&](auto callback) {
		return Command<Commands::BuildObjectArea>::Post(callback, end_tile, start_tile, type, view, diagonal);
	});
}

void OnLoadComplete(bool loaded, std::string_view error, std::string_view extra)
{
	if (shared_state == nullptr || active_load_sequence == 0) return;
	const int32_t sequence = active_load_sequence;
	active_load_sequence = 0;
	shared_state->command_result = loaded ? 1u : 0u;
	shared_state->command_cost = 0;
	shared_state->command_error = loaded ? INVALID_STRING_ID.base() : Ttd3dBridge::SAVE_LOAD_FAILED;
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	CopyUtf8Text(shared_state->command_error_text, loaded ? std::string_view{} : error);
	CopyUtf8Text(shared_state->command_extra_error_text, loaded ? std::string_view{} : extra);
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	PublishCommandResponse(sequence);
}

void PublishMapOverview(int32_t sequence) noexcept
{
	const uint32_t request_argument = shared_state->request_argument;
	const bool include_authority_zone = (request_argument & Ttd3dBridge::REQUEST_FLAG_TOWN_AUTHORITY_OVERVIEW) != 0;
	const Town *authority_town = include_authority_zone && _game_mode != GameMode::Menu
		? Town::GetIfValid(TownID{static_cast<uint16_t>(request_argument & 0xFFFFu)})
		: nullptr;
	const uint32_t authority_distance = _settings_game.economy.dist_local_authority;
	shared_state->map_width = Map::SizeX();
	shared_state->map_height = Map::SizeY();
	shared_state->map_overview_count = 0;
	std::memset(shared_state->map_overview, 0, sizeof(shared_state->map_overview));
	if (Map::SizeX() == 0 || Map::SizeY() == 0) {
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::MapUnavailable);
		PublishCommandResponse(sequence);
		return;
	}
	for (uint32_t y = 0; y < Ttd3dBridge::MAP_OVERVIEW_SIDE; ++y) {
		for (uint32_t x = 0; x < Ttd3dBridge::MAP_OVERVIEW_SIDE; ++x) {
			const uint32_t tile_x = std::min(Map::SizeX() - 1,
				static_cast<uint32_t>((static_cast<uint64_t>(2 * x + 1) * Map::SizeX()) / (2 * Ttd3dBridge::MAP_OVERVIEW_SIDE)));
			const uint32_t tile_y = std::min(Map::SizeY() - 1,
				static_cast<uint32_t>((static_cast<uint64_t>(2 * y + 1) * Map::SizeY()) / (2 * Ttd3dBridge::MAP_OVERVIEW_SIDE)));
			const TileIndex tile = TileXY(tile_x, tile_y);
			auto &record = shared_state->map_overview[shared_state->map_overview_count++];
			const uint32_t cell_x_start = static_cast<uint32_t>((static_cast<uint64_t>(x) * Map::SizeX()) / Ttd3dBridge::MAP_OVERVIEW_SIDE);
			const uint32_t cell_y_start = static_cast<uint32_t>((static_cast<uint64_t>(y) * Map::SizeY()) / Ttd3dBridge::MAP_OVERVIEW_SIDE);
			const uint32_t cell_x_end = std::max(cell_x_start + 1,
				static_cast<uint32_t>((static_cast<uint64_t>(x + 1) * Map::SizeX()) / Ttd3dBridge::MAP_OVERVIEW_SIDE));
			const uint32_t cell_y_end = std::max(cell_y_start + 1,
				static_cast<uint32_t>((static_cast<uint64_t>(y + 1) * Map::SizeY()) / Ttd3dBridge::MAP_OVERVIEW_SIDE));
			/* Aggregate every tile in this display cell. Sparse infrastructure and
			 * town/industry tiles must not disappear because a fixed sample missed them. */
			record.feature_flags = 0;
			uint8_t industry_type_seen = 0xFFu;
			uint32_t authority_zone_tile_count = 0;
			uint32_t cell_tile_count = 0;
			for (uint32_t tile_y = cell_y_start; tile_y < cell_y_end; ++tile_y) {
				for (uint32_t tile_x = cell_x_start; tile_x < cell_x_end; ++tile_x) {
					const TileIndex covered_tile = TileXY(tile_x, tile_y);
					const uint8_t tile_type = static_cast<uint8_t>(GetTileType(covered_tile));
					if (tile_type < 11) record.feature_flags |= static_cast<uint16_t>(1u << tile_type);
					if (tile_type == static_cast<uint8_t>(TileType::Industry) && industry_type_seen == 0xFFu) {
						industry_type_seen = static_cast<uint8_t>(GetIndustryType(covered_tile));
					}
					++cell_tile_count;
					if (authority_town != nullptr &&
						ClosestTownFromTile(covered_tile, authority_distance) == authority_town) {
						++authority_zone_tile_count;
					}
				}
			}
			if (authority_zone_tile_count > 0 && cell_tile_count > 0) {
				record.reserved = static_cast<uint8_t>(std::max<uint32_t>(1u,
					static_cast<uint32_t>(RoundDivSU(static_cast<int>(authority_zone_tile_count * 255u), cell_tile_count))));
			}
			record.tile_type = static_cast<uint8_t>(GetTileType(tile));
			/* Keep the representative tile explicit if display and map dimensions differ. */
			if (record.tile_type < 11) record.feature_flags |= static_cast<uint16_t>(1u << record.tile_type);
			if (record.tile_type == static_cast<uint8_t>(TileType::Industry)) {
				industry_type_seen = static_cast<uint8_t>(GetIndustryType(tile));
			}
			const uint32_t east_x = std::min(tile_x + 1, Map::MaxX());
			const uint32_t south_y = std::min(tile_y + 1, Map::MaxY());
			record.elevation_quarters = static_cast<uint16_t>(
				TileHeight(TileXY(tile_x, tile_y)) + TileHeight(TileXY(east_x, tile_y)) +
				TileHeight(TileXY(tile_x, south_y)) + TileHeight(TileXY(east_x, south_y)));
			record.corner_north_height = static_cast<uint8_t>(TileHeight(TileXY(tile_x, tile_y)));
			record.corner_east_height = static_cast<uint8_t>(TileHeight(TileXY(tile_x, south_y)));
			record.corner_south_height = static_cast<uint8_t>(TileHeight(TileXY(east_x, south_y)));
			record.corner_west_height = static_cast<uint8_t>(TileHeight(TileXY(east_x, tile_y)));
			record.slope = record.tile_type == static_cast<uint8_t>(TileType::Void)
				? 0 : static_cast<uint8_t>(GetTileSlope(tile));
			if (industry_type_seen != 0xFFu) {
				Ttd3dBridge::PackOverviewIndustryType(record.feature_flags, record.slope, industry_type_seen);
			}
			record.owner = record.tile_type != static_cast<uint8_t>(TileType::Void) &&
				record.tile_type != static_cast<uint8_t>(TileType::House) &&
				record.tile_type != static_cast<uint8_t>(TileType::Industry)
				? GetTileOwner(tile).base() : INVALID_OWNER.base();
		}
	}
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::MapOverviewReady);
	PublishCommandResponse(sequence);
}

void PublishScriptCatalog(int32_t sequence, bool game_script)
{
	const ScriptInfoList *infos = game_script ? Game::GetUniqueInfoList() : AI::GetUniqueInfoList();
	ScriptConfig *selected = game_script
		? static_cast<ScriptConfig *>(GameConfig::GetConfig(GameConfig::ScriptSettingSource::ForceNewGame))
		: static_cast<ScriptConfig *>(AIConfig::GetConfig(static_cast<CompanyID>(std::min<uint32_t>(shared_state->request_x, MAX_COMPANIES - 1)), AIConfig::ScriptSettingSource::ForceNewGame));
	const uint32_t offset = shared_state->request_width;
	const uint32_t limit = std::min<uint32_t>(shared_state->request_height == 0 ? Ttd3dBridge::MAX_SCRIPT_RECORDS : shared_state->request_height, Ttd3dBridge::MAX_SCRIPT_RECORDS);
	shared_state->script_count = 0;
	shared_state->script_offset = offset;
	shared_state->script_total_count = infos == nullptr ? 0 : static_cast<uint32_t>(infos->size());
	shared_state->script_kind = game_script ? 1 : 0;
	shared_state->script_slot = game_script ? 0 : static_cast<uint8_t>(std::min<uint32_t>(shared_state->request_x, MAX_COMPANIES - 1));
	shared_state->script_selected_version = selected->GetInfo() == nullptr ? 0 : static_cast<uint32_t>(selected->GetInfo()->GetVersion());
	uint32_t index = 0;
	if (infos != nullptr) for (const auto &[key, info] : *infos) {
		(void)key;
		if (index++ < offset) continue;
		if (shared_state->script_count >= limit) break;
		auto &record = shared_state->scripts[shared_state->script_count++];
		std::memset(&record, 0, sizeof(record));
		record.version = info->GetVersion();
		record.selected = selected->GetInfo() == info ? 1 : 0;
		CopyUtf8Text(record.name, info->GetName());
		CopyUtf8Text(record.author, info->GetAuthor());
		CopyUtf8Text(record.description, info->GetDescription());
	}
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::ScriptCatalogReady);
	PublishCommandResponse(sequence);
}

void PublishScriptSettings(int32_t sequence, bool game_script)
{
	ScriptConfig *config = game_script
		? static_cast<ScriptConfig *>(GameConfig::GetConfig(GameConfig::ScriptSettingSource::ForceNewGame))
		: static_cast<ScriptConfig *>(AIConfig::GetConfig(static_cast<CompanyID>(std::min<uint32_t>(shared_state->request_x, MAX_COMPANIES - 1)), AIConfig::ScriptSettingSource::ForceNewGame));
	const ScriptConfigItemList *items = config->GetConfigList();
	const uint32_t offset = shared_state->request_width;
	const uint32_t limit = std::min<uint32_t>(shared_state->request_height == 0 ? Ttd3dBridge::MAX_SCRIPT_SETTINGS : shared_state->request_height, Ttd3dBridge::MAX_SCRIPT_SETTINGS);
	shared_state->script_settings_count = 0;
	shared_state->script_settings_offset = offset;
	shared_state->script_settings_total_count = static_cast<uint32_t>(items->size());
	shared_state->script_kind = game_script ? 1 : 0;
	shared_state->script_slot = game_script ? 0 : static_cast<uint8_t>(std::min<uint32_t>(shared_state->request_x, MAX_COMPANIES - 1));
	for (uint32_t index = offset; index < items->size() && shared_state->script_settings_count < limit; ++index) {
		const ScriptConfigItem &item = (*items)[index];
		auto &record = shared_state->script_settings[shared_state->script_settings_count++];
		std::memset(&record, 0, sizeof(record));
		record.value = config->GetSetting(item.name);
		record.default_value = item.default_value;
		record.minimum = item.min_value;
		record.maximum = item.max_value;
		record.step = std::max(1, item.step_size);
		if (item.flags.Test(ScriptConfigFlag::Boolean)) record.flags |= 1;
		if (item.flags.Test(ScriptConfigFlag::InGame)) record.flags |= 2;
		if (item.flags.Test(ScriptConfigFlag::Developer)) record.flags |= 4;
		CopyUtf8Text(record.name, item.name);
		CopyUtf8Text(record.description, item.description);
	}
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::ScriptSettingsReady);
	PublishCommandResponse(sequence);
}

void ProcessLoanCommand(int32_t request_sequence, Ttd3dBridge::RequestKind kind) noexcept
{
	shared_state->command_result = 0;
	shared_state->command_cost = 0;
	shared_state->command_error = INVALID_STRING_ID.base();
	shared_state->command_extra_error = INVALID_STRING_ID.base();
	shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	if (_networking && _network_dedicated) {
		shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		PublishCommandResponse(request_sequence);
	} else if (_game_mode != GameMode::Normal || !Company::IsValidID(_local_company) || !Company::IsValidID(_current_company)) {
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		PublishCommandResponse(request_sequence);
	} else if (RejectPausedLoanCommand(request_sequence, kind == Ttd3dBridge::RequestKind::IncreaseLoan
			? Commands::IncreaseLoan : Commands::DecreaseLoan)) {
		/* The native pause rejection has already been published. */
	} else {
		const LoanCommand method = shared_state->request_argument == 0 ? LoanCommand::Interval : LoanCommand::Max;
		const CommandCost estimate = kind == Ttd3dBridge::RequestKind::IncreaseLoan
			? Command<Commands::IncreaseLoan>::Do(DoCommandFlag::QueryCost, method, 0)
			: Command<Commands::DecreaseLoan>::Do(DoCommandFlag::QueryCost, method, 0);
		PostNativeCommand(request_sequence, estimate, [&](auto callback) {
			return kind == Ttd3dBridge::RequestKind::IncreaseLoan
				? Command<Commands::IncreaseLoan>::Post(callback, method, 0)
				: Command<Commands::DecreaseLoan>::Post(callback, method, 0);
		});
	}
}

void ProcessRequest() noexcept
{
	if (!EnsureMapping()) return;
	MaybeRefreshMultiplayerServerListing();
	if (pending_train_build && (!_networking || train_build_epoch != shared_state->server_epoch ||
			train_build_generation != map_generation || train_build_company != _local_company.base())) {
		train_build_outcome_unknown = true;
		OnCommandComplete(Commands::BuildVehicle, CMD_ERROR, INVALID_TILE);
	}
	if (pending_wagon_move && wagon_move_network && (!_networking || wagon_move_epoch != shared_state->server_epoch ||
			wagon_move_generation != map_generation || wagon_move_company != _local_company.base())) {
		wagon_move_outcome_unknown = true;
		OnCommandComplete(Commands::MoveRailVehicle, CMD_ERROR, INVALID_TILE);
	}
	if (pending_vehicle_service.sequence != 0 && (!_networking ||
			pending_vehicle_service.epoch != shared_state->server_epoch ||
			pending_vehicle_service.generation != map_generation)) {
		RejectPendingNetworkVehicleService();
	}
	const int32_t request_sequence = std::atomic_ref<int32_t>(shared_state->request_sequence).load(std::memory_order_acquire);
	const int32_t response_sequence = std::atomic_ref<int32_t>(shared_state->response_sequence).load(std::memory_order_acquire);
	if (active_command_sequence != 0 || active_load_sequence != 0) {
		return; // Keep the request slot owned until OpenTTD completes the posted command.
	}
	shared_state->map_generation = map_generation;
	if (request_sequence == 0 || request_sequence == response_sequence) return;
	// A role change can alter editability with no change to the sign pool.
	if (map_sign_view_company != _local_company) {
		map_sign_view_company = _local_company;
		NotifyMapSignsChanged();
	}
	shared_state->sign_revision = map_sign_revision;
	const auto kind = static_cast<Ttd3dBridge::RequestKind>(shared_state->request_kind);
	if (kind == Ttd3dBridge::RequestKind::QueryBridgeCandidates) {
		PublishBridgeCandidates(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::QueryVehicleService) {
		PublishVehicleService(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::ChangeServiceInterval) {
		ProcessChangeServiceInterval(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::RemoveRoadStop) {
		ProcessRemoveRoadStopCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::BuildBuoy) {
		ProcessBuildBuoyCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::BuildRoadWaypoint) {
		ProcessBuildRoadWaypointCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::RemoveRoadWaypoint) {
		ProcessRemoveRoadWaypointCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::RenameStation) {
		ProcessRenameStationCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::RenameDepot) {
		ProcessRenameDepotCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::CloneOrder) {
		ProcessCloneOrderCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::ForceTrainProceed) {
		ProcessForceTrainProceedCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::TurnRoadVehicle) {
		ProcessTurnRoadVehicleCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::OpenCloseAirport) {
		ProcessOpenCloseAirportCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::MassStartStop) {
		ProcessMassStartStopCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::DepotMassSell) {
		ProcessDepotMassSellCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::BuildObjectArea) {
		ProcessBuildObjectAreaCommand(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::QueryWaypointDetail) {
		PublishWaypointDetail(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::RenameWaypoint) {
		ProcessRenameNativeWaypoint(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::SetNativeSignPresentation) {
		ProcessSetNativeSignPresentation(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::ListMapSigns) {
		PublishMapSigns(request_sequence);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::PlaceMapSign || kind == Ttd3dBridge::RequestKind::RenameMapSign) {
		ProcessMapSignCommand(request_sequence, kind);
		return;
	}
	if (kind == Ttd3dBridge::RequestKind::ListScriptCatalog) {
		const bool game_script = shared_state->request_argument == 1;
		if (shared_state->request_argument > 1 || (!game_script && (shared_state->request_x < 1 || shared_state->request_x >= MAX_COMPANIES))) {
			shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::InvalidRequest);
			PublishCommandResponse(request_sequence);
		} else {
			PublishScriptCatalog(request_sequence, game_script);
		}
	} else if (kind == Ttd3dBridge::RequestKind::ListScriptSettings) {
		const bool game_script = shared_state->request_argument == 1;
		if (shared_state->request_argument > 1 || (!game_script && (shared_state->request_x < 1 || shared_state->request_x >= MAX_COMPANIES))) {
			shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::InvalidRequest);
			PublishCommandResponse(request_sequence);
		} else {
			PublishScriptSettings(request_sequence, game_script);
		}
	} else if (kind == Ttd3dBridge::RequestKind::SelectScript || kind == Ttd3dBridge::RequestKind::SetScriptSetting) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		const bool game_script = shared_state->request_argument == 1;
		const char *name_end = std::find(shared_state->request_filename, shared_state->request_filename + sizeof(shared_state->request_filename), '\0');
		const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
		if (shared_state->request_argument > 1 || name_length == sizeof(shared_state->request_filename) ||
			(!game_script && (shared_state->request_x < 1 || shared_state->request_x >= MAX_COMPANIES)) ||
			_game_mode != GameMode::Menu || _networking) {
			if (_networking) shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else if (kind == Ttd3dBridge::RequestKind::SelectScript) {
			const std::string_view name(shared_state->request_filename, name_length);
			if (name.empty()) {
				if (game_script) GameConfig::GetConfig(GameConfig::ScriptSettingSource::ForceNewGame)->Change(std::nullopt);
				else AIConfig::GetConfig(static_cast<CompanyID>(shared_state->request_x), AIConfig::ScriptSettingSource::ForceNewGame)->Change(std::nullopt);
				shared_state->command_result = 1;
			} else if (game_script) {
				GameInfo *info = Game::FindInfo(std::string(name), shared_state->request_y, false);
				if (info != nullptr) {
					GameConfig::GetConfig(GameConfig::ScriptSettingSource::ForceNewGame)->Change(name, shared_state->request_y, false);
					shared_state->command_result = 1;
				}
			} else {
				AIInfo *info = AI::FindInfo(std::string(name), shared_state->request_y, false);
				if (info != nullptr) {
					AIConfig::GetConfig(static_cast<CompanyID>(shared_state->request_x), AIConfig::ScriptSettingSource::ForceNewGame)->Change(name, shared_state->request_y, false);
					shared_state->command_result = 1;
				}
			}
		} else {
			const std::string_view setting_name(shared_state->request_filename, name_length);
			ScriptConfig *config = game_script
				? static_cast<ScriptConfig *>(GameConfig::GetConfig(GameConfig::ScriptSettingSource::ForceNewGame))
				: static_cast<ScriptConfig *>(AIConfig::GetConfig(static_cast<CompanyID>(shared_state->request_x), AIConfig::ScriptSettingSource::ForceNewGame));
			const ScriptConfigItemList *items = config->GetConfigList();
			const auto item = std::find_if(items->begin(), items->end(), [&](const ScriptConfigItem &candidate) { return candidate.name == setting_name; });
			const int32_t value = shared_state->request_y;
			if (config->HasScript() && item != items->end() && !item->flags.Test(ScriptConfigFlag::Developer) &&
				value >= item->min_value && value <= item->max_value &&
				(static_cast<int64_t>(value) - static_cast<int64_t>(item->min_value)) % std::max(1, item->step_size) == 0) {
				config->SetSetting(setting_name, value);
				shared_state->command_result = 1;
			}
		}
		if (shared_state->command_result != 0) shared_state->command_error = INVALID_STRING_ID.base();
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::QueryRuntimeState) {
		shared_state->tile_count = 0;
		shared_state->vehicle_count = 0;
		shared_state->vehicles_truncated = 0;
		shared_state->entity_count = 0;
		shared_state->station_cargo_count = 0;
		shared_state->station_cargo_truncated = 0;
		shared_state->vehicle_detail_count = 0;
		shared_state->vehicle_details_truncated = 0;
		shared_state->vehicle_order_count = 0;
		shared_state->vehicle_orders_truncated = 0;
		shared_state->engine_count = 0;
		shared_state->engines_truncated = 0;
		shared_state->cargo_count = 0;
		shared_state->airport_count = 0;
		shared_state->airports_truncated = 0;
		shared_state->map_overview_count = 0;
		shared_state->finance_year_count = 0;
		shared_state->highscore_count = 0;
		for (uint8_t Profile = SP_BEGIN; Profile < SP_SAVED_HIGHSCORE_END; ++Profile) {
			for (const HighScore &Score : _highscore_table[Profile]) {
				if (shared_state->highscore_count >= Ttd3dBridge::MAX_HIGHSCORES) break;
				auto &Record = shared_state->highscores[shared_state->highscore_count++];
				Record.score = Score.score;
				Record.profile = Profile;
				const size_t CopyLength = std::min(Score.name.size(), sizeof(Record.name) - 1);
				std::memcpy(Record.name, Score.name.data(), CopyLength);
				Record.name[CopyLength] = '\0';
			}
		}
		shared_state->native_game_mode = static_cast<uint32_t>(_game_mode) | (_networking ? Ttd3dBridge::NATIVE_NETWORKING_FLAG : 0u);
		PopulateMultiplayerStatus();
		PopulateMultiplayerLobbySnapshot();
		CopyNativeSignPresentation();
		shared_state->native_vehicle_breakdowns = to_underlying(_settings_game.difficulty.vehicle_breakdowns);
		shared_state->native_economy_inflation = _settings_game.economy.inflation ? 1 : 0;
		shared_state->native_difficulty_disasters = _settings_game.difficulty.disasters ? 1 : 0;
		CopyNativeGameOptions();
		CopyNativeStringGameOptions();
		CopyNativeObjectSpecs();
		CopyNativeSubsidies();
		shared_state->map_width = _game_mode == GameMode::Menu ? 0 : Map::SizeX();
		shared_state->map_height = _game_mode == GameMode::Menu ? 0 : Map::SizeY();
		shared_state->local_company = _local_company.base();
		shared_state->company_valid = Company::IsValidID(_local_company) ? 1 : 0;
		std::memset(shared_state->native_company_name, 0, sizeof(shared_state->native_company_name));
		std::memset(shared_state->native_president_name, 0, sizeof(shared_state->native_president_name));
		if (shared_state->company_valid != 0) {
			const Company *company = Company::Get(_local_company);
			CopyUtf8Text(shared_state->native_company_name, StripOpenTTDControlCodes(GetString(STR_COMPANY_NAME, company->index)));
			CopyUtf8Text(shared_state->native_president_name, StripOpenTTDControlCodes(GetString(STR_PRESIDENT_NAME, company->index)));
		}
		shared_state->native_paused = _pause_mode.Test(PauseMode::Normal) ? 1u : 0u;
		shared_state->native_game_speed = _game_speed;
		CopyNativeCreationSettings();
		CopyNativeNews();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::RuntimeStateReady);
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SetGameOption || kind == Ttd3dBridge::RequestKind::SetNativeGameOption) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (shared_state->request_argument == 5) {
			const size_t name_length = strnlen(shared_state->request_game_option_name, sizeof(shared_state->request_game_option_name));
			const size_t value_length = strnlen(shared_state->request_network_client_name, sizeof(shared_state->request_network_client_name));
			const std::string_view name(shared_state->request_game_option_name, name_length);
			std::string value(shared_state->request_network_client_name, value_length);
			const bool reset_to_default = shared_state->request_x == 1;
			const SettingDesc *setting = name_length > 0 && name_length < sizeof(shared_state->request_game_option_name) &&
				((reset_to_default && value_length == 0) || (!reset_to_default && value_length > 0 &&
					value_length < sizeof(shared_state->request_network_client_name))) && shared_state->request_x >= 0 && shared_state->request_x <= 1 &&
				IsSupportedNativeStringGameOptionName(name) ? GetSettingFromName(name) : nullptr;
			if (setting != nullptr && setting->IsStringSetting() && setting->GetType() == ST_CLIENT &&
				setting->flags.Test(SettingFlag::NoNetworkSync) && setting->IsEditable()) {
				const StringSettingDesc *string_setting = setting->AsStringSetting();
				if (string_setting == nullptr || string_setting->max_length == 0 ||
					string_setting->max_length > sizeof(shared_state->request_network_client_name)) {
					shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
				} else if (reset_to_default && !_networking) {
					string_setting->ResetToDefault(&_settings_client);
					SaveToConfig();
					if (string_setting->Read(&_settings_client) == string_setting->def) {
						shared_state->command_result = 1;
						shared_state->command_error = INVALID_STRING_ID.base();
						CopyNativeStringGameOptions();
					} else {
						shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
					}
				} else if (!reset_to_default && value_length < string_setting->max_length && NetworkValidateClientName(value)) {
					const std::string validated_value = value;
					string_setting->ChangeValue(&_settings_client, std::move(value));
					if (string_setting->Read(&_settings_client) == validated_value) {
						shared_state->command_result = 1;
						shared_state->command_error = INVALID_STRING_ID.base();
						CopyNativeStringGameOptions();
					} else {
						shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
					}
				} else {
					shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
				}
			} else {
				shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			}
		} else if (shared_state->request_argument == 4 &&
			IsSupportedNativeClientSettingName(std::string_view(shared_state->request_game_option_name,
				strnlen(shared_state->request_game_option_name, sizeof(shared_state->request_game_option_name))))) {
			const size_t name_length = strnlen(shared_state->request_game_option_name, sizeof(shared_state->request_game_option_name));
			const std::string_view name(shared_state->request_game_option_name, name_length);
			const bool client_setting = IsSupportedNativeClientSettingName(name);
			const SettingDesc *setting = client_setting && name_length > 0 && name_length < sizeof(shared_state->request_game_option_name)
				? GetSettingFromName(name) : nullptr;
			if (setting != nullptr && setting->IsIntSetting() && !setting->flags.Test(SettingFlag::PerCompany) && setting->IsEditable()) {
				const IntSettingDesc *integer = setting->AsIntSetting();
				const auto [minimum, maximum] = integer->GetRange();
				if (maximum <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) &&
					shared_state->request_x >= minimum && static_cast<int64_t>(shared_state->request_x) <= static_cast<int64_t>(maximum)) {
					integer->ChangeValue(&_settings_client, shared_state->request_x);
					if (integer->Read(&_settings_client) == shared_state->request_x) {
						shared_state->command_result = 1;
						CopyNativeGameOptions();
						CopyNativeStringGameOptions();
					} else {
					shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
					}
				} else {
					shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
				}
			} else {
				shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			}
		} else if (_networking && !(shared_state->request_argument == 4 &&
			IsSupportedNativeCompanySetting(std::string_view(shared_state->request_game_option_name,
				strnlen(shared_state->request_game_option_name, sizeof(shared_state->request_game_option_name)))) &&
			Company::IsValidID(_local_company) && _game_mode != GameMode::Menu)) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else if (shared_state->request_argument == 1 && shared_state->request_x >= 0 && shared_state->request_x <= 2) {
			const SettingDesc *setting = GetSettingFromName("difficulty.vehicle_breakdowns");
			if (setting != nullptr && setting->IsIntSetting() && setting->IsEditable() && SetSettingValue(setting->AsIntSetting(), shared_state->request_x)) {
				shared_state->command_result = 1;
			} else {
				shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			}
		} else if (shared_state->request_argument == 2 && (shared_state->request_x == 0 || shared_state->request_x == 1)) {
			const SettingDesc *setting = GetSettingFromName("economy.inflation");
			if (setting != nullptr && setting->IsIntSetting() && setting->IsEditable() && SetSettingValue(setting->AsIntSetting(), shared_state->request_x)) {
				shared_state->command_result = 1;
			} else {
				shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			}
		} else if (shared_state->request_argument == 3 && (shared_state->request_x == 0 || shared_state->request_x == 1)) {
			const SettingDesc *setting = GetSettingFromName("difficulty.disasters");
			if (setting != nullptr && setting->IsIntSetting() && setting->IsEditable() && SetSettingValue(setting->AsIntSetting(), shared_state->request_x)) {
				shared_state->command_result = 1;
			} else {
				shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			}
		} else if (shared_state->request_argument == 4) {
			const size_t name_length = strnlen(shared_state->request_game_option_name, sizeof(shared_state->request_game_option_name));
			const std::string_view name(shared_state->request_game_option_name, name_length);
			const bool supported_name = IsSupportedNativeGameOptionName(name) && !IsSupportedNativeClientSettingName(name);
			const SettingDesc *setting = name_length > 0 && name_length < sizeof(shared_state->request_game_option_name) && supported_name
				? GetSettingFromName(name) : nullptr;
			if (setting != nullptr && setting->IsIntSetting() && setting->IsEditable() &&
				(!setting->flags.Test(SettingFlag::PerCompany) || _game_mode == GameMode::Menu ||
				(Company::IsValidID(_local_company) && _game_mode != GameMode::Menu))) {
				const auto *integer = setting->AsIntSetting();
				const auto [minimum, maximum] = integer->GetRange();
				if (maximum <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) &&
					shared_state->request_x >= minimum && static_cast<int64_t>(shared_state->request_x) <= static_cast<int64_t>(maximum) &&
					SetSettingValue(integer, shared_state->request_x)) {
					shared_state->command_result = 1;
					CopyNativeGameOptions();
					CopyNativeStringGameOptions();
				} else {
					shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
				}
			} else {
				shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			}
		} else {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::RegionSnapshot) {
		PublishRegion(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::FleetSnapshot) {
		PublishRegion(request_sequence, true);
	} else if (kind == Ttd3dBridge::RequestKind::MapOverview) {
		PublishMapOverview(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuildSingleRail) {
		ProcessSingleRailCommand(request_sequence, false);
	} else if (kind == Ttd3dBridge::RequestKind::RemoveSingleRail) {
		ProcessSingleRailCommand(request_sequence, true);
	} else if (kind == Ttd3dBridge::RequestKind::BuildSingleRoad) {
		ProcessSingleRoadCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::RemoveSingleRoad) {
		ProcessRemoveSingleRoadCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuildRailLine) {
		ProcessRailLineCommand(request_sequence, false);
	} else if (kind == Ttd3dBridge::RequestKind::RemoveRailLine) {
		ProcessRailLineCommand(request_sequence, true);
	} else if (kind == Ttd3dBridge::RequestKind::BuildSignal) {
		ProcessSignalCommand(request_sequence, false);
	} else if (kind == Ttd3dBridge::RequestKind::RemoveSignal) {
		ProcessSignalCommand(request_sequence, true);
	} else if (kind == Ttd3dBridge::RequestKind::BuildSignalLine) {
		ProcessSignalTrackCommand(request_sequence, false);
	} else if (kind == Ttd3dBridge::RequestKind::RemoveSignalLine) {
		ProcessSignalTrackCommand(request_sequence, true);
	} else if (kind == Ttd3dBridge::RequestKind::BuildRailStation) {
		ProcessRailStationCommand(request_sequence, false);
	} else if (kind == Ttd3dBridge::RequestKind::RemoveRailStation) {
		ProcessRailStationCommand(request_sequence, true);
	} else if (kind == Ttd3dBridge::RequestKind::BuildRailDepot) {
		ProcessBuildRailDepotCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuildRailWaypoint) {
		ProcessBuildRailWaypointCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::RemoveRailWaypoint) {
		ProcessRemoveRailWaypointCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::QueryRailWaypointCost) {
		ProcessBuildRailWaypointCommand(request_sequence, true);
	} else if (kind == Ttd3dBridge::RequestKind::ConvertRailArea) {
		ProcessConvertRailAreaCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ConvertRoadArea) {
		ProcessConvertRoadAreaCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::QueryConvertRailCost) {
		ProcessConvertRailAreaCommand(request_sequence, true);
	} else if (kind == Ttd3dBridge::RequestKind::QueryConvertRoadCost) {
		ProcessConvertRoadAreaCommand(request_sequence, true);
	} else if (kind == Ttd3dBridge::RequestKind::BuildTunnel) {
		ProcessBuildTunnelCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuildBridge) {
		ProcessBuildBridgeCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::FoundTown) {
		ProcessFoundTownCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuildEditorIndustry) {
		ProcessBuildEditorIndustryCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuildEditorObject) {
		ProcessBuildEditorObjectCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::QueryBridgeSpec) {
		ProcessQueryBridgeSpec(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuyTrain) {
		ProcessBuyTrainCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::MoveRailVehicle) {
		ProcessMoveRailVehicleCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SellTrainVehicle) {
		ProcessSellTrainVehicleCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::CloneVehicle) {
		ProcessCloneVehicleCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::InsertStationOrder) {
		ProcessInsertStationOrderCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::InsertConditionalOrder) {
		ProcessInsertConditionalOrderCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::InsertNearestDepotOrder) {
		ProcessInsertNearestDepotOrderCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::StartStopVehicle) {
		ProcessStartStopVehicleCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::CreateGroup ||
		kind == Ttd3dBridge::RequestKind::RenameGroup ||
		kind == Ttd3dBridge::RequestKind::DeleteGroup ||
		kind == Ttd3dBridge::RequestKind::AssignVehicleGroup ||
		kind == Ttd3dBridge::RequestKind::SetAutoreplace ||
		kind == Ttd3dBridge::RequestKind::SetGroupFlag ||
		kind == Ttd3dBridge::RequestKind::SetGroupParent) {
		ProcessVehicleGroupCommand(request_sequence, kind);
	} else if (kind == Ttd3dBridge::RequestKind::ReverseTrain) {
		ProcessReverseTrainCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SendTrainToDepot) {
		ProcessSendTrainToDepotCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::RenameVehicle) {
		ProcessRenameVehicleCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::RenameCompany) {
		ProcessRenameCompanyIdentityCommand(request_sequence, false);
	} else if (kind == Ttd3dBridge::RequestKind::RenamePresident) {
		ProcessRenameCompanyIdentityCommand(request_sequence, true);
	} else if (kind == Ttd3dBridge::RequestKind::ClearVehicleOrders) {
		ProcessClearVehicleOrdersCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::MoveVehicleOrder) {
		ProcessMoveVehicleOrderCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::DeleteVehicleOrder) {
		ProcessDeleteVehicleOrderCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SkipToVehicleOrder) {
		ProcessSkipToVehicleOrderCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ModifyVehicleOrder) {
		ProcessModifyVehicleOrderCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ChangeVehicleTimetable) {
		ProcessChangeVehicleTimetableCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BulkChangeVehicleTimetable) {
		ProcessBulkChangeVehicleTimetableCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SetVehicleTimetableAutofill) {
		ProcessSetVehicleTimetableAutofillCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SetVehicleOnTime) {
		ProcessSetVehicleOnTimeCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SetTimetableStart) {
		ProcessSetTimetableStartCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SetVehicleOrderRefit) {
		ProcessSetVehicleOrderRefitCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuildRoadDepot) {
		ProcessBuildRoadDepotCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuyRoadVehicle) {
		ProcessBuyRoadVehicleCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuildRoadStop) {
		ProcessBuildRoadStopCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuildDock || kind == Ttd3dBridge::RequestKind::BuildShipDepot || kind == Ttd3dBridge::RequestKind::BuyShip) {
		ProcessShipCommand(request_sequence, kind);
	} else if (kind == Ttd3dBridge::RequestKind::SellRoadVehicle) {
		ProcessSellRoadVehicleCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SellShip) {
		ProcessSellShipCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SellAircraft) {
		ProcessSellAircraftCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::RefitVehicle) {
		ProcessRefitVehicleCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ListRefitOptions) {
		ProcessListRefitOptions(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ListAutoReplaceCandidates) {
		ProcessListAutoReplaceCandidates(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ReplaceVehicle) {
		ProcessReplaceVehicleCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ReplaceDepotVehicles) {
		ProcessReplaceDepotVehiclesCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ListEntities) {
		ProcessListEntities(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::QueryRailStationJoinCandidates) {
		ProcessQueryRailStationJoinCandidates(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::QueryTownDetail) {
		ProcessQueryTownDetail(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::QueryIndustryDetail) {
		ProcessQueryIndustryDetail(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::DoTownAction) {
		ProcessDoTownActionCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::RenameTown) {
		ProcessRenameTownCommand(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ExpandTown || kind == Ttd3dBridge::RequestKind::DeleteTown) {
		ProcessTownEditorCommand(request_sequence, kind);
	} else if (kind == Ttd3dBridge::RequestKind::ListObjectSpecs) {
		CopyNativeObjectSpecs(static_cast<uint32_t>(std::max(shared_state->request_x, 0)),
			std::clamp(shared_state->request_argument, 1u, Ttd3dBridge::MAX_OBJECT_SPECS));
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::ObjectCatalogReady);
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ListNewGRFs) {
		ProcessListNewGRFs(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ModifyNewGRFs) {
		ProcessModifyNewGRFs(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ListNewGRFParameters) {
		ProcessListNewGRFParameters(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::RefreshNewGRFContent) {
		ProcessRefreshNewGRFContent(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ListNewGRFContent) {
		ProcessListNewGRFContent(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SelectNewGRFContent) {
		ProcessSelectNewGRFContent(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::DownloadNewGRFContent) {
		ProcessDownloadNewGRFContent(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::CancelNewGRFContentDownload) {
		ProcessCancelNewGRFContentDownload(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SearchMultiplayerServers) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		const uint32_t source = shared_state->request_argument;
		if (source <= static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSource::LAN) &&
			multiplayer_server_search_state != static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSearchState::Searching)) {
			if (++multiplayer_server_generation == 0) ++multiplayer_server_generation;
			multiplayer_server_source = source;
			multiplayer_server_next_refresh = {};
			multiplayer_server_search_state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSearchState::Searching);
			shared_state->multiplayer_server_generation = multiplayer_server_generation;
			if (source == static_cast<uint32_t>(Ttd3dBridge::MultiplayerServerSource::Internet)) {
				_network_coordinator_client.GetListing(multiplayer_server_generation);
			} else {
				NetworkUDPSearchGame(multiplayer_server_generation);
			}
			CopyMultiplayerServerPage(0, Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS);
			shared_state->command_result = 1;
			shared_state->command_error = INVALID_STRING_ID.base();
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::QueryMultiplayerServers) {
		const int32_t requested_offset = shared_state->request_x;
		const uint32_t requested_limit = shared_state->request_width;
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (shared_state->request_y >= 0 && static_cast<uint32_t>(shared_state->request_y) == multiplayer_server_generation &&
			requested_offset >= 0 && static_cast<uint64_t>(requested_offset) <= _network_game_list.size() &&
			requested_limit > 0 &&
			requested_limit <= Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS) {
			CopyMultiplayerServerPage(static_cast<uint32_t>(requested_offset), requested_limit);
			shared_state->command_result = 1;
			shared_state->command_error = INVALID_STRING_ID.base();
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::RefreshMultiplayerServer) {
		const int32_t requested_offset = shared_state->request_x;
		const uint32_t requested_limit = shared_state->request_width;
		const char *address_end = std::find(shared_state->request_filename,
			shared_state->request_filename + sizeof(shared_state->request_filename), '\0');
		const size_t address_length = static_cast<size_t>(address_end - shared_state->request_filename);
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (!_networking && !_network_dedicated && _network_available && requested_offset >= 0 &&
			static_cast<uint64_t>(requested_offset) <= _network_game_list.size() && requested_limit > 0 &&
			requested_limit <= Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS && address_length > 0 &&
			address_length < Ttd3dBridge::MAX_MULTIPLAYER_SERVER_QUERY_ADDRESS_BYTES) {
			NetworkQueryServer(std::string_view(shared_state->request_filename, address_length));
			/* Publish refreshing=true immediately; the normal OpenTTD query callback will update it on completion. */
			CopyMultiplayerServerPage(static_cast<uint32_t>(requested_offset), requested_limit);
			shared_state->command_result = 1;
			shared_state->command_error = INVALID_STRING_ID.base();
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ConnectMultiplayer) {
		ClearMultiplayerChatHistory();
		if (++multiplayer_attempt_id == 0) ++multiplayer_attempt_id;
		TTD3DBridge::CancelMultiplayerPasswordRequest();
		ClearMultiplayerFailure();
		multiplayer_connect_pending = !_networking;
		PopulateMultiplayerStatus();
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		const char *address_end = std::find(shared_state->request_filename,
			shared_state->request_filename + sizeof(shared_state->request_filename), '\0');
		const size_t address_length = static_cast<size_t>(address_end - shared_state->request_filename);
		const char *password_end = std::find(shared_state->request_game_option_name,
			shared_state->request_game_option_name + sizeof(shared_state->request_game_option_name), '\0');
		const size_t password_length = static_cast<size_t>(password_end - shared_state->request_game_option_name);
		std::string password(shared_state->request_game_option_name, password_length);
		std::memset(shared_state->request_game_option_name, 0, sizeof(shared_state->request_game_option_name));
		const char *client_name_end = std::find(shared_state->request_network_client_name,
			shared_state->request_network_client_name + sizeof(shared_state->request_network_client_name), '\0');
		const size_t client_name_length = static_cast<size_t>(client_name_end - shared_state->request_network_client_name);
		if (!_networking && address_length > 0 && address_length < sizeof(shared_state->request_filename) &&
			password_length < sizeof(shared_state->request_game_option_name) && client_name_length > 0 &&
			client_name_length < sizeof(shared_state->request_network_client_name)) {
			std::string client_name(shared_state->request_network_client_name, client_name_length);
			const SettingDesc *client_name_setting = GetSettingFromName("network.client_name");
			if (!NetworkValidateClientName(client_name) || client_name_setting == nullptr || !client_name_setting->IsStringSetting()) {
				NotifyMultiplayerFailure(multiplayer_attempt_id, static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::ServerRejected));
				PublishCommandResponse(request_sequence);
				return;
			}
			const std::string validated_client_name = client_name;
			client_name_setting->AsStringSetting()->ChangeValue(&_settings_client, std::move(client_name));
			if (client_name_setting->AsStringSetting()->Read(&_settings_client) != validated_client_name) {
				NotifyMultiplayerFailure(multiplayer_attempt_id, static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::ServerRejected));
				PublishCommandResponse(request_sequence);
				return;
			}
			const CompanyID join_as = (shared_state->request_argument & 1u) != 0 ? COMPANY_SPECTATOR : COMPANY_NEW_COMPANY;
			if (NetworkClientConnectGame(std::string_view(shared_state->request_filename, address_length), join_as, password, multiplayer_attempt_id)) {
				multiplayer_connect_pending = true;
				shared_state->command_result = 1;
				shared_state->command_error = INVALID_STRING_ID.base();
			}
		} else if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		}
		if (shared_state->command_result == 0 && !_networking &&
			multiplayer_error_latched == static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::None)) {
			NotifyMultiplayerFailure(multiplayer_attempt_id, static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::ConnectionFailed));
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SubmitMultiplayerPassword) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		const char *password_end = std::find(shared_state->request_game_option_name,
			shared_state->request_game_option_name + sizeof(shared_state->request_game_option_name), '\0');
		const size_t password_length = static_cast<size_t>(password_end - shared_state->request_game_option_name);
		if (password_length > 0 && password_length < sizeof(shared_state->request_game_option_name)) {
			const std::string password(shared_state->request_game_option_name, password_length);
			std::memset(shared_state->request_game_option_name, 0, sizeof(shared_state->request_game_option_name));
			if (TTD3DBridge::SubmitMultiplayerPassword(password)) {
				shared_state->command_result = 1;
				shared_state->command_error = INVALID_STRING_ID.base();
			}
		} else {
			std::memset(shared_state->request_game_option_name, 0, sizeof(shared_state->request_game_option_name));
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::MoveMultiplayerCompany ||
		kind == Ttd3dBridge::RequestKind::CreateMultiplayerCompany ||
		kind == Ttd3dBridge::RequestKind::SendMultiplayerChat) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		const NetworkClientInfo *own_client = _networking ? NetworkClientInfo::GetByClientID(_network_own_client_id) : nullptr;
		if (!_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else if (own_client == nullptr || (!_network_server && !ClientNetworkGameSocketHandler::IsConnected())) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else if (kind == Ttd3dBridge::RequestKind::MoveMultiplayerCompany) {
			const uint32_t requested_company = shared_state->request_argument;
			auto move_local_client = [&](CompanyID company_id) {
				if (_network_server) {
					/* The host has no client socket to send a move request through. Match the native
					 * company-list UI and move the local server client directly instead. */
					if (_network_dedicated || own_client->client_playas == company_id) return false;
					NetworkServerDoMove(ClientID::Server, company_id);
					return own_client->client_playas == company_id;
				}
				NetworkClientRequestMove(company_id);
				return true; // The connected client request is asynchronous; the native snapshot confirms it later.
			};
			if (_network_server && _network_dedicated) {
				shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
			} else if (requested_company == 0xFFu) {
				if (move_local_client(COMPANY_SPECTATOR)) {
					shared_state->command_result = 1;
					shared_state->command_error = INVALID_STRING_ID.base();
				}
			} else if (requested_company < MAX_COMPANIES) {
				const CompanyID company_id = static_cast<CompanyID>(requested_company);
				const Company *company = Company::GetIfValid(company_id);
				if (company != nullptr && company_id != own_client->client_playas && !company->is_ai &&
					own_client->CanJoinCompany(company_id) && move_local_client(company_id)) {
					shared_state->command_result = 1;
					shared_state->command_error = INVALID_STRING_ID.base();
				}
			}
		} else if (kind == Ttd3dBridge::RequestKind::CreateMultiplayerCompany) {
			if (own_client->client_playas == COMPANY_SPECTATOR && !NetworkMaxCompaniesReached()) {
				Command<Commands::CompanyControl>::Post(CompanyCtrlAction::New, CompanyID::Invalid(), CompanyRemoveReason::None, _network_own_client_id);
				shared_state->command_result = 1;
				shared_state->command_error = INVALID_STRING_ID.base();
			}
		} else {
			const uint32_t destination_type = shared_state->request_argument;
			const uint32_t destination = shared_state->request_width;
			const char *message_end = std::find(shared_state->request_multiplayer_chat,
				shared_state->request_multiplayer_chat + sizeof(shared_state->request_multiplayer_chat), '\0');
			const size_t message_length = static_cast<size_t>(message_end - shared_state->request_multiplayer_chat);
			const bool type_valid = destination_type <= Ttd3dBridge::MULTIPLAYER_CHAT_DESTINATION_CLIENT;
			const bool destination_valid = destination_type == Ttd3dBridge::MULTIPLAYER_CHAT_DESTINATION_BROADCAST
				? destination == 0
				: destination_type == Ttd3dBridge::MULTIPLAYER_CHAT_DESTINATION_TEAM
					? destination < MAX_COMPANIES && Company::IsValidID(static_cast<CompanyID>(destination))
				: destination <= static_cast<uint32_t>(std::numeric_limits<int>::max()) &&
					NetworkClientInfo::GetByClientID(static_cast<ClientID>(destination)) != nullptr;
			if (message_length > 0 && message_length < sizeof(shared_state->request_multiplayer_chat) && type_valid && destination_valid) {
				const auto type = static_cast<NetworkChatDestinationType>(destination_type);
				const NetworkAction action = type == NetworkChatDestinationType::Broadcast ? NetworkAction::ChatBroadcast
					: type == NetworkChatDestinationType::Team ? NetworkAction::ChatTeam : NetworkAction::ChatClient;
				const std::string_view message(shared_state->request_multiplayer_chat, message_length);
				if (_network_server) {
					NetworkServerSendChat(action, type, static_cast<int>(destination), message, _network_own_client_id);
				} else {
					NetworkClientSendChat(action, type, static_cast<int>(destination), message);
				}
				shared_state->command_result = 1;
				shared_state->command_error = INVALID_STRING_ID.base();
			}
			std::memset(shared_state->request_multiplayer_chat, 0, sizeof(shared_state->request_multiplayer_chat));
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::DisconnectMultiplayer) {
		const bool was_connected_or_pending = _networking || multiplayer_connect_pending || multiplayer_reconnect_scheduled;
		ClearMultiplayerChatHistory();
		TTD3DBridge::CancelMultiplayerPasswordRequest();
		ClearMultiplayerFailure();
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		shared_state->command_result = was_connected_or_pending ? 1u : 0u;
		if (was_connected_or_pending) {
			/* Cancel OpenTTD's pending server-reboot retry when Unreal requests disconnect. */
			_network_reconnect = 0;
			NetworkDisconnect();
		}
		shared_state->multiplayer.state = static_cast<uint32_t>(Ttd3dBridge::MultiplayerJoinState::Disconnected);
		shared_state->multiplayer.error = static_cast<uint32_t>(Ttd3dBridge::MultiplayerError::None);
		shared_state->multiplayer.waiting_clients = 0;
		shared_state->multiplayer.bytes_received = 0;
		shared_state->multiplayer.bytes_total = 0;
		shared_state->multiplayer.attempt_id = multiplayer_attempt_id;
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BuildAirport || kind == Ttd3dBridge::RequestKind::BuyAircraft) {
		ProcessAirCommand(request_sequence, kind);
	} else if (kind == Ttd3dBridge::RequestKind::SetPaused) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
			std::atomic_ref<int32_t>(shared_state->response_sequence).store(request_sequence, std::memory_order_release);
		} else {
			const bool pause = shared_state->request_argument != 0;
			shared_state->command_cost = 0;
			shared_state->command_error = INVALID_STRING_ID.base();
			shared_state->command_extra_error = INVALID_STRING_ID.base();
			active_command_sequence = request_sequence;
			const bool posted = Command<Commands::Pause>::Post(&TTD3DBridge::OnCommandComplete, PauseMode::Normal, pause);
			if (active_command_sequence != request_sequence) return; // Synchronous completion.
			if (posted) return;
			active_command_sequence = 0;
			shared_state->command_result = 0;
			PublishCommandResponse(request_sequence);
		}
	} else if (kind == Ttd3dBridge::RequestKind::SetFastForward) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else {
			const bool enable = shared_state->request_argument != 0;
			if (enable != (_game_speed != 100)) ChangeGameSpeed(enable);
			shared_state->command_result = 1;
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::QuickSave) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::SAVE_LOAD_FAILED;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else if (SaveOrLoad(GetBridgeInstance().suffix.empty() ? QUICK_SAVE_NAME : std::string_view(GetBridgeInstance().quick_save),
				SaveLoadOperation::Save, DetailedFileType::GameFile,
				GetBridgeInstance().suffix.empty() ? Subdirectory::Save : Subdirectory::None, false) == SaveLoadResult::Ok) {
			shared_state->command_result = 1;
			shared_state->command_error = INVALID_STRING_ID.base();
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::QuickLoad) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::SAVE_LOAD_FAILED;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else if (const auto &instance = GetBridgeInstance(); !instance.suffix.empty()) {
			/* Never use the last browsed directory for an isolated quick load. */
			if (FileExists(instance.quick_save)) {
				_file_to_saveload.SetMode(FIOS_TYPE_FILE, SaveLoadOperation::Load);
				_file_to_saveload.name = instance.quick_save;
				_switch_mode = SwitchMode::LoadGame;
				shared_state->command_result = 1;
				shared_state->command_error = INVALID_STRING_ID.base();
				active_load_sequence = request_sequence;
			}
		} else {
			FileList savegames;
			savegames.BuildFileList(AbstractFileType::Savegame, SaveLoadOperation::Load, false);
			if (const FiosItem *item = savegames.FindItem(QUICK_SAVE_NAME)) {
				_file_to_saveload.Set(*item);
				_switch_mode = SwitchMode::LoadGame;
				shared_state->command_result = 1;
				shared_state->command_error = INVALID_STRING_ID.base();
				active_load_sequence = request_sequence;
			}
		}
		if (active_load_sequence != request_sequence) PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::StartScenarioEditor) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else if (shared_state->request_x < MIN_MAP_SIZE_BITS || shared_state->request_x > MAX_MAP_SIZE_BITS ||
			shared_state->request_y < MIN_MAP_SIZE_BITS || shared_state->request_y > MAX_MAP_SIZE_BITS ||
			shared_state->new_game_settings.landscape > to_underlying(LandscapeType::Toyland) ||
			shared_state->new_game_settings.land_generator > LG_TERRAGENESIS ||
			shared_state->new_game_settings.tgen_smoothness > TGEN_SMOOTHNESS_VERY_ROUGH ||
			shared_state->new_game_settings.variety > 5 ||
			shared_state->new_game_settings.starting_year < 0 || shared_state->new_game_settings.starting_year > CalendarTime::MAX_YEAR.base() ||
			/* request_width is unsigned in the shared ABI; reject a signed-negative wire encoding before narrowing. */
			(shared_state->request_width & 0x80000000u) != 0 ||
			shared_state->request_width > (_settings_newgame.construction.map_height_limit == 0
				? MAX_MAP_HEIGHT_LIMIT : _settings_newgame.construction.map_height_limit) || shared_state->request_argument > 1) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		} else {
			_settings_newgame.game_creation.map_x = static_cast<uint8_t>(shared_state->request_x);
			_settings_newgame.game_creation.map_y = static_cast<uint8_t>(shared_state->request_y);
			_settings_newgame.game_creation.landscape = static_cast<LandscapeType>(shared_state->new_game_settings.landscape);
			_settings_newgame.game_creation.land_generator = shared_state->new_game_settings.land_generator;
			_settings_newgame.game_creation.tgen_smoothness = shared_state->new_game_settings.tgen_smoothness;
			_settings_newgame.game_creation.variety = shared_state->new_game_settings.variety;
			_settings_newgame.game_creation.starting_year = TimerGameCalendar::Year(shared_state->new_game_settings.starting_year);
			_settings_newgame.game_creation.se_flat_world_height = static_cast<uint8_t>(shared_state->request_width);
			/* Scenario editor creation uses OpenTTD's own settings handoff before allocation. */
			MakeNewgameSettingsLive();
			TTD3DSetScenarioEditorRandomLand(shared_state->request_argument == 1);
			_switch_mode = SwitchMode::Editor;
			shared_state->command_result = 1;
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::StartNewGame ||
		kind == Ttd3dBridge::RequestKind::StartHostedNewGame) {
		const bool start_as_server = kind == Ttd3dBridge::RequestKind::StartHostedNewGame;
		std::string host_name;
		std::string host_password;
		bool host_config_valid = true;
		if (start_as_server) {
			const char *name_end = std::find(shared_state->request_host_config.server_name,
				shared_state->request_host_config.server_name + sizeof(shared_state->request_host_config.server_name), '\0');
			const size_t name_length = static_cast<size_t>(name_end - shared_state->request_host_config.server_name);
			const char *password_end = std::find(shared_state->request_host_password,
				shared_state->request_host_password + sizeof(shared_state->request_host_password), '\0');
			const size_t password_length = static_cast<size_t>(password_end - shared_state->request_host_password);
			if (name_length < sizeof(shared_state->request_host_config.server_name)) {
				host_name.assign(shared_state->request_host_config.server_name, name_length);
				StrTrimInPlace(host_name);
				if (host_name.empty() || !NetworkValidateServerName(host_name)) host_config_valid = false;
			} else {
				host_config_valid = false;
			}
			if (password_length < sizeof(shared_state->request_host_password)) {
				host_password.assign(shared_state->request_host_password, password_length);
				if (host_password == "*") host_password.clear(); // Match OpenTTD's password setting convention.
				for (unsigned char ch : host_password) {
					if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))) {
						host_config_valid = false;
						break;
					}
				}
			} else {
				host_config_valid = false;
			}
			std::memset(shared_state->request_host_password, 0, sizeof(shared_state->request_host_password));
			host_config_valid = host_config_valid && !host_name.empty() && host_name.size() < NETWORK_NAME_LENGTH &&
				password_length < NETWORK_PASSWORD_LENGTH &&
				shared_state->request_host_config.visibility <= to_underlying(ServerGameType::InviteOnly) &&
				shared_state->request_host_config.max_clients >= 2 && shared_state->request_host_config.max_clients <= MAX_CLIENTS &&
				shared_state->request_host_config.max_companies >= 1 && shared_state->request_host_config.max_companies <= MAX_COMPANIES;
		}
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else if (start_as_server && (!host_config_valid || _network_dedicated)) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		} else if (shared_state->request_x < MIN_MAP_SIZE_BITS || shared_state->request_x > MAX_MAP_SIZE_BITS ||
			shared_state->request_y < MIN_MAP_SIZE_BITS || shared_state->request_y > MAX_MAP_SIZE_BITS ||
			shared_state->new_game_settings.landscape >= NUM_LANDSCAPE ||
			shared_state->new_game_settings.land_generator > LG_TERRAGENESIS ||
			shared_state->new_game_settings.tgen_smoothness > TGEN_SMOOTHNESS_VERY_ROUGH ||
			shared_state->new_game_settings.variety > 3 ||
			shared_state->new_game_settings.number_towns > CUSTOM_TOWN_NUMBER_DIFFICULTY ||
			shared_state->new_game_settings.industry_density > to_underlying(IndustryDensity::Custom) ||
			shared_state->new_game_settings.average_height > to_underlying(GenworldAverageHeight::Plateaus) ||
			shared_state->new_game_settings.amount_of_rivers > 3 ||
			shared_state->new_game_settings.terrain_type > to_underlying(GenworldMaxHeight::Custom) ||
			shared_state->new_game_settings.sea_lakes > CUSTOM_SEA_LEVEL_NUMBER_DIFFICULTY ||
			shared_state->new_game_settings.custom_town_number < 1 || shared_state->new_game_settings.custom_town_number > CUSTOM_TOWN_MAX_NUMBER ||
			shared_state->new_game_settings.custom_industry_number < 1 || shared_state->new_game_settings.custom_industry_number > IndustryPool::MAX_SIZE ||
			shared_state->new_game_settings.custom_terrain_type < MIN_CUSTOM_TERRAIN_TYPE || shared_state->new_game_settings.custom_terrain_type > MAX_MAP_HEIGHT_LIMIT ||
			shared_state->new_game_settings.custom_sea_level < CUSTOM_SEA_LEVEL_MIN_PERCENTAGE || shared_state->new_game_settings.custom_sea_level > CUSTOM_SEA_LEVEL_MAX_PERCENTAGE ||
			shared_state->new_game_settings.starting_year < CalendarTime::MIN_YEAR.base() ||
			shared_state->new_game_settings.starting_year > CalendarTime::MAX_YEAR.base() ||
			shared_state->new_game_settings.snow_coverage > 100 || shared_state->new_game_settings.desert_coverage > 100 ||
			shared_state->new_game_settings.water_borders > 31 || shared_state->new_game_settings.water_border_preset > to_underlying(BorderFlagPresets::InfiniteWater) ||
			shared_state->new_game_settings.freeform_edges > 1 ||
			(shared_state->new_game_settings.water_border_preset == to_underlying(BorderFlagPresets::Random) &&
				(shared_state->new_game_settings.water_borders != (1u << to_underlying(BorderFlag::Random)) || shared_state->new_game_settings.freeform_edges != 1)) ||
			(shared_state->new_game_settings.water_border_preset == to_underlying(BorderFlagPresets::Manual) &&
				(shared_state->new_game_settings.water_borders > 15 || shared_state->new_game_settings.freeform_edges != 1)) ||
			(shared_state->new_game_settings.water_border_preset == to_underlying(BorderFlagPresets::InfiniteWater) &&
				(shared_state->new_game_settings.water_borders != 15 || shared_state->new_game_settings.freeform_edges != 0))) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		} else {
			/* Set selected creation options, then use OpenTTD's normal random-game path. */
			_settings_newgame.game_creation.map_x = static_cast<uint8_t>(shared_state->request_x);
			_settings_newgame.game_creation.map_y = static_cast<uint8_t>(shared_state->request_y);
			const Ttd3dBridge::NewGameSettingsRecord &options = shared_state->new_game_settings;
			_settings_newgame.game_creation.landscape = static_cast<LandscapeType>(options.landscape);
			_settings_newgame.game_creation.land_generator = options.land_generator;
			_settings_newgame.game_creation.tgen_smoothness = options.tgen_smoothness;
			_settings_newgame.game_creation.variety = options.variety;
			_settings_newgame.difficulty.number_towns = options.number_towns;
			_settings_newgame.difficulty.industry_density = static_cast<IndustryDensity>(options.industry_density);
			_settings_newgame.game_creation.amount_of_rivers = options.amount_of_rivers;
			_settings_newgame.game_creation.average_height = static_cast<GenworldAverageHeight>(options.average_height);
			_settings_newgame.difficulty.terrain_type = static_cast<GenworldMaxHeight>(options.terrain_type);
			_settings_newgame.difficulty.quantity_sea_lakes = options.sea_lakes;
			_settings_newgame.game_creation.custom_town_number = options.custom_town_number;
			_settings_newgame.game_creation.custom_industry_number = options.custom_industry_number;
			_settings_newgame.game_creation.custom_terrain_type = options.custom_terrain_type;
			_settings_newgame.game_creation.custom_sea_level = options.custom_sea_level;
			_settings_newgame.game_creation.generation_seed = options.generation_seed;
			_settings_newgame.game_creation.starting_year = TimerGameCalendar::Year(options.starting_year);
			_settings_newgame.game_creation.snow_coverage = options.snow_coverage;
			_settings_newgame.game_creation.desert_coverage = options.desert_coverage;
			_settings_newgame.game_creation.water_borders = BorderFlags(static_cast<BorderFlags::BaseType>(options.water_borders));
			_settings_newgame.game_creation.water_border_presets = static_cast<BorderFlagPresets>(options.water_border_preset);
			_settings_newgame.construction.freeform_edges = options.freeform_edges != 0;
			/* MakeNewGame computes allocation dimensions before InitializeGame copies settings. */
			_settings_game.game_creation.map_x = _settings_newgame.game_creation.map_x;
			_settings_game.game_creation.map_y = _settings_newgame.game_creation.map_y;
			_settings_game.game_creation.landscape = _settings_newgame.game_creation.landscape;
			_settings_game.game_creation.land_generator = _settings_newgame.game_creation.land_generator;
			_settings_game.game_creation.tgen_smoothness = _settings_newgame.game_creation.tgen_smoothness;
			_settings_game.game_creation.variety = _settings_newgame.game_creation.variety;
			_settings_game.difficulty.number_towns = _settings_newgame.difficulty.number_towns;
			_settings_game.difficulty.industry_density = _settings_newgame.difficulty.industry_density;
			_settings_game.game_creation.amount_of_rivers = _settings_newgame.game_creation.amount_of_rivers;
			_settings_game.game_creation.average_height = _settings_newgame.game_creation.average_height;
			_settings_game.difficulty.terrain_type = _settings_newgame.difficulty.terrain_type;
			_settings_game.difficulty.quantity_sea_lakes = _settings_newgame.difficulty.quantity_sea_lakes;
			_settings_game.game_creation.custom_town_number = _settings_newgame.game_creation.custom_town_number;
			_settings_game.game_creation.custom_industry_number = _settings_newgame.game_creation.custom_industry_number;
			_settings_game.game_creation.custom_terrain_type = _settings_newgame.game_creation.custom_terrain_type;
			_settings_game.game_creation.custom_sea_level = _settings_newgame.game_creation.custom_sea_level;
			_settings_game.game_creation.generation_seed = options.generation_seed;
			_settings_game.game_creation.starting_year = _settings_newgame.game_creation.starting_year;
			_settings_game.game_creation.snow_coverage = _settings_newgame.game_creation.snow_coverage;
			_settings_game.game_creation.desert_coverage = _settings_newgame.game_creation.desert_coverage;
			_settings_game.game_creation.water_borders = _settings_newgame.game_creation.water_borders;
			_settings_game.game_creation.water_border_presets = _settings_newgame.game_creation.water_border_presets;
			_settings_game.construction.freeform_edges = _settings_newgame.construction.freeform_edges;
			if (start_as_server) {
				SetSettingValue(GetSettingFromName("network.server_name")->AsStringSetting(), std::move(host_name));
				SetSettingValue(GetSettingFromName("network.server_game_type")->AsIntSetting(), static_cast<int32_t>(shared_state->request_host_config.visibility));
				_settings_client.network.max_clients = static_cast<uint8_t>(shared_state->request_host_config.max_clients);
				_settings_client.network.max_companies = static_cast<uint8_t>(shared_state->request_host_config.max_companies);
				_settings_client.network.server_password = std::move(host_password);
				_is_network_server = true;
				shared_state->multiplayer_host_state = 1;
				shared_state->multiplayer_host_code_state = shared_state->request_host_config.visibility == to_underlying(ServerGameType::InviteOnly) ? 1 : 0;
				shared_state->multiplayer_host_visibility = static_cast<uint8_t>(shared_state->request_host_config.visibility);
				std::memset(shared_state->multiplayer_host_invite_code, 0, sizeof(shared_state->multiplayer_host_invite_code));
				std::memset(shared_state->multiplayer_host_error, 0, sizeof(shared_state->multiplayer_host_error));
				_network_server_invite_code.clear();
			}
			_switch_mode = SwitchMode::NewGame;
			shared_state->command_result = 1;
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::StopHostedGame) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_network_server && !_network_dedicated && _is_network_server) {
			/* SwitchToMode performs OpenTTD's native NetworkDisconnect and clears _is_network_server. */
			_switch_mode = SwitchMode::Menu;
			shared_state->command_result = 1;
			shared_state->command_error = INVALID_STRING_ID.base();
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ConfirmedQuit) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		/* The TTD3D confirmation is the user's quit confirmation. Apply OpenTTD's native exit-save policy. */
		HandleConfirmedExitGameRequest();
		shared_state->command_result = 1;
		shared_state->command_error = INVALID_STRING_ID.base();
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ReturnToMenu) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else {
			/* Let OpenTTD save/discard through its own exit flow, then restore the intro game. */
			_switch_mode = SwitchMode::Menu;
			shared_state->command_result = 1;
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::BrowseFileDirectory) {
		const char *name_end = std::find(shared_state->request_filename,
			shared_state->request_filename + sizeof(shared_state->request_filename), '\0');
		const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
		const uint32_t file_type = shared_state->request_argument;
		if (file_type <= 2 && name_length > 0 && name_length < sizeof(shared_state->request_filename)) {
			const auto requested_type = static_cast<AbstractFileType>(file_type + to_underlying(AbstractFileType::Savegame));
			FileList files;
			files.BuildFileList(requested_type, SaveLoadOperation::Load, true);
			const std::string_view requested_name(shared_state->request_filename, name_length);
			const auto found = std::find_if(files.begin(), files.end(), [&](const FiosItem &item) {
				return item.name == requested_name && (item.type.detailed == DetailedFileType::FiosParent ||
					item.type.detailed == DetailedFileType::FiosDirectory || item.type.detailed == DetailedFileType::FiosDrive);
			});
			if (found != files.end()) FiosBrowseTo(&*found);
			PublishSavegameList(request_sequence, file_type);
		} else {
			shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::InvalidRequest);
			std::atomic_ref<int32_t>(shared_state->response_sequence).store(request_sequence, std::memory_order_release);
		}
	} else if (kind == Ttd3dBridge::RequestKind::ListSavegames) {
		if (shared_state->request_argument <= 2 && shared_state->request_x >= 0) {
			PublishSavegameList(request_sequence, shared_state->request_argument);
		} else {
			shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::InvalidRequest);
			std::atomic_ref<int32_t>(shared_state->response_sequence).store(request_sequence, std::memory_order_release);
		}
	} else if (kind == Ttd3dBridge::RequestKind::PreviewScenario) {
		PublishScenarioPreview(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::CheckNamedLoad) {
		PublishFileLoadCheck(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::SaveNamed) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::SAVE_LOAD_FAILED;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
	const char *name_end = std::find(shared_state->request_filename, shared_state->request_filename + sizeof(shared_state->request_filename), '\0');
		const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
		const std::string_view name(shared_state->request_filename, name_length);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else if (IsSafeSaveName(name) && (shared_state->request_argument == 0 || shared_state->request_argument == 1 ||
			shared_state->request_argument == 0x100u || shared_state->request_argument == 0x101u ||
			shared_state->request_argument == 0x200u || shared_state->request_argument == 0x201u)) {
			const bool heightmap_save = shared_state->request_argument == 0x200u || shared_state->request_argument == 0x201u;
			const bool scenario_save = shared_state->request_argument == 0x100u || shared_state->request_argument == 0x101u;
			const bool confirm_overwrite = shared_state->request_argument == 1u || shared_state->request_argument == 0x101u || shared_state->request_argument == 0x201u;
			if (heightmap_save) {
				const char *directory_end = std::find(shared_state->request_file_directory,
					shared_state->request_file_directory + sizeof(shared_state->request_file_directory), '\0');
				const size_t directory_length = static_cast<size_t>(directory_end - shared_state->request_file_directory);
				const bool directory_matches = directory_length > 0 && directory_length < sizeof(shared_state->request_file_directory) &&
					FiosGetCurrentPath() == std::string_view(shared_state->request_file_directory, directory_length);
				if (_game_mode != GameMode::Editor || !directory_matches) {
					shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
				} else {
					const std::string save_path = FiosMakeHeightmapName(name);
					if (!confirm_overwrite && FileExists(save_path)) {
						shared_state->command_error = Ttd3dBridge::SAVE_OVERWRITE_CONFIRM_REQUIRED;
					} else {
						StartupEngines();
						if (MakeHeightmapScreenshot(save_path)) {
							shared_state->command_result = 1;
							shared_state->command_error = INVALID_STRING_ID.base();
						}
					}
				}
				PublishCommandResponse(request_sequence);
				return;
			}
			if (scenario_save && _game_mode != GameMode::Editor) {
				shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
				PublishCommandResponse(request_sequence);
				return;
			}
			std::string filename(name);
			bool has_extension = filename.size() >= 4;
			if (has_extension) {
				const size_t extension = filename.size() - 4;
				has_extension = std::tolower(static_cast<unsigned char>(filename[extension])) == '.' &&
					std::tolower(static_cast<unsigned char>(filename[extension + 1])) == 's' &&
					std::tolower(static_cast<unsigned char>(filename[extension + 2])) == (scenario_save ? 'c' : 'a') &&
					std::tolower(static_cast<unsigned char>(filename[extension + 3])) == (scenario_save ? 'n' : 'v');
			}
			if (!has_extension) filename += scenario_save ? ".scn" : ".sav";
			const AbstractFileType save_type = scenario_save ? AbstractFileType::Scenario : AbstractFileType::Savegame;
			FileList existing_savegames;
			existing_savegames.BuildFileList(save_type, SaveLoadOperation::Load, false);
			if (!confirm_overwrite && existing_savegames.FindItem(filename) != nullptr) {
				shared_state->command_error = Ttd3dBridge::SAVE_OVERWRITE_CONFIRM_REQUIRED;
			} else {
				std::string save_path = FiosGetCurrentPath();
				if (!save_path.empty() && save_path.back() != PATHSEPCHAR) save_path.push_back(PATHSEPCHAR);
				save_path += filename;
				if (SaveOrLoad(save_path, SaveLoadOperation::Save, DetailedFileType::GameFile,
					Subdirectory::None, false) == SaveLoadResult::Ok) {
				shared_state->command_result = 1;
				shared_state->command_error = INVALID_STRING_ID.base();
				}
			}
		}
		PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::LoadNamed) {
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = Ttd3dBridge::SAVE_LOAD_FAILED;
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		const char *name_end = std::find(shared_state->request_filename, shared_state->request_filename + sizeof(shared_state->request_filename), '\0');
		const size_t name_length = static_cast<size_t>(name_end - shared_state->request_filename);
		const std::string_view name(shared_state->request_filename, name_length);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
		} else if (!name.empty() && name.size() < Ttd3dBridge::MAX_SAVEGAME_NAME_BYTES &&
			(shared_state->request_argument <= 2 || shared_state->request_argument == 0x101u)) {
			const bool edit_scenario = shared_state->request_argument == 0x101u;
			const uint32_t file_type_argument = edit_scenario ? 1u : shared_state->request_argument;
			const AbstractFileType requested_type = static_cast<AbstractFileType>(file_type_argument + to_underlying(AbstractFileType::Savegame));
			FileList files;
			files.BuildFileList(requested_type, SaveLoadOperation::Load, false);
			const char *directory_end = std::find(shared_state->request_file_directory,
				shared_state->request_file_directory + sizeof(shared_state->request_file_directory), '\0');
			const size_t directory_length = static_cast<size_t>(directory_end - shared_state->request_file_directory);
			const bool directory_matches = directory_length > 0 && directory_length < sizeof(shared_state->request_file_directory) &&
				FiosGetCurrentPath() == std::string_view(shared_state->request_file_directory, directory_length);
			const FiosItem *found = nullptr;
			if (directory_matches) {
				for (const FiosItem &item : files) {
					if (item.name == name && item.type.abstract == requested_type &&
						item.type.detailed != DetailedFileType::FiosParent &&
						item.type.detailed != DetailedFileType::FiosDirectory &&
						item.type.detailed != DetailedFileType::FiosDrive) {
						found = &item;
						break;
					}
				}
			}
			if (found != nullptr && file_type_argument <= 1 &&
				found->type.detailed == DetailedFileType::GameFile) {
				_load_check_data.Clear();
				SaveOrLoad(found->name, SaveLoadOperation::Check, found->type.detailed, Subdirectory::None, false);
				const bool has_missing_grfs = _load_check_data.HasNewGrfs() &&
					_load_check_data.grf_compatibility == GRFListCompatibility::NotFound;
				const bool allowed = _load_check_data.checkable && !_load_check_data.HasErrors() && !has_missing_grfs;
				if (!allowed) {
					shared_state->command_error = Ttd3dBridge::SAVE_LOAD_FAILED;
					shared_state->command_extra_error = _load_check_data.error.base();
					if (has_missing_grfs) shared_state->command_extra_error = STR_NEWGRF_SETTINGS_NOT_FOUND.base();
					PublishCommandResponse(request_sequence);
					return;
				}
			} else if (found != nullptr && file_type_argument <= 1 &&
				found->type.detailed != DetailedFileType::OldGameFile) {
				found = nullptr;
			}
			if (const FiosItem *item = found; item != nullptr && item->type.abstract == requested_type) {
				if (requested_type == AbstractFileType::Heightmap) {
					const uint peak_limit = _settings_newgame.construction.map_height_limit == 0 ? MAX_MAP_HEIGHT_LIMIT : _settings_newgame.construction.map_height_limit;
					if (shared_state->request_x < MIN_MAP_SIZE_BITS || shared_state->request_x > MAX_MAP_SIZE_BITS ||
						shared_state->request_y < MIN_MAP_SIZE_BITS || shared_state->request_y > MAX_MAP_SIZE_BITS ||
						shared_state->request_width < MIN_HEIGHTMAP_HEIGHT || shared_state->request_width > static_cast<int32_t>(peak_limit) ||
						shared_state->request_height < HM_COUNTER_CLOCKWISE || shared_state->request_height > HM_CLOCKWISE) {
						PublishCommandResponse(request_sequence);
						return;
					}
					_settings_newgame.game_creation.map_x = shared_state->request_x;
					_settings_newgame.game_creation.map_y = shared_state->request_y;
					_settings_newgame.game_creation.heightmap_height = shared_state->request_width;
					_settings_newgame.game_creation.heightmap_rotation = shared_state->request_height;
					/* Match GenerateLandscapeWindow: make selected setup values live before StartHeightmap. */
					MakeNewgameSettingsLive();
					/* Match StartNewGame's pre-allocation map-size handoff in SwitchToMode. */
					_settings_game.game_creation.map_x = _settings_newgame.game_creation.map_x;
					_settings_game.game_creation.map_y = _settings_newgame.game_creation.map_y;
					_settings_game.game_creation.heightmap_height = _settings_newgame.game_creation.heightmap_height;
					_settings_game.game_creation.heightmap_rotation = _settings_newgame.game_creation.heightmap_rotation;
				}
				_file_to_saveload.Set(*item);
				_switch_mode = requested_type == AbstractFileType::Heightmap ? SwitchMode::StartHeightmap
					: (edit_scenario ? SwitchMode::LoadScenario : SwitchMode::LoadGame);
				shared_state->command_result = 1;
				shared_state->command_error = INVALID_STRING_ID.base();
				active_load_sequence = request_sequence;
			}
		}
		if (active_load_sequence != request_sequence) PublishCommandResponse(request_sequence);
	} else if (kind == Ttd3dBridge::RequestKind::ClearArea) {
		const int32_t start_x = shared_state->request_x;
		const int32_t start_y = shared_state->request_y;
		const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
		const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
			PublishCommandResponse(request_sequence);
		} else if (start_x >= 0 && start_y >= 0 && end_x >= 0 && end_y >= 0 &&
			static_cast<uint32_t>(start_x) < Map::SizeX() && static_cast<uint32_t>(start_y) < Map::SizeY() &&
			static_cast<uint32_t>(end_x) < Map::SizeX() && static_cast<uint32_t>(end_y) < Map::SizeY()) {
			const TileIndex start_tile = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
			const TileIndex end_tile = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
			const bool diagonal = shared_state->request_argument != 0;
			const CommandCost estimate = std::get<0>(Command<Commands::ClearArea>::Do(
				DoCommandFlag::QueryCost, end_tile, start_tile, diagonal));
			PostNativeCommand(request_sequence, estimate, [&](auto callback) {
				return Command<Commands::ClearArea>::Post(callback, end_tile, start_tile, diagonal);
			});
		} else {
			PublishCommandResponse(request_sequence);
		}
	} else if (kind == Ttd3dBridge::RequestKind::BuyLandArea) {
		const int32_t start_x = shared_state->request_x;
		const int32_t start_y = shared_state->request_y;
		const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
		const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
			PublishCommandResponse(request_sequence);
		} else if (start_x >= 0 && start_y >= 0 && end_x >= 0 && end_y >= 0 &&
			static_cast<uint32_t>(start_x) < Map::SizeX() && static_cast<uint32_t>(start_y) < Map::SizeY() &&
			static_cast<uint32_t>(end_x) < Map::SizeX() && static_cast<uint32_t>(end_y) < Map::SizeY()) {
			const TileIndex start_tile = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
			const TileIndex end_tile = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
			const bool diagonal = (shared_state->request_argument & 1u) != 0;
			const CommandCost estimate = Command<Commands::BuildObjectArea>::Do(
				DoCommandFlag::QueryCost, end_tile, start_tile, OBJECT_OWNED_LAND, 0, diagonal);
			if ((shared_state->request_argument & 2u) != 0) {
				shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
				SetCommandErrorText(estimate);
				if (estimate.Failed()) {
					shared_state->command_error = estimate.GetErrorMessage().base();
					shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
				} else {
					shared_state->command_result = 1;
				}
				PublishCommandResponse(request_sequence);
				return;
			}
			PostNativeCommand(request_sequence, estimate, [&](auto callback) {
				return Command<Commands::BuildObjectArea>::Post(callback, end_tile, start_tile, OBJECT_OWNED_LAND, 0, diagonal);
			});
		} else {
			PublishCommandResponse(request_sequence);
		}
	} else if (kind == Ttd3dBridge::RequestKind::PlantTreeArea) {
		const int32_t start_x = shared_state->request_x;
		const int32_t start_y = shared_state->request_y;
		const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
		const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
		const uint8_t tree_type = static_cast<uint8_t>(shared_state->request_argument & 0xFFu);
		const bool diagonal = (shared_state->request_argument & 0x100u) != 0;
		const bool quote_only = (shared_state->request_argument & 0x200u) != 0;
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
			PublishCommandResponse(request_sequence);
		} else if (start_x >= 0 && start_y >= 0 && end_x >= 0 && end_y >= 0 &&
			static_cast<uint32_t>(start_x) < Map::SizeX() && static_cast<uint32_t>(start_y) < Map::SizeY() &&
			static_cast<uint32_t>(end_x) < Map::SizeX() && static_cast<uint32_t>(end_y) < Map::SizeY()) {
			const TileIndex start_tile = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
			const TileIndex end_tile = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
			const CommandCost estimate = Command<Commands::PlantTree>::Do(
				DoCommandFlag::QueryCost, end_tile, start_tile, tree_type, diagonal);
			if (quote_only) {
				shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
				SetCommandErrorText(estimate);
				if (estimate.Failed()) {
					shared_state->command_error = estimate.GetErrorMessage().base();
					shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
				} else {
					shared_state->command_result = 1;
				}
				PublishCommandResponse(request_sequence);
			} else {
				PostNativeCommand(request_sequence, estimate, [&](auto callback) {
					return Command<Commands::PlantTree>::Post(callback, end_tile, start_tile, tree_type, diagonal);
				});
			}
		} else {
			PublishCommandResponse(request_sequence);
		}
	} else if (kind == Ttd3dBridge::RequestKind::BuildCanalLine) {
		const int32_t start_x = shared_state->request_x;
		const int32_t start_y = shared_state->request_y;
		const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
		const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
		const bool diagonal = (shared_state->request_argument & 1u) != 0;
		const bool quote_only = (shared_state->request_argument & 2u) != 0;
		const uint8_t water_kind = static_cast<uint8_t>((shared_state->request_argument >> 2) & 0x03u);
		const WaterClass water_class = water_kind == 0 ? WaterClass::Canal :
			water_kind == 1 ? WaterClass::Sea : water_kind == 2 ? WaterClass::River : WaterClass::Invalid;
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
			PublishCommandResponse(request_sequence);
		} else if (water_class != WaterClass::Invalid && start_x >= 0 && start_y >= 0 && end_x >= 0 && end_y >= 0 &&
			static_cast<uint32_t>(start_x) < Map::SizeX() && static_cast<uint32_t>(start_y) < Map::SizeY() &&
			static_cast<uint32_t>(end_x) < Map::SizeX() && static_cast<uint32_t>(end_y) < Map::SizeY()) {
			const TileIndex start_tile = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
			const TileIndex end_tile = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
			const CommandCost estimate = Command<Commands::BuildCanal>::Do(
				DoCommandFlag::QueryCost, end_tile, start_tile, water_class, diagonal);
			if (quote_only) {
				shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
				SetCommandErrorText(estimate);
				if (estimate.Failed()) {
					shared_state->command_error = estimate.GetErrorMessage().base();
					shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
				} else {
					shared_state->command_result = 1;
				}
				PublishCommandResponse(request_sequence);
			} else {
				PostNativeCommand(request_sequence, estimate, [&](auto callback) {
					return Command<Commands::BuildCanal>::Post(callback, end_tile, start_tile, water_class, diagonal);
				});
			}
		} else {
			PublishCommandResponse(request_sequence);
		}
	} else if (kind == Ttd3dBridge::RequestKind::BuildLock) {
		const int32_t x = shared_state->request_x;
		const int32_t y = shared_state->request_y;
		const bool quote_only = (shared_state->request_argument & 1u) != 0;
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
			PublishCommandResponse(request_sequence);
		} else if (x >= 0 && y >= 0 && static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY()) {
			const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
			const CommandCost estimate = Command<Commands::BuildLock>::Do(DoCommandFlag::QueryCost, tile);
			if (quote_only) {
				shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
				SetCommandErrorText(estimate);
				if (estimate.Failed()) {
					shared_state->command_error = estimate.GetErrorMessage().base();
					shared_state->command_extra_error = estimate.GetExtraErrorMessage().base();
				} else {
					shared_state->command_result = 1;
				}
				PublishCommandResponse(request_sequence);
			} else {
				PostNativeCommand(request_sequence, estimate, [&](auto callback) {
					return Command<Commands::BuildLock>::Post(callback, tile);
				});
			}
		} else {
			PublishCommandResponse(request_sequence);
		}
	} else if (kind == Ttd3dBridge::RequestKind::BuildCompanyHQ) {
		const int32_t x = shared_state->request_x;
		const int32_t y = shared_state->request_y;
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking && _network_dedicated) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
			PublishCommandResponse(request_sequence);
		} else if (_game_mode != GameMode::Normal || !Company::IsValidID(_local_company) || !Company::IsValidID(_current_company)) {
			shared_state->command_error = Ttd3dBridge::INVALID_REQUEST;
			PublishCommandResponse(request_sequence);
		} else if (x >= 0 && y >= 0 && static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY()) {
			const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
			const CommandCost estimate = Command<Commands::BuildObject>::Do(DoCommandFlag::QueryCost, tile, OBJECT_HQ, 0);
			PostNativeCommand(request_sequence, estimate, [&](auto callback) {
				return Command<Commands::BuildObject>::Post(callback, tile, OBJECT_HQ, 0);
			});
		} else {
			PublishCommandResponse(request_sequence);
		}
	} else if (kind == Ttd3dBridge::RequestKind::LevelLand || kind == Ttd3dBridge::RequestKind::EstimateLevelLand) {
		const int32_t start_x = shared_state->request_x;
		const int32_t start_y = shared_state->request_y;
		const int32_t end_x = static_cast<int32_t>(shared_state->request_width);
		const int32_t end_y = static_cast<int32_t>(shared_state->request_height);
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking && kind != Ttd3dBridge::RequestKind::EstimateLevelLand) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
			PublishCommandResponse(request_sequence);
		} else if (start_x >= 0 && start_y >= 0 && end_x >= 0 && end_y >= 0 &&
			static_cast<uint32_t>(start_x) < Map::SizeX() && static_cast<uint32_t>(start_y) < Map::SizeY() &&
			static_cast<uint32_t>(end_x) < Map::SizeX() && static_cast<uint32_t>(end_y) < Map::SizeY()) {
			const TileIndex start_tile = TileXY(static_cast<uint32_t>(start_x), static_cast<uint32_t>(start_y));
			const TileIndex end_tile = TileXY(static_cast<uint32_t>(end_x), static_cast<uint32_t>(end_y));
			const bool diagonal = shared_state->request_argument != 0;
			const CommandCost estimate = [&]() {
				if (kind != Ttd3dBridge::RequestKind::EstimateLevelLand) return std::get<0>(Command<Commands::LevelLand>::Do(
					DoCommandFlag::QueryCost, end_tile, start_tile, diagonal, LevelMode::Level));
				Backup<CompanyID> company(_current_company, _local_company);
				const CommandCost cost = std::get<0>(Command<Commands::LevelLand>::Do(
					DoCommandFlag::QueryCost, end_tile, start_tile, diagonal, LevelMode::Level));
				company.Restore();
				return cost;
			}();
			if (kind == Ttd3dBridge::RequestKind::EstimateLevelLand) {
				shared_state->command_result = estimate.Succeeded() ? 1u : 0u;
				shared_state->command_cost = static_cast<int64_t>(estimate.GetCost());
				if (estimate.Failed()) { shared_state->command_error = estimate.GetErrorMessage().base(); shared_state->command_extra_error = estimate.GetExtraErrorMessage().base(); }
				SetCommandErrorText(estimate);
				PublishCommandResponse(request_sequence);
				return;
			}
			PostNativeCommand(request_sequence, estimate, [&](auto callback) {
				return Command<Commands::LevelLand>::Post(callback, end_tile, start_tile, diagonal, LevelMode::Level);
			});
		} else {
			PublishCommandResponse(request_sequence);
		}
	} else if (kind == Ttd3dBridge::RequestKind::TerraformLand) {
		const int32_t x = shared_state->request_x;
		const int32_t y = shared_state->request_y;
		const uint32_t slope = shared_state->request_argument & 0xFF;
		const bool raise = (shared_state->request_argument & 0x100) != 0;
		shared_state->command_result = 0;
		shared_state->command_cost = 0;
		shared_state->command_error = INVALID_STRING_ID.base();
		shared_state->command_extra_error = INVALID_STRING_ID.base();
		shared_state->status = static_cast<uint32_t>(Ttd3dBridge::Status::CommandComplete);
		if (_networking) {
			shared_state->command_error = Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED;
			PublishCommandResponse(request_sequence);
		} else if (x >= 0 && y >= 0 && static_cast<uint32_t>(x) < Map::SizeX() && static_cast<uint32_t>(y) < Map::SizeY() &&
			(slope == SLOPE_N || slope == SLOPE_E || slope == SLOPE_S || slope == SLOPE_W)) {
			const TileIndex tile = TileXY(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
			const Slope corner = static_cast<Slope>(slope);
			const CommandCost estimate = std::get<0>(Command<Commands::TerraformLand>::Do(DoCommandFlag::QueryCost, tile, corner, raise));
			PostNativeCommand(request_sequence, estimate, [&](auto callback) {
				return Command<Commands::TerraformLand>::Post(callback, tile, corner, raise);
			});
		} else {
			PublishCommandResponse(request_sequence);
		}
	} else if (kind == Ttd3dBridge::RequestKind::IncreaseLoan || kind == Ttd3dBridge::RequestKind::DecreaseLoan) {
		ProcessLoanCommand(request_sequence, kind);
	} else {
		PublishUnavailable(Ttd3dBridge::Status::InvalidRequest, request_sequence);
	}
}

void NotifyMapReplaced() noexcept
{
	if (++map_generation == 0) map_generation = 1;
}

void NotifyHostedServerStopped() noexcept
{
	_settings_client.network.server_password.clear();
	if (shared_state != nullptr) {
		shared_state->multiplayer_is_server = 0;
		shared_state->multiplayer_host_state = 0;
		shared_state->multiplayer_host_code_state = 0;
		std::memset(shared_state->multiplayer_host_invite_code, 0, sizeof(shared_state->multiplayer_host_invite_code));
		std::memset(shared_state->multiplayer_host_error, 0, sizeof(shared_state->multiplayer_host_error));
	}
}

void NotifyHostedServerStartFailed() noexcept
{
	if (shared_state == nullptr || shared_state->multiplayer_host_state != 1) return;
	_settings_client.network.server_password.clear();
	shared_state->multiplayer_is_server = 0;
	shared_state->multiplayer_host_state = 3;
	shared_state->multiplayer_host_code_state = 0;
	CopyUtf8Text(shared_state->multiplayer_host_error, "OpenTTD could not start the server listener. Check that the game and admin ports are available.");
}

void NotifyHostedInviteCodeUnavailable() noexcept
{
	if (shared_state != nullptr && (shared_state->multiplayer_host_state == 1 || shared_state->multiplayer_host_state == 2) &&
		shared_state->multiplayer_host_visibility == to_underlying(ServerGameType::InviteOnly)) {
		shared_state->multiplayer_host_code_state = 3;
		std::memset(shared_state->multiplayer_host_invite_code, 0, sizeof(shared_state->multiplayer_host_invite_code));
		_network_server_invite_code.clear();
	}
}

void NotifyProcessShutdown() noexcept
{
	if (shared_state == nullptr) return;
	std::atomic_thread_fence(std::memory_order_release);
	shared_state->magic = 0;
}

} // namespace TTD3DBridge

#else

namespace TTD3DBridge {
void ProcessRequest() noexcept {}
void NotifyProcessShutdown() noexcept {}
void NotifyMapReplaced() noexcept {}
void NotifyHostedServerStopped() noexcept {}
void NotifyHostedServerStartFailed() noexcept {}
void NotifyHostedInviteCodeUnavailable() noexcept {}
void CaptureMultiplayerChat(uint32_t, uint32_t, std::string_view) noexcept {}
void NotifyMultiplayerFailure(uint32_t, uint32_t) noexcept {}
void NotifyMultiplayerReconnectScheduled() noexcept {}
void NotifyMultiplayerReconnectStarted() noexcept {}
void NotifyMultiplayerReconnectFailed() noexcept {}
void NotifyMultiplayerPasswordRequired(uint32_t) noexcept {}
uint32_t GetMultiplayerAttemptId() noexcept { return 0; }
void NotifyMultiplayerPasswordSubmitted() noexcept {}
void NotifyMultiplayerServerSearchComplete(uint32_t, uint32_t, bool) noexcept {}
void OnCommandComplete(Commands, const CommandCost &, TileIndex) {}
void OnTrainBuilt(Commands, const CommandCost &, VehicleID, uint, uint16_t, CargoArray, TileIndex, EngineID, bool, CargoType, ClientID) {}
void OnMapSignPlaced(Commands, const CommandCost &, SignID) {}
void NotifyMapSignsChanged() noexcept {}
void NetworkCommandComplete(Commands, const CommandCost &, TileIndex, uint32_t, uint32_t, uint16_t) {}
void NetworkVehicleServiceComplete(const CommandCost &, StringID, uint32_t, uint16_t, bool, bool) {}
void NetworkWagonMoveComplete(const CommandCost &, uint32_t, uint32_t, bool) {}
void OnLoadComplete(bool, std::string_view, std::string_view) {}
} // namespace TTD3DBridge

#endif
