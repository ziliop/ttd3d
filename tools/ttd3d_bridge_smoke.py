"""Start pinned OpenTTD and verify native snapshots and command authority over shared memory."""

from __future__ import annotations

import argparse
import ctypes
import os
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

MAX_REGION_ENTITIES = 8192
MAP_OVERVIEW_SIDE = 256
MAP_OVERVIEW_CELLS = MAP_OVERVIEW_SIDE * MAP_OVERVIEW_SIDE


class TileRecord(ctypes.Structure):
    _fields_ = [
        ("x", ctypes.c_uint16), ("y", ctypes.c_uint16),
        ("tile_type", ctypes.c_uint8), ("slope", ctypes.c_uint8),
        ("owner", ctypes.c_uint8), ("corner_north_height", ctypes.c_uint8),
        ("corner_east_height", ctypes.c_uint8), ("corner_south_height", ctypes.c_uint8),
        ("corner_west_height", ctypes.c_uint8), ("rail_track_bits", ctypes.c_uint8),
        ("rail_type", ctypes.c_uint8), ("road_bits", ctypes.c_uint8),
        ("road_type", ctypes.c_uint8), ("station_type", ctypes.c_uint8),
        ("raw_type", ctypes.c_uint8), ("feature_flags", ctypes.c_uint8),
        ("reserved", ctypes.c_uint8), ("signal_trackdirs", ctypes.c_uint16),
        ("signal_green_trackdirs", ctypes.c_uint16), ("signal_semaphore_trackdirs", ctypes.c_uint16),
        ("signal_reserved", ctypes.c_uint16), ("signal_type_by_trackdir", ctypes.c_uint64),
        ("entity_id", ctypes.c_uint32),
        ("parent_id", ctypes.c_uint32),
    ]


def validate_native_tile_surface_metadata(tiles, landscape: int) -> tuple[int, int, int]:
    clear_rows = 0
    snow_rows = 0
    desert_rows = 0
    for tile in tiles:
        has_snow = bool(tile.feature_flags & SURFACE_SNOW)
        has_desert = bool(tile.feature_flags & SURFACE_DESERT)
        has_rainforest = bool(tile.feature_flags & SURFACE_RAINFOREST)
        if has_snow and (has_desert or has_rainforest):
            raise RuntimeError(f"Native tile {tile.x},{tile.y} has incompatible surface flags")
        snow_rows += has_snow
        desert_rows += has_desert
        if tile.tile_type == 0:
            clear_rows += 1
            ground = tile.reserved & CLEAR_GROUND_MASK
            density = (tile.reserved & CLEAR_DENSITY_MASK) >> CLEAR_DENSITY_SHIFT
            if ground > 5 or ground == 4 or density > 3:
                raise RuntimeError(f"Clear tile {tile.x},{tile.y} has invalid OpenTTD ground metadata")
    if clear_rows == 0:
        raise RuntimeError("Native region contained no clear tiles for ground metadata verification")
    if landscape == 1 and snow_rows == 0:
        raise RuntimeError("Generated Arctic map contained no native snow surface tiles")
    if landscape == 2 and desert_rows == 0:
        raise RuntimeError("Generated tropical map contained no native desert surface tiles")
    return clear_rows, snow_rows, desert_rows


class VehicleRecord(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_uint32), ("x", ctypes.c_int32), ("y", ctypes.c_int32),
        ("z", ctypes.c_int32), ("speed", ctypes.c_uint16),
        ("engine_id", ctypes.c_uint16), ("cargo_capacity", ctypes.c_uint16),
        ("cargo_type", ctypes.c_uint16), ("vehicle_type", ctypes.c_uint8),
        ("direction", ctypes.c_uint8), ("owner", ctypes.c_uint8),
        ("cargo_subtype", ctypes.c_uint8), ("role_flags", ctypes.c_uint8),
        ("reserved", ctypes.c_uint8),
        ("group_id", ctypes.c_uint16),
        ("consist_head_id", ctypes.c_uint32), ("next_vehicle_id", ctypes.c_uint32),
    ]


class GroupRecord(ctypes.Structure):
    _fields_ = [("id", ctypes.c_uint16), ("parent_id", ctypes.c_uint16),
                ("vehicle_type", ctypes.c_uint8), ("flags", ctypes.c_uint8),
                ("vehicle_count", ctypes.c_uint16), ("name", ctypes.c_char * 128)]


class AutoReplaceRuleRecord(ctypes.Structure):
    _fields_ = [("group_id", ctypes.c_uint16), ("from_engine", ctypes.c_uint16),
                ("to_engine", ctypes.c_uint16), ("flags", ctypes.c_uint8),
                ("reserved", ctypes.c_uint8), ("from_name", ctypes.c_char * 128),
                ("to_name", ctypes.c_char * 128)]


class SavegameRecord(ctypes.Structure):
    _fields_ = [("name", ctypes.c_char * 2048), ("modified_time", ctypes.c_int64)]


class NativeEntityRecord(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_uint32), ("parent_id", ctypes.c_uint32),
        ("metric_a", ctypes.c_uint32), ("metric_b", ctypes.c_uint32),
        ("metric_c", ctypes.c_uint32), ("metric_d", ctypes.c_uint32),
        ("kind", ctypes.c_uint8), ("owner", ctypes.c_uint8),
        ("reserved", ctypes.c_uint16),
        ("cargo_acceptance_mask", ctypes.c_uint64), ("cargo_rating_mask", ctypes.c_uint64),
        ("name", ctypes.c_char * 96), ("tile_x", ctypes.c_int32), ("tile_y", ctypes.c_int32),
    ]


class StationCargoRecord(ctypes.Structure):
    _fields_ = [
        ("station_id", ctypes.c_uint32), ("waiting", ctypes.c_uint32),
        ("cargo_type", ctypes.c_uint8), ("rating", ctypes.c_uint8),
        ("flags", ctypes.c_uint8), ("reserved", ctypes.c_uint8),
    ]


class VehicleDetailRecord(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_uint32), ("profit_this_year", ctypes.c_int64),
        ("profit_last_year", ctypes.c_int64), ("reliability", ctypes.c_uint16),
        ("order_count", ctypes.c_uint16), ("manual_order_count", ctypes.c_uint16),
        ("order_destination", ctypes.c_uint16), ("current_order_type", ctypes.c_uint8),
        ("current_order_index", ctypes.c_uint8), ("state_flags", ctypes.c_uint8),
        ("reserved", ctypes.c_uint8), ("name", ctypes.c_char * 128), ("refit_mask", ctypes.c_uint64),
        ("timetable_start_year", ctypes.c_int32), ("timetable_start_month", ctypes.c_uint8),
        ("timetable_start_day", ctypes.c_uint8), ("timetable_start_reserved", ctypes.c_uint8 * 2),
        ("lateness_counter", ctypes.c_int32),
    ]


class VehicleOrderRecord(ctypes.Structure):
    _fields_ = [
        ("vehicle_id", ctypes.c_uint32), ("destination", ctypes.c_uint16),
        ("max_speed", ctypes.c_uint16), ("wait_time", ctypes.c_uint16),
        ("travel_time", ctypes.c_uint16), ("order_index", ctypes.c_uint8),
        ("order_type", ctypes.c_uint8), ("load_type", ctypes.c_uint8),
        ("unload_type", ctypes.c_uint8), ("non_stop_flags", ctypes.c_uint8),
        ("stop_location", ctypes.c_uint8), ("flags", ctypes.c_uint8),
        ("refit_cargo", ctypes.c_uint8), ("condition_variable", ctypes.c_uint8),
        ("condition_comparator", ctypes.c_uint8), ("condition_skip_to_order", ctypes.c_uint8),
        ("condition_reserved", ctypes.c_uint8), ("condition_value", ctypes.c_uint16),
        ("depot_order_type", ctypes.c_uint8), ("depot_action_type", ctypes.c_uint8),
        ("depot_reserved", ctypes.c_uint16),
    ]


class CompanyFinanceYearRecord(ctypes.Structure):
    _fields_ = [
        ("economy_year", ctypes.c_int32),
        ("category_amounts", ctypes.c_int64 * 13),
    ]


class MapOverviewRecord(ctypes.Structure):
    _fields_ = [("feature_flags", ctypes.c_uint16), ("elevation_quarters", ctypes.c_uint16), ("tile_type", ctypes.c_uint8), ("slope", ctypes.c_uint8), ("owner", ctypes.c_uint8), ("reserved", ctypes.c_uint8), ("corner_north_height", ctypes.c_uint8), ("corner_east_height", ctypes.c_uint8), ("corner_south_height", ctypes.c_uint8), ("corner_west_height", ctypes.c_uint8)]


class EngineRecord(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_uint16), ("vehicle_type", ctypes.c_uint8), ("flags", ctypes.c_uint8),
        ("purchase_cost", ctypes.c_int64), ("running_cost", ctypes.c_int64),
        ("max_speed", ctypes.c_uint32), ("power", ctypes.c_uint32), ("capacity", ctypes.c_uint32),
        ("cargo_type", ctypes.c_uint8), ("reserved", ctypes.c_uint8 * 3), ("name", ctypes.c_char * 128),
        ("refit_mask", ctypes.c_uint64),
    ]


class CargoRecord(ctypes.Structure):
    _fields_ = [("cargo_type", ctypes.c_uint8), ("reserved", ctypes.c_uint8 * 3), ("name", ctypes.c_char * 128)]


class AirportRecord(ctypes.Structure):
    _fields_ = [("type", ctypes.c_uint8), ("layout_count", ctypes.c_uint8), ("size_x", ctypes.c_uint8),
                ("size_y", ctypes.c_uint8), ("flags", ctypes.c_uint8), ("reserved", ctypes.c_uint8 * 3),
                ("name", ctypes.c_char * 128)]


class RailTypeRecord(ctypes.Structure):
    _fields_ = [("type", ctypes.c_uint8), ("flags", ctypes.c_uint8), ("reserved", ctypes.c_uint8 * 2),
                ("name", ctypes.c_char * 128)]


class RoadTypeRecord(ctypes.Structure):
    _fields_ = [("type", ctypes.c_uint8), ("flags", ctypes.c_uint8), ("reserved", ctypes.c_uint8 * 2),
                ("name", ctypes.c_char * 128)]


class IndustryTypeRecord(ctypes.Structure):
    _fields_ = [("type", ctypes.c_uint8), ("layout_count", ctypes.c_uint8),
                ("flags", ctypes.c_uint8), ("reserved", ctypes.c_uint8),
                ("name", ctypes.c_char * 128)]


class RefitOptionRecord(ctypes.Structure):
    _fields_ = [("cargo_type", ctypes.c_uint8), ("subtype", ctypes.c_uint8), ("reserved", ctypes.c_uint16),
                ("capacity", ctypes.c_uint32), ("mail_capacity", ctypes.c_uint16), ("reserved2", ctypes.c_uint16),
                ("cost", ctypes.c_int64), ("subtype_string_id", ctypes.c_uint32), ("subtype_name", ctypes.c_char * 128)]


class NewGameSettingsRecord(ctypes.Structure):
    _fields_ = [("custom_town_number", ctypes.c_uint16), ("custom_industry_number", ctypes.c_uint16),
                ("land_generator", ctypes.c_uint8), ("tgen_smoothness", ctypes.c_uint8),
                ("variety", ctypes.c_uint8), ("landscape", ctypes.c_uint8), ("number_towns", ctypes.c_uint8),
                ("industry_density", ctypes.c_uint8), ("average_height", ctypes.c_uint8),
                ("amount_of_rivers", ctypes.c_uint8), ("terrain_type", ctypes.c_uint8),
                ("sea_lakes", ctypes.c_uint8), ("custom_terrain_type", ctypes.c_uint8),
                ("custom_sea_level", ctypes.c_uint8), ("generation_seed", ctypes.c_uint32),
                ("starting_year", ctypes.c_int32), ("snow_coverage", ctypes.c_uint8),
                ("desert_coverage", ctypes.c_uint8), ("water_borders", ctypes.c_uint8),
                ("water_border_preset", ctypes.c_uint8), ("freeform_edges", ctypes.c_uint8)]


class HighScoreRecord(ctypes.Structure):
    _fields_ = [("score", ctypes.c_uint16), ("profile", ctypes.c_uint8), ("reserved", ctypes.c_uint8),
                ("name", ctypes.c_char * 96)]


class NewsRecord(ctypes.Structure):
    _fields_ = [("year", ctypes.c_int32), ("month", ctypes.c_uint8), ("day", ctypes.c_uint8),
                ("type", ctypes.c_uint8), ("style", ctypes.c_uint8), ("ref1_tile", ctypes.c_uint32),
                ("ref2_tile", ctypes.c_uint32), ("headline", ctypes.c_char * 512)]


class GameOptionRecord(ctypes.Structure):
    _fields_ = [("name", ctypes.c_char * 96), ("title", ctypes.c_char * 512), ("help", ctypes.c_char * 1024),
                ("value", ctypes.c_int32), ("minimum", ctypes.c_int32),
                ("maximum", ctypes.c_int32), ("default_value", ctypes.c_int32), ("step", ctypes.c_int32),
                ("flags", ctypes.c_uint16)]


if ctypes.sizeof(GameOptionRecord) != 1656:
    raise RuntimeError(f"Python GameOptionRecord ABI mismatch: {ctypes.sizeof(GameOptionRecord)} != 1656")


class SharedState(ctypes.Structure):
    _fields_ = [
        ("magic", ctypes.c_uint32), ("version", ctypes.c_uint32),
        ("request_sequence", ctypes.c_int32), ("response_sequence", ctypes.c_int32),
        ("status", ctypes.c_uint32), ("request_kind", ctypes.c_uint32),
        ("command_result", ctypes.c_uint32), ("command_cost", ctypes.c_int64),
        ("command_error", ctypes.c_uint32), ("command_extra_error", ctypes.c_uint32),
        ("map_width", ctypes.c_uint32), ("map_height", ctypes.c_uint32),
        ("request_x", ctypes.c_int32), ("request_y", ctypes.c_int32),
        ("request_width", ctypes.c_uint32), ("request_height", ctypes.c_uint32),
        ("request_argument", ctypes.c_uint32), ("request_game_option_name", ctypes.c_char * 96),
        ("tile_count", ctypes.c_uint32),
        ("vehicle_count", ctypes.c_uint32), ("vehicles_truncated", ctypes.c_uint32),
        ("server_epoch", ctypes.c_uint32),
        ("map_generation", ctypes.c_uint32),
        ("tiles", TileRecord * (128 * 128)),
        ("vehicles", VehicleRecord * 16384),
        ("calendar_year", ctypes.c_int32), ("calendar_month", ctypes.c_uint8),
        ("calendar_day", ctypes.c_uint8), ("local_company", ctypes.c_uint8),
        ("company_valid", ctypes.c_uint8), ("company_money", ctypes.c_int64),
        ("company_loan", ctypes.c_int64), ("finance_year_count", ctypes.c_uint32),
        ("finance_years", CompanyFinanceYearRecord * 3), ("native_paused", ctypes.c_uint32),
        ("native_game_speed", ctypes.c_uint16), ("native_timetable_mode", ctypes.c_uint8),
        ("native_landscape", ctypes.c_uint8), ("native_tree_type_base", ctypes.c_uint8),
        ("native_tree_type_count", ctypes.c_uint8),
        ("native_land_generator", ctypes.c_uint8), ("native_tgen_smoothness", ctypes.c_uint8),
        ("native_terrain_variety", ctypes.c_uint8),
        ("native_number_towns", ctypes.c_uint8), ("native_industry_density", ctypes.c_uint8),
        ("native_average_height", ctypes.c_uint8), ("native_amount_of_rivers", ctypes.c_uint8),
        ("native_terrain_type", ctypes.c_uint8), ("native_sea_lakes", ctypes.c_uint8),
        ("native_custom_terrain_type", ctypes.c_uint8), ("native_custom_sea_level", ctypes.c_uint8),
        ("native_custom_town_number", ctypes.c_uint16), ("native_custom_industry_number", ctypes.c_uint16),
        ("native_generation_seed", ctypes.c_uint32),
        ("request_filename", ctypes.c_char * 2048), ("savegame_count", ctypes.c_uint32),
        ("savegame_offset", ctypes.c_uint32), ("savegame_total_count", ctypes.c_uint32),
        ("savegames", SavegameRecord * 128),
        ("entity_count", ctypes.c_uint32), ("entities", NativeEntityRecord * MAX_REGION_ENTITIES),
        ("station_cargo_count", ctypes.c_uint32), ("station_cargo_truncated", ctypes.c_uint32),
        ("station_cargo", StationCargoRecord * 8192),
        ("vehicle_detail_count", ctypes.c_uint32), ("vehicle_details_truncated", ctypes.c_uint32),
        ("vehicle_details", VehicleDetailRecord * 16384),
        ("group_count", ctypes.c_uint32), ("groups_truncated", ctypes.c_uint32),
        ("groups", GroupRecord * 1024),
        ("autoreplace_rule_count", ctypes.c_uint32), ("autoreplace_rules_truncated", ctypes.c_uint32),
        ("autoreplace_rules", AutoReplaceRuleRecord * 4096),
        ("vehicle_order_count", ctypes.c_uint32), ("vehicle_orders_truncated", ctypes.c_uint32),
        ("vehicle_orders", VehicleOrderRecord * 131072),
        ("engine_count", ctypes.c_uint32), ("engines_truncated", ctypes.c_uint32),
        ("engines", EngineRecord * 4096),
        ("cargo_count", ctypes.c_uint32), ("cargos", CargoRecord * 64),
        ("airport_count", ctypes.c_uint32), ("airports_truncated", ctypes.c_uint32),
        ("airports", AirportRecord * 128),
        ("rail_type_count", ctypes.c_uint32), ("rail_types_truncated", ctypes.c_uint32),
        ("rail_types", RailTypeRecord * 64),
        ("road_type_count", ctypes.c_uint32), ("road_types_truncated", ctypes.c_uint32),
        ("road_types", RoadTypeRecord * 64),
        ("industry_type_count", ctypes.c_uint32), ("industry_types_truncated", ctypes.c_uint32),
        ("industry_types", IndustryTypeRecord * 256),
        ("map_overview_count", ctypes.c_uint32), ("map_overview", MapOverviewRecord * MAP_OVERVIEW_CELLS),
        ("refit_options_vehicle_id", ctypes.c_uint32), ("refit_option_count", ctypes.c_uint32),
        ("refit_options", RefitOptionRecord * 16384),
        ("entity_directory_total_count", ctypes.c_uint32), ("entity_directory_offset", ctypes.c_uint32),
        ("command_error_text", ctypes.c_char * 512), ("command_extra_error_text", ctypes.c_char * 512),
        ("new_game_settings", NewGameSettingsRecord), ("native_game_mode", ctypes.c_uint32),
        ("highscore_count", ctypes.c_uint32), ("highscores", HighScoreRecord * 20),
        ("native_vehicle_breakdowns", ctypes.c_uint8),
        ("news_count", ctypes.c_uint32), ("news", NewsRecord * 64),
        ("native_starting_year", ctypes.c_int32),
        ("native_snow_coverage", ctypes.c_uint8), ("native_desert_coverage", ctypes.c_uint8),
        ("native_water_borders", ctypes.c_uint8), ("native_water_border_preset", ctypes.c_uint8),
        ("native_freeform_edges", ctypes.c_uint8),
        ("native_newgame_map_x", ctypes.c_uint8), ("native_newgame_map_y", ctypes.c_uint8),
        ("native_economy_inflation", ctypes.c_uint8),
        ("native_difficulty_disasters", ctypes.c_uint8),
        ("native_game_option_count", ctypes.c_uint32), ("native_game_option_total_count", ctypes.c_uint32),
        ("native_game_options_truncated", ctypes.c_uint32),
        ("native_game_options", GameOptionRecord * 1024),
    ]


MAPPING_NAME = "Local\\TTD3D.OpenTTD.16.0-RC2.v121"
REQUEST_MUTEX_NAME = "Local\\TTD3D.OpenTTD.16.0-RC2.v121.RequestMutex"
SERVER_MUTEX_NAME = "Local\\TTD3D.OpenTTD.16.0-RC2.v121.ServerMutex"
FILE_MAP_ALL_ACCESS = 0xF001F
EXPECTED_MAGIC = 0x33445454
EXPECTED_VERSION = 121
SURFACE_SNOW = 0x20
SURFACE_DESERT = 0x40
SURFACE_RAINFOREST = 0x80
CLEAR_GROUND_MASK = 0x07
CLEAR_DENSITY_MASK = 0x18
CLEAR_DENSITY_SHIFT = 3
HOUSE_STAGE_MASK = 0x03
HOUSE_FOOTPRINT_MASK = 0x0C
HOUSE_NORTH_TILE = 0x10
HOUSE_STADIUM = 0x20
HOUSE_CHURCH = 0x40
NETWORK_COMMAND_NOT_SUPPORTED = 0xFFFFFFFE
INVALID_REQUEST = 0xFFFFFFFB


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("openttd_exe", type=Path, help="Built OpenTTD 16.0-RC2 executable")
    parser.add_argument(
        "--mode", choices=("dedicated", "singleplayer"), default="dedicated",
        help="Dedicated mode verifies safe multiplayer rejection; singleplayer mode exercises command execution.",
    )
    parser.add_argument(
        "--timetable-mode", choices=("days", "seconds", "ticks"),
        help="Set the native GUI timetable units for singleplayer conformance checks.",
    )
    parser.add_argument("--new-game-only", action="store_true", help="Run only native new-game settings and validation checks.")
    parser.add_argument("--canal-only", action="store_true", help="Run the native canal quote, diagonal build, and removal conformance case.")
    parser.add_argument("--lock-only", action="store_true", help="Run the native lock quote, slope-derived build, and removal conformance case.")
    parser.add_argument("--intro-startup", action="store_true", help="Test native intro/menu startup and transitions; requires --new-game-only.")
    parser.add_argument("--file-catalogs-only", action="store_true", help="Inspect the native savegame, scenario and heightmap file catalogs.")
    parser.add_argument("--scenario-editor-only", action="store_true", help="Verify native scenario catalogs and loading the empty fixture into Scenario Editor without attempting Play Scenario.")
    parser.add_argument(
        "--scenario-order", choices=("editor-to-play", "play-to-editor"), default="editor-to-play",
        help="Choose which native scenario transition order the fixture smoke exercises.",
    )
    args = parser.parse_args()
    if args.intro_startup and (not args.new_game_only or args.mode != "singleplayer"):
        parser.error("--intro-startup requires --new-game-only and --mode singleplayer")
    if args.scenario_editor_only and (not args.file_catalogs_only or args.mode != "singleplayer"):
        parser.error("--scenario-editor-only requires --file-catalogs-only and --mode singleplayer")
    if args.canal_only and args.mode != "singleplayer":
        parser.error("--canal-only requires --mode singleplayer")
    if args.lock_only and args.mode != "singleplayer":
        parser.error("--lock-only requires --mode singleplayer")
    exe = args.openttd_exe.resolve(strict=True)
    runtime = exe.parent
    for folder in ("lang", "baseset"):
        if not (runtime / folder).is_dir():
            parser.error(f"{runtime} is missing {folder}; stage matching OpenTTD data beside the executable")

    if ctypes.sizeof(TileRecord) != 48 or ctypes.sizeof(VehicleRecord) != 40 or ctypes.sizeof(GroupRecord) != 136 or ctypes.sizeof(AutoReplaceRuleRecord) != 264 or ctypes.sizeof(NativeEntityRecord) != 152 or ctypes.sizeof(StationCargoRecord) != 12 or ctypes.sizeof(VehicleDetailRecord) != 192 or ctypes.sizeof(VehicleOrderRecord) != 32 or ctypes.sizeof(CompanyFinanceYearRecord) != 112 or ctypes.sizeof(MapOverviewRecord) != 12 or ctypes.sizeof(EngineRecord) != 176 or ctypes.sizeof(CargoRecord) != 132 or ctypes.sizeof(AirportRecord) != 136 or ctypes.sizeof(RailTypeRecord) != 132 or ctypes.sizeof(RefitOptionRecord) != 160:
        raise RuntimeError("Python ABI layout does not match the bridge record sizes")
    if SharedState.tiles.offset != 192:
        raise RuntimeError(f"Python SharedState tile offset is {SharedState.tiles.offset}, expected 192")

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenFileMappingW.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
    kernel32.OpenFileMappingW.restype = ctypes.c_void_p
    kernel32.MapViewOfFile.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_size_t]
    kernel32.MapViewOfFile.restype = ctypes.c_void_p
    kernel32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    kernel32.CreateMutexW.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_wchar_p]
    kernel32.CreateMutexW.restype = ctypes.c_void_p
    kernel32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    kernel32.WaitForSingleObject.restype = ctypes.c_uint32
    kernel32.ReleaseMutex.argtypes = [ctypes.c_void_p]
    kernel32.FlushProcessWriteBuffers.argtypes = []
    kernel32.FlushProcessWriteBuffers.restype = None

    # The native bridge is intentionally single-writer. A second OpenTTD instance
    # will not own the shared mapping, so fail before connecting to a stale/live
    # publisher and accidentally exercising a different game's authority state.
    ctypes.set_last_error(0)
    server_mutex_probe = kernel32.CreateMutexW(None, False, SERVER_MUTEX_NAME)
    if not server_mutex_probe:
        raise ctypes.WinError(ctypes.get_last_error())
    server_already_running = ctypes.get_last_error() == 183  # ERROR_ALREADY_EXISTS
    kernel32.CloseHandle(server_mutex_probe)
    if server_already_running:
        raise RuntimeError("Another TTD3D-enabled OpenTTD instance owns the bridge; close it before running this isolated smoke test")

    with tempfile.TemporaryDirectory(prefix="ttd3d-bridge-smoke-") as temp:
        temp_path = Path(temp)
        config = temp_path / "openttd.cfg"
        mode_index = {"days": 0, "seconds": 1, "ticks": 2}.get(args.timetable_mode)
        # A private config must select base media explicitly. Otherwise
        # OpenTTD can stop in first-run setup before the game loop publishes
        # the bridge mapping.
        config_text = (
            "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
            "\n[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n"
        )
        if mode_index is not None:
            config_text += f"\n[gui]\ntimetable_mode = {mode_index}\n"
        config.write_text(config_text, encoding="ascii")
        fixture_name = f"ttd3d_bridge_{temp_path.name[-10:]}.bmp"
        fixture_path = temp_path / "scenario" / "heightmap" / fixture_name
        nested_heightmap_dir = fixture_path.parent / f"ttd3d_nested_{temp_path.name[-8:]}"
        nested_fixture_path = nested_heightmap_dir / fixture_name
        paged_heightmap_names = [f"ttd3d_page_{temp_path.name[-8:]}_{index:03}.bmp" for index in range(136)]
        empty_scenario_fixture_name = f"ttd3d_empty_{temp_path.name[-10:]}.scn"
        empty_scenario_fixture_path = temp_path / "scenario" / empty_scenario_fixture_name
        scenario_fixture_name = f"ttd3d_conformance_{temp_path.name[-10:]}.scn"
        nested_scenario_dir = temp_path / "scenario" / f"ttd3d_nested_{temp_path.name[-8:]}"
        scenario_fixture_path = nested_scenario_dir / scenario_fixture_name
        if args.file_catalogs_only:
            fixture_path.parent.mkdir(parents=True, exist_ok=True)
            empty_scenario_fixture_path.parent.mkdir(parents=True, exist_ok=True)
            nested_scenario_dir.mkdir(parents=True, exist_ok=True)
            scenario_fixture_source = Path(__file__).parent / "fixtures" / "openttd16rc2_empty.scn"
            if not scenario_fixture_source.is_file():
                parser.error(f"Missing OpenTTD-generated scenario fixture: {scenario_fixture_source}")
            empty_scenario_fixture_path.write_bytes(scenario_fixture_source.read_bytes())
            width = height = 64
            row_stride = (width * 3 + 3) & ~3
            pixels = bytearray()
            for y in range(height - 1, -1, -1):
                row = bytearray()
                for x in range(width):
                    value = (x * 3 + y) % 256
                    row.extend((value, value, value))
                row.extend(b"\0" * (row_stride - len(row)))
                pixels.extend(row)
            file_size = 54 + len(pixels)
            fixture = struct.pack("<2sIHHI", b"BM", file_size, 0, 0, 54)
            fixture += struct.pack("<IiiHHIIiiII", 40, width, height, 1, 24, 0, len(pixels), 2835, 2835, 0, 0)
            fixture_path.write_bytes(fixture + pixels)
            nested_heightmap_dir.mkdir(parents=True, exist_ok=True)
            nested_fixture_path.write_bytes(fixture + pixels)
            for name in paged_heightmap_names:
                (fixture_path.parent / name).write_bytes(b"")
        stdout = (temp_path / "stdout.log").open("wb")
        stderr = (temp_path / "stderr.log").open("wb")
        # Keep save/load diagnostics in the captured stderr stream. A bridge
        # response only acknowledges that OpenTTD queued a mode switch; the
        # actual SafeLoad happens later on the game loop and may fall back to a
        # generated map after reporting a loader error.
        command = [str(exe), "-d", "3", "-x", "-c", str(config), "-G", str(0x1234ABCD)]
        if not args.intro_startup:
            command.insert(3, "-g")
        if args.mode == "dedicated":
            command.insert(1, "-D")
        process = subprocess.Popen(
            command,
            cwd=runtime,
            stdout=stdout,
            stderr=stderr,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        mapping = None
        view = None
        request_mutex = None
        owns_request_mutex = False
        file_catalogs_completed = False
        try:
            deadline = time.monotonic() + 30
            while mapping is None and time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"OpenTTD exited during startup with code {process.returncode}")
                mapping = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, MAPPING_NAME)
                if not mapping:
                    mapping = None
                    time.sleep(0.1)
            if mapping is None:
                raise TimeoutError(f"OpenTTD did not create {MAPPING_NAME!r} within 30 seconds")

            request_mutex = kernel32.CreateMutexW(None, False, REQUEST_MUTEX_NAME)
            if not request_mutex:
                raise ctypes.WinError(ctypes.get_last_error())

            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            if not view:
                raise ctypes.WinError(ctypes.get_last_error())
            state = ctypes.cast(view, ctypes.POINTER(SharedState)).contents
            # The creator publishes the named mapping before it fills the ABI header.
            # Wait for that short initialization window instead of treating it as an ABI mismatch.
            header_deadline = time.monotonic() + 2
            while (state.magic != EXPECTED_MAGIC or state.version != EXPECTED_VERSION) and time.monotonic() < header_deadline:
                time.sleep(0.01)
            if state.magic != EXPECTED_MAGIC or state.version != EXPECTED_VERSION:
                raise RuntimeError(f"Unexpected bridge ABI magic=0x{state.magic:08X}, version={state.version}")
            if state.server_epoch == 0:
                raise RuntimeError("Bridge published a zero server epoch")
            if state.map_generation == 0 and not args.intro_startup:
                raise RuntimeError("Bridge published a zero map generation")
            if state.native_timetable_mode > 2:
                raise RuntimeError(f"Bridge published invalid timetable mode {state.native_timetable_mode}")

            if args.intro_startup:
                sequence = 0

                def intro_request(kind: int, x: int = 0, y: int = 0,
                                  options: dict[str, int] | None = None) -> None:
                    nonlocal sequence
                    lock_result = kernel32.WaitForSingleObject(request_mutex, 0)
                    if lock_result not in (0, 0x80):
                        raise TimeoutError("Another bridge client owns the shared request slot")
                    sequence += 1
                    state.request_x = x
                    state.request_y = y
                    state.request_width = 0
                    state.request_height = 0
                    state.request_argument = 0
                    state.request_filename = b""
                    for name, value in (options or {}).items():
                        setattr(state.new_game_settings, name, value)
                    state.request_kind = kind
                    kernel32.FlushProcessWriteBuffers()
                    state.request_sequence = sequence
                    deadline = time.monotonic() + 5
                    while state.response_sequence != sequence and time.monotonic() < deadline:
                        time.sleep(0.02)
                    if state.response_sequence != sequence:
                        raise TimeoutError(f"OpenTTD did not complete intro request kind {kind}")
                    if kind in (56, 61, 63) and (state.status != 4 or state.command_result != 1):
                        raise RuntimeError(
                            f"OpenTTD rejected intro request kind {kind}: "
                            f"status={state.status}, result={state.command_result}, error={state.command_error:#x}"
                        )
                    if kind == 64 and state.status != 10:
                        raise RuntimeError(f"OpenTTD returned invalid runtime-state status {state.status}")
                    kernel32.ReleaseMutex(request_mutex)

                def wait_for_mode(mode: int, timeout: float = 90.0) -> None:
                    deadline = time.monotonic() + timeout
                    while time.monotonic() < deadline:
                        intro_request(64)
                        if state.native_game_mode == mode:
                            return
                        time.sleep(0.2)
                    raise TimeoutError(f"OpenTTD did not enter game mode {mode}; last mode={state.native_game_mode}")

                intro_request(64)
                if state.native_game_mode != 0:
                    raise RuntimeError(f"OpenTTD did not start at its native intro menu: mode={state.native_game_mode}")
                if state.highscore_count != 20:
                    raise RuntimeError(f"OpenTTD intro highscore query returned {state.highscore_count} records, expected 20")
                if any(record.profile > 3 for record in state.highscores[:state.highscore_count]):
                    raise RuntimeError("OpenTTD returned an invalid highscore profile")
                options = {"custom_town_number": 15, "custom_industry_number": 25, "land_generator": 1,
                    "tgen_smoothness": 1, "variety": 2, "landscape": 1, "number_towns": 2,
                    "industry_density": 4, "average_height": 0, "amount_of_rivers": 2, "terrain_type": 1,
                    "sea_lakes": 2, "custom_terrain_type": 30, "custom_sea_level": 1,
                    "generation_seed": 0x1234ABCD, "starting_year": 1955,
                    "snow_coverage": 70, "desert_coverage": 30, "water_borders": 5,
                    "water_border_preset": 1, "freeform_edges": 1}
                intro_request(56, 7, 7, options)
                wait_for_mode(1)
                if state.native_generation_seed != options["generation_seed"]:
                    raise RuntimeError("OpenTTD did not apply the menu-started custom generation seed")
                if state.native_starting_year != options["starting_year"]:
                    raise RuntimeError("OpenTTD did not apply the menu-started starting year")
                if (state.native_snow_coverage, state.native_desert_coverage, state.native_water_borders,
                    state.native_water_border_preset, state.native_freeform_edges) != (70, 30, 5, 1, 1):
                    raise RuntimeError("OpenTTD did not apply the menu-started climate and water-border settings")
                if (state.native_newgame_map_x, state.native_newgame_map_y) != (7, 7):
                    raise RuntimeError("OpenTTD intro state did not report the selected map size")
                intro_request(61)
                wait_for_mode(2)
                intro_request(63)
                wait_for_mode(0)
                print("PASS: OpenTTD started at its native intro menu, generated a seeded game, entered Scenario Editor, and returned to menu")
                return 0

            deadline = time.monotonic() + 30
            sequence = 0
            while time.monotonic() < deadline:
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):  # WAIT_OBJECT_0 / WAIT_ABANDONED
                    time.sleep(0.05)
                    continue
                owns_request_mutex = True
                if state.request_sequence != 0 and state.request_sequence != state.response_sequence:
                    kernel32.ReleaseMutex(request_mutex)
                    owns_request_mutex = False
                    time.sleep(0.05)
                    continue
                sequence += 1
                state.request_x = 1
                state.request_y = 1
                state.request_width = 128
                state.request_height = 128
                state.request_kind = 1  # RegionSnapshot
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence

                response_deadline = time.monotonic() + 2
                while state.response_sequence != sequence and time.monotonic() < response_deadline:
                    time.sleep(0.02)
                response_ready = state.response_sequence == sequence
                if owns_request_mutex:
                    kernel32.ReleaseMutex(request_mutex)
                    owns_request_mutex = False
                if response_ready and state.status == 1 and state.tile_count == 16384:
                    break
                time.sleep(0.1)
            else:
                raise TimeoutError(
                    f"Snapshot timed out: response={state.response_sequence}, sequence={sequence}, "
                    f"status={state.status}, tiles={state.tile_count}"
                )

            expected_start_mode = 0 if args.intro_startup else 1
            if state.native_game_mode != expected_start_mode:
                raise RuntimeError(
                    f"OpenTTD startup mode mismatch: expected {expected_start_mode} "
                    f"(intro/menu=0, game=1), received {state.native_game_mode}"
                )

            if args.timetable_mode is not None:
                expected_timetable_mode = {"days": 0, "seconds": 1, "ticks": 2}[args.timetable_mode]
                print(f"Timetable mode request={args.timetable_mode}/{expected_timetable_mode}; bridge={state.native_timetable_mode}")
                if state.native_timetable_mode != expected_timetable_mode:
                    raise RuntimeError(f"OpenTTD did not apply the requested timetable mode {args.timetable_mode}: expected {expected_timetable_mode}, received {state.native_timetable_mode}")

            if state.map_width < 16 or state.map_height < 16:
                raise RuntimeError(f"Invalid map dimensions {state.map_width}x{state.map_height}")
            surface_clear_rows, surface_snow_rows, surface_desert_rows = validate_native_tile_surface_metadata(
                state.tiles[:state.tile_count], state.native_landscape
            )
            if state.airport_count > 128 or state.airports_truncated not in (0, 1):
                raise RuntimeError("OpenTTD published an invalid airport catalog count or truncation flag")
            airport_catalog = list(state.airports[:state.airport_count])
            airport_available_count = sum(bool(airport.flags & 0x02) for airport in airport_catalog)
            airport_types = [airport.type for airport in airport_catalog]
            if len(airport_types) != len(set(airport_types)) or any(
                (airport.flags & 0x01) == 0 or airport.layout_count == 0 or airport.size_x == 0 or
                airport.size_y == 0 or not bytes(airport.name).split(b"\0", 1)[0]
                for airport in airport_catalog
            ):
                raise RuntimeError("OpenTTD airport catalog contains duplicate, disabled or malformed airport records")
            small_airport = next((airport for airport in airport_catalog if airport.type == 0), None)
            if small_airport is None or (small_airport.flags & 0x02) == 0:
                raise RuntimeError("OpenTTD airport catalog did not publish the available small airport fixture")
            if state.rail_type_count > 64 or state.rail_types_truncated not in (0, 1):
                raise RuntimeError("OpenTTD published an invalid rail type catalog count or truncation flag")
            rail_type_catalog = list(state.rail_types[:state.rail_type_count])
            rail_type_ids = [record.type for record in rail_type_catalog]
            if len(rail_type_ids) != len(set(rail_type_ids)) or any(
                (record.flags & 0x01) == 0 or not bytes(record.name).split(b"\0", 1)[0]
                for record in rail_type_catalog
            ):
                raise RuntimeError("OpenTTD rail type catalog contains duplicate or malformed records")
            if state.road_type_count > 64 or state.road_types_truncated not in (0, 1):
                raise RuntimeError("OpenTTD published an invalid road type catalog count or truncation flag")
            road_type_catalog = list(state.road_types[:state.road_type_count])
            road_type_ids = [record.type for record in road_type_catalog]
            if len(road_type_ids) != len(set(road_type_ids)) or any(
                (record.flags & 0x01) == 0 or not bytes(record.name).split(b"\0", 1)[0]
                for record in road_type_catalog
            ):
                raise RuntimeError("OpenTTD road type catalog contains duplicate or malformed records")
            if args.mode == "singleplayer" and not any(record.type == 0 and record.flags & 0x02 for record in road_type_catalog):
                raise RuntimeError("OpenTTD did not publish base road as available to the local company")
            if args.mode == "singleplayer":
                print(f"PASS: native road type catalog includes {len(road_type_catalog)} named types; {sum(bool(record.flags & 0x02) for record in road_type_catalog)} available to the local company")
            available_road_type_ids = {record.type for record in road_type_catalog if record.flags & 0x02}
            road_engines = [engine for engine in state.engines[:state.engine_count] if engine.vehicle_type == 1]
            if any(engine.reserved[1] not in available_road_type_ids for engine in road_engines):
                raise RuntimeError("OpenTTD published a road engine whose native road type is not company-available")
            if args.mode == "singleplayer":
                print(f"PASS: {len(road_engines)} published road engines all match available native road types")
            if args.mode == "singleplayer" and not any(record.type == 0 and record.flags & 0x02 for record in rail_type_catalog):
                raise RuntimeError("OpenTTD did not publish base rail as available to the local company")
            if args.mode == "singleplayer":
                print(f"PASS: native rail type catalog includes {len(rail_type_catalog)} named types; {sum(bool(record.flags & 0x02) for record in rail_type_catalog)} available to the local company")
                unavailable_rail_type = next((record for record in rail_type_catalog if (record.flags & 0x02) == 0), None)
                unavailable_road_type = next((record for record in road_type_catalog if (record.flags & 0x02) == 0), None)
            if not 0 <= state.calendar_month <= 11 or not 1 <= state.calendar_day <= 31:
                raise RuntimeError(f"Bridge published invalid native date {state.calendar_year}-{state.calendar_month + 1}-{state.calendar_day}")
            if state.news_count > 64 or any(
                not bytes(record.headline).split(b"\0", 1)[0] or
                not 0 <= record.month <= 11 or not 1 <= record.day <= 31 or
                any(tile != 0xFFFFFFFF and tile >= state.map_width * state.map_height
                    for tile in (record.ref1_tile, record.ref2_tile))
                for record in state.news[:state.news_count]
            ):
                raise RuntimeError("OpenTTD published invalid native news text, date or reference tile")
            if state.company_valid and state.local_company >= 15:
                raise RuntimeError(f"Bridge published invalid local company ID {state.local_company}")
            if state.finance_year_count != (3 if state.company_valid else 0):
                raise RuntimeError("Native company finance history count does not match company authority")
            finance_years = list(state.finance_years[:state.finance_year_count])
            if any(finance_years[index].economy_year - finance_years[index + 1].economy_year != 1
                   for index in range(len(finance_years) - 1)):
                raise RuntimeError("Native company finance years are not contiguous and newest-first")
            if state.entity_count > MAX_REGION_ENTITIES:
                raise RuntimeError(f"Bridge published invalid native entity count {state.entity_count}")
            if state.vehicle_detail_count > 16384:
                raise RuntimeError(f"Bridge published invalid vehicle detail count {state.vehicle_detail_count}")
            if state.vehicle_detail_count > state.vehicle_count or state.vehicle_details_truncated not in (0, 1):
                raise RuntimeError("Native vehicle detail counts or truncation flag are inconsistent")
            vehicle_ids = {vehicle.id for vehicle in state.vehicles[:state.vehicle_count]}
            if any(vehicle.vehicle_type == 0 and vehicle.role_flags & 0x01 and vehicle.reserved > 4
                   for vehicle in state.vehicles[:state.vehicle_count]):
                raise RuntimeError("Native front train engine has an invalid OpenTTD EngineClass")
            detail_ids = [detail.id for detail in state.vehicle_details[:state.vehicle_detail_count]]
            if len(detail_ids) != len(set(detail_ids)) or any(vehicle_id not in vehicle_ids for vehicle_id in detail_ids):
                raise RuntimeError("Native vehicle details contain duplicate or unmatched vehicle IDs")
            if any(detail.manual_order_count > detail.order_count or detail.current_order_type > 8 or detail.state_flags & ~0x3F or
                   (detail.order_count > 0 and detail.current_order_index >= detail.order_count)
                   for detail in state.vehicle_details[:state.vehicle_detail_count]):
                raise RuntimeError("Native vehicle detail record contains invalid order or state fields")
            if state.vehicle_order_count > 131072 or state.vehicle_orders_truncated not in (0, 1):
                raise RuntimeError("Bridge published invalid vehicle order count or truncation flag")
            detail_by_id = {detail.id: detail for detail in state.vehicle_details[:state.vehicle_detail_count]}
            order_keys = [(order.vehicle_id, order.order_index) for order in state.vehicle_orders[:state.vehicle_order_count]]
            if len(order_keys) != len(set(order_keys)):
                raise RuntimeError("Native vehicle order rows contain duplicate vehicle/index pairs")
            for order in state.vehicle_orders[:state.vehicle_order_count]:
                detail = detail_by_id.get(order.vehicle_id)
                if (detail is None or order.order_index >= detail.order_count or order.order_type > 8 or
                        order.load_type > 7 or order.unload_type > 7 or order.flags & ~0x0F):
                    raise RuntimeError("Native vehicle order row is unmatched or has invalid type/flag values")
                if order.order_type == 7:
                    if (order.condition_variable > 8 or order.condition_comparator > 7 or
                            order.condition_value > 2047 or order.condition_skip_to_order >= detail.order_count or
                            order.condition_reserved != 0):
                        raise RuntimeError("Native conditional order contains an invalid condition or skip target")
                elif any((order.condition_variable, order.condition_comparator,
                          order.condition_skip_to_order, order.condition_reserved, order.condition_value)):
                    raise RuntimeError("Non-conditional vehicle order unexpectedly contains condition metadata")
                if order.depot_order_type & ~0x03 or order.depot_action_type & ~0x07 or order.depot_reserved != 0:
                    raise RuntimeError("Native depot order contains unsupported depot flags")
                if order.order_type != 2 and (order.depot_order_type or order.depot_action_type):
                    raise RuntimeError("Non-depot vehicle order unexpectedly contains depot metadata")
            named_towns = [entity for entity in state.entities[:state.entity_count] if entity.kind == 3]
            if not named_towns or not any(bytes(entity.name).split(b"\0", 1)[0] and entity.metric_a > 0 for entity in named_towns):
                raise RuntimeError("Native snapshot did not include a named town and population metadata")
            town_ids = {entity.id for entity in named_towns}
            house_tiles = [tile for tile in state.tiles[:state.tile_count] if tile.tile_type == 3]
            if not any(tile.parent_id in town_ids for tile in house_tiles):
                raise RuntimeError("Native house tiles were not linked to their authoritative town entity record")
            house_roots = [tile for tile in house_tiles if tile.reserved & HOUSE_NORTH_TILE]
            if not house_roots:
                raise RuntimeError("Native house snapshot did not identify a north/root tile for single-instance rendering")
            for tile in house_tiles:
                if (tile.reserved & HOUSE_STAGE_MASK) > 3 or (tile.reserved & (HOUSE_STADIUM | HOUSE_CHURCH)) == (HOUSE_STADIUM | HOUSE_CHURCH):
                    raise RuntimeError(f"Native house tile {tile.x},{tile.y} has invalid stage or building class metadata")
                if not (tile.reserved & HOUSE_NORTH_TILE) and tile.reserved & (HOUSE_FOOTPRINT_MASK | HOUSE_STADIUM | HOUSE_CHURCH):
                    raise RuntimeError(f"Non-root native house tile {tile.x},{tile.y} unexpectedly carries root-only footprint metadata")
            entity_keys = {(entity.kind, entity.id) for entity in state.entities[:state.entity_count]}
            industry_entities = {entity.id: entity for entity in state.entities[:state.entity_count] if entity.kind == 2}
            industry_type_rows = 0
            native_tree_tiles = [tile for tile in state.tiles[:state.tile_count] if tile.tile_type == 4]
            native_tram_tiles = 0
            if not native_tree_tiles:
                raise RuntimeError("Generated native map did not include a tree tile for tree metadata verification")
            airport_descriptors: dict[int, tuple[int, int]] = {}
            native_field_tiles = 0
            for tile in state.tiles[:state.tile_count]:
                if tile.tile_type == 5 and (1, tile.entity_id) not in entity_keys:
                    raise RuntimeError(f"Native station tile {tile.x},{tile.y} is missing its station entity record")
                if tile.tile_type == 8 and (2, tile.entity_id) not in entity_keys:
                    raise RuntimeError(f"Native industry tile {tile.x},{tile.y} is missing its industry entity record")
                if tile.tile_type == 8 and industry_entities[tile.entity_id].metric_d != tile.reserved:
                    raise RuntimeError(f"Native industry type disagrees between tile and directory records at {tile.x},{tile.y}")
                if tile.tile_type == 8:
                    industry_type_rows += 1
                if tile.tile_type == 2 and tile.feature_flags & 0x02:
                    native_tram_tiles += 1
                    if tile.signal_reserved & ~0x0F or (tile.signal_reserved & 0x0F) == 0:
                        raise RuntimeError(f"Native tram tile {tile.x},{tile.y} has invalid tram RoadBits {tile.signal_reserved:#x}")
                if tile.tile_type == 5 and tile.station_type == 1:
                    if tile.reserved > 7:
                        raise RuntimeError(f"Native airport tile {tile.x},{tile.y} has invalid rotation {tile.reserved}")
                    descriptor = (tile.raw_type, tile.reserved)
                    previous = airport_descriptors.setdefault(tile.entity_id, descriptor)
                    if previous != descriptor:
                        raise RuntimeError(f"Native airport {tile.entity_id} has inconsistent type/rotation across its tiles")
                if tile.tile_type == 4:
                    tree_growth = tile.parent_id & 0x7
                    tree_count = ((tile.parent_id >> 3) & 0x3) + 1
                    tree_ground = (tile.parent_id >> 5) & 0x7
                    tree_density = (tile.parent_id >> 8) & 0x3
                    if tile.entity_id > 255 or tree_growth > 6 or not 1 <= tree_count <= 4 or tree_ground > 4 or tree_density > 3:
                        raise RuntimeError(f"Native tree tile {tile.x},{tile.y} has invalid type/growth/density metadata")
                if tile.tile_type == 0 and (tile.reserved & 0x07) == 3:
                    native_field_tiles += 1
                    fence_types = [(tile.parent_id >> (side * 3)) & 0x07 for side in range(4)]
                    if tile.entity_id > 15 or any(fence_type > 6 for fence_type in fence_types):
                        raise RuntimeError(f"Native field tile {tile.x},{tile.y} has invalid field stage or fence metadata")
            if industry_type_rows == 0:
                raise RuntimeError("Native region contained no industry tile for industry type metadata verification")
            if native_field_tiles == 0:
                raise RuntimeError("Native generated map region contained no field tile for crop/fence metadata verification")
            native_date = (state.calendar_year, state.calendar_month + 1, state.calendar_day)
            native_company = (state.company_valid, state.local_company, state.company_money, state.company_loan)
            tile = state.tiles[0]
            snapshot_dimensions = (state.map_width, state.map_height)
            build_tile = next(
                (candidate for candidate in state.tiles if candidate.tile_type == 0 and candidate.slope == 0),
                None,
            )
            if build_tile is None:
                raise RuntimeError("Snapshot did not contain a clear, flat test tile")
            blocked_tile = next(
                ((candidate.x, candidate.y) for candidate in state.tiles if candidate.tile_type == 3),
                None,
            )
            if blocked_tile is None:
                raise RuntimeError("Snapshot did not contain a native house tile for a rejected construction test")
            clear_tiles = {
                (candidate.x, candidate.y): candidate
                for candidate in state.tiles if candidate.tile_type == 0 and candidate.slope == 0
            }
            all_clear_tiles = {(candidate.x, candidate.y): candidate for candidate in state.tiles if candidate.tile_type == 0}
            road_pair = next(
                (((x, y), (x + 1, y)) for x, y in clear_tiles
                 if (x + 1, y) in clear_tiles
                 and (x, y) != (build_tile.x, build_tile.y)
                 and (x + 1, y) != (build_tile.x, build_tile.y)),
                None,
            )
            if road_pair is None:
                raise RuntimeError("Snapshot did not contain two adjacent clear, flat road test tiles")
            rail_pair = next(
                (((x, y), (x + 1, y)) for x, y in clear_tiles
                 if (x + 1, y) in clear_tiles
                 and (x, y) != (build_tile.x, build_tile.y)
                 and (x + 1, y) != (build_tile.x, build_tile.y)
                 and (x, y) not in road_pair
                 and (x + 1, y) not in road_pair),
                None,
            )
            if rail_pair is None:
                raise RuntimeError("Snapshot did not contain another adjacent clear, flat rail test pair")
            station_pair = next(
                (((x, y), (x + 1, y)) for x, y in clear_tiles
                 if (x + 1, y) in clear_tiles
                 and (x, y) not in road_pair and (x + 1, y) not in road_pair
                 and (x, y) not in rail_pair and (x + 1, y) not in rail_pair
                 and (x, y) != (build_tile.x, build_tile.y)
                 and (x + 1, y) != (build_tile.x, build_tile.y)),
                None,
            )
            if station_pair is None:
                raise RuntimeError("Snapshot did not contain a third adjacent clear, flat station test pair")
            station_rectangle = next(
                (tuple((x + dx, y + dy) for dy in range(2) for dx in range(3)) for x, y in clear_tiles
                 if all((x + dx, y + dy) in clear_tiles for dy in range(2) for dx in range(3))
                 and all((x + dx, y + dy) not in road_pair and (x + dx, y + dy) not in rail_pair
                         and (x + dx, y + dy) != (build_tile.x, build_tile.y)
                         for dy in range(2) for dx in range(3))),
                None,
            )
            if station_rectangle is None:
                raise RuntimeError("Snapshot did not contain a clear, flat 3x2 rectangle for a two-platform station")
            station_pair = (station_rectangle[0], station_rectangle[1])
            second_station_pair = next(
                (((x, y), (x, y + 1)) for x, y in clear_tiles
                 if (x, y + 1) in clear_tiles
                 and (x, y) not in road_pair and (x, y + 1) not in road_pair
                 and (x, y) not in rail_pair and (x, y + 1) not in rail_pair
                 and (x, y) not in station_rectangle and (x, y + 1) not in station_rectangle
                 and abs(x - station_pair[0][0]) + abs(y - station_pair[0][1]) > 20),
                None,
            )
            if second_station_pair is None:
                raise RuntimeError("Snapshot did not contain a separate clear pair for a second native rail station")
            used_tiles = set(road_pair) | set(rail_pair) | set(station_rectangle) | set(second_station_pair) | {(build_tile.x, build_tile.y)}
            hq_rectangle = next(
                (tuple((x + dx, y + dy) for dy in range(2) for dx in range(2)) for x, y in clear_tiles
                 if all((x + dx, y + dy) in clear_tiles and (x + dx, y + dy) not in used_tiles
                        for dy in range(2) for dx in range(2))),
                None,
            )
            if hq_rectangle is None:
                raise RuntimeError("Snapshot did not contain an unused 2x2 clear footprint for a native company HQ")
            tree_to_clear = next((item for item in native_tree_tiles if (item.x, item.y) not in used_tiles), None)
            if tree_to_clear is None:
                raise RuntimeError("Snapshot did not contain a tree tile for native demolition verification")
            terraform_tiles = sorted(
                ((x, y) for x, y in clear_tiles if x > 8 and y > 8 and (x, y) not in used_tiles
                 and (x + 1, y) not in used_tiles and (x, y + 1) not in used_tiles),
                key=lambda point: min(point[0], point[1], state.map_width - point[0] - 1, state.map_height - point[1] - 1),
                reverse=True,
            )
            if not terraform_tiles:
                raise RuntimeError("Snapshot did not contain a separate clear tile for native terraform verification")
            level_land_pair = next(
                (((x, y), (x + 1, y)) for x, y in all_clear_tiles
                 if (x + 1, y) in all_clear_tiles and (x, y) not in used_tiles and (x + 1, y) not in used_tiles
                 and all_clear_tiles[(x, y)].corner_north_height < all_clear_tiles[(x + 1, y)].corner_north_height),
                None,
            )
            if level_land_pair is None:
                raise RuntimeError("Snapshot did not contain adjacent clear tiles at different heights for native leveling")
            depot_tile = next((point for point in clear_tiles if point not in used_tiles), None)
            if depot_tile is None:
                raise RuntimeError("Snapshot did not contain an additional clear tile for a native train depot")
            road_depot_tile = next((point for point in clear_tiles if point not in used_tiles and point != depot_tile), None)
            if road_depot_tile is None:
                raise RuntimeError("Snapshot did not contain a separate clear tile for a native road depot")
            terraform_tile = terraform_tiles[0]
            road_start = road_pair[0]
            road_end = road_pair[1]
            first_tile_info = (tile.x, tile.y, tile.tile_type, tile.slope)
            single_rail_tile = (build_tile.x, build_tile.y)

            def request_command(kind: int, argument: int, x: int, y: int, end_x: int | None = None, end_y: int | None = None, filename: str | None = None, command_width: int | None = None, command_height: int | None = None, command_new_game_options: dict[str, int] | None = None, setting_name: str | None = None) -> tuple[int, int, int, int]:
                nonlocal sequence
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                nonlocal owns_request_mutex
                owns_request_mutex = True
                sequence += 1
                state.request_x = x
                state.request_y = y
                state.request_width = (x if end_x is None else end_x) if command_width is None else command_width
                state.request_height = (y if end_y is None else end_y) if command_height is None else command_height
                state.request_argument = argument
                state.request_filename = filename.encode("utf-8") if filename else b""
                state.request_game_option_name = setting_name.encode("utf-8") if setting_name else b""
                for name, value in (command_new_game_options or {}).items():
                    setattr(state.new_game_settings, name, value)
                state.request_kind = kind
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                command_deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < command_deadline:
                    time.sleep(0.02)
                response_ready = state.response_sequence == sequence
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not response_ready or state.status != 4:
                    raise TimeoutError(
                        f"Command request kind {kind} did not complete "
                        f"(response={state.response_sequence}, sequence={sequence}, status={state.status}, "
                        f"kind={state.request_kind}, process_exit={process.poll()})"
                    )
                return state.command_result, state.command_error, state.command_cost, state.command_extra_error

            def request_refit_options(vehicle_id: int) -> list[RefitOptionRecord]:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x = vehicle_id
                state.request_y = 0
                state.request_argument = 0
                state.request_kind = 45
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = state.response_sequence == sequence and state.status == 8 and state.refit_option_count <= 16384
                options = list(state.refit_options[:state.refit_option_count]) if ready else []
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready or state.refit_options_vehicle_id != vehicle_id:
                    raise TimeoutError("Native refit option query did not complete for the requested vehicle")
                return options

            def request_entity_directory(kind: int = 0, offset: int = 0, limit: int = MAX_REGION_ENTITIES) -> tuple[int, list[NativeEntityRecord]]:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x = kind
                state.request_y = offset
                state.request_argument = limit
                state.request_kind = 46
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = state.response_sequence == sequence and state.status == 9 and state.entity_count <= MAX_REGION_ENTITIES
                total = state.entity_directory_total_count if ready else 0
                rows = list(state.entities[:state.entity_count]) if ready else []
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready or state.entity_directory_offset != offset:
                    raise TimeoutError("Native entity directory request did not complete at the requested offset")
                return total, rows

            def request_file_page(file_type: int, offset: int = 0, kind: int = 16,
                                  entry_name: str = "") -> tuple[list[tuple[str, int]], int, int]:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_kind = kind
                state.request_x = offset if kind == 16 else 0
                state.request_argument = file_type
                state.request_filename = entry_name.encode("utf-8")
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = state.response_sequence == sequence and state.status == 5 and state.savegame_count <= 128
                entries = [(bytes(state.savegames[i].name).split(b"\\0", 1)[0].decode("utf-8"), state.savegames[i].modified_time) for i in range(state.savegame_count)] if ready else []
                response_offset = state.savegame_offset if ready else 0
                total_count = state.savegame_total_count if ready else 0
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready:
                    raise TimeoutError("OpenTTD savegame list request did not complete")
                if response_offset != offset:
                    raise RuntimeError(f"OpenTTD returned file catalog offset {response_offset}, requested {offset}")
                if len(entries) > 128 or total_count < response_offset + len(entries):
                    raise RuntimeError(f"OpenTTD returned inconsistent paged file catalog metadata: offset={response_offset}, page={len(entries)}, total={total_count}")
                return entries, response_offset, total_count

            def request_file_entries(file_type: int = 0, kind: int = 16, entry_name: str = "") -> list[tuple[str, int]]:
                return request_file_page(file_type, 0, kind, entry_name)[0]

            def request_file_entries_all(file_type: int) -> list[tuple[str, int]]:
                page, offset, total = request_file_page(file_type)
                entries = list(page)
                while offset + len(page) < total:
                    offset += 128
                    page, page_offset, page_total = request_file_page(file_type, offset)
                    if page_offset != offset or page_total != total or not page:
                        raise RuntimeError(f"OpenTTD file catalog stopped making progress at offset {offset}")
                    entries.extend(page)
                if len(entries) != total:
                    raise RuntimeError(f"OpenTTD file catalog returned {len(entries)} entries for total {total}")
                return entries

            def request_savegame_list(file_type: int = 0) -> list[str]:
                return [name for name, modified_time in request_file_entries_all(file_type) if modified_time != -(1 << 63)]

            def request_browse_directory(file_type: int, entry_name: str) -> list[tuple[str, int]]:
                return request_file_entries(file_type, 65, entry_name)

            def request_browse_directory_all(file_type: int, entry_name: str) -> list[tuple[str, int]]:
                request_browse_directory(file_type, entry_name)
                return request_file_entries_all(file_type)

            def file_entry_matches(name: str, expected_name: str) -> bool:
                return name == expected_name or name.endswith("\\" + expected_name) or Path(name).name == expected_name

            def request_snapshot(x: int = 1, y: int = 1) -> None:
                nonlocal sequence, owns_request_mutex
                region_width = min(128, state.map_width)
                region_height = min(128, state.map_height)
                x = max(0, min(x, max(0, state.map_width - region_width)))
                y = max(0, min(y, max(0, state.map_height - region_height)))
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x = x
                state.request_y = y
                state.request_width = region_width
                state.request_height = region_height
                state.request_argument = 0
                state.request_kind = 1
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                snapshot_deadline = time.monotonic() + 15
                while state.response_sequence != sequence and time.monotonic() < snapshot_deadline:
                    time.sleep(0.02)
                ready = state.response_sequence == sequence and state.status == 1
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready:
                    raise TimeoutError(
                        "Post-command authoritative snapshot did not complete: "
                        f"request={state.request_sequence}, response={state.response_sequence}, "
                        f"kind={state.request_kind}, status={state.status}, process_exit={process.poll()}"
                    )

            def native_terrain_signature() -> tuple[tuple[int, ...], ...]:
                return tuple(
                    (
                        tile.slope,
                        tile.corner_north_height, tile.corner_east_height,
                        tile.corner_south_height, tile.corner_west_height,
                    )
                    for tile in state.tiles[:state.tile_count]
                )

            if args.mode == "singleplayer" and unavailable_rail_type is not None:
                money_before_rail_type_probe = state.company_money
                rejected_rail_type_result, rejected_rail_type_error, _, _ = request_command(
                    2, unavailable_rail_type.type << 8, single_rail_tile[0], single_rail_tile[1]
                )  # BuildSingleRail with a loaded but unavailable rail type in the high payload byte.
                if rejected_rail_type_result != 0 or rejected_rail_type_error == NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError(f"OpenTTD did not reject the unavailable selected rail type: {rejected_rail_type_result}/{rejected_rail_type_error}")
                request_snapshot()
                target_after_rejected_type = next((state.tiles[index] for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) == single_rail_tile), None)
                if target_after_rejected_type is None or target_after_rejected_type.rail_track_bits != 0 or state.company_money != money_before_rail_type_probe:
                    raise RuntimeError("Unavailable rail type request changed the map or company cash")
                print(f"PASS: OpenTTD rejected unavailable native rail type {unavailable_rail_type.type} without map or cash changes")

            if args.mode == "singleplayer" and unavailable_road_type is not None:
                request_snapshot()
                probe_tile = next(((tile.x, tile.y) for tile in state.tiles[:state.tile_count]
                    if tile.tile_type == 0 and tile.slope == 0), None)
                if probe_tile is None:
                    raise RuntimeError("No clear flat tile available for the unavailable road type probe")
                before = next(tile for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) == probe_tile)
                before_money = state.company_money
                rejected_result, rejected_error, _, _ = request_command(
                    4, unavailable_road_type.type << 8, *probe_tile
                )  # BuildRoadLong with a loaded but unavailable native road/tram ID.
                if rejected_result != 0 or rejected_error == NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError(f"OpenTTD did not reject unavailable road type {unavailable_road_type.type}: {rejected_result}/{rejected_error}")
                request_snapshot()
                after = next((tile for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) == probe_tile), None)
                if after is None or after.road_bits != before.road_bits or after.road_type != before.road_type or state.company_money != before_money:
                    raise RuntimeError("Unavailable road type request changed the map or company cash")
                print(f"PASS: OpenTTD rejected unavailable native road/tram type {unavailable_road_type.type} without map or cash changes")

            def load_scenario_transition(
                edit_mode: bool, previous_generation: int,
                expected_signature: tuple[tuple[int, ...], ...] | None = None,
                scenario_name: str | None = None,
            ) -> tuple[int, tuple[tuple[int, ...], ...]]:
                request_argument = 0x101 if edit_mode else 1
                result, error, _, _ = request_command(
                    18, request_argument, 0, 0, filename=scenario_name or scenario_fixture_name
                )
                mode_name = "Edit Scenario" if edit_mode else "Play Scenario"
                if result != 1:
                    load_error = bytes(state.command_error_text).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                    load_extra = bytes(state.command_extra_error_text).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                    raise RuntimeError(
                        f"OpenTTD rejected the valid fixture for {mode_name}: {result}/{error:#x} "
                        f"{load_error} {load_extra}"
                    )
                fixture_dimensions = (256, 256)
                deadline = time.monotonic() + 15
                snapshot_observed = False
                while time.monotonic() < deadline:
                    time.sleep(0.2)
                    try:
                        request_snapshot(0, 0)
                    except TimeoutError:
                        continue
                    snapshot_observed = True
                    if state.map_generation == previous_generation or state.tile_count == 0:
                        continue
                    if edit_mode and (
                        (state.map_width, state.map_height) != fixture_dimensions or state.company_valid
                    ):
                        continue
                    break
                if (not snapshot_observed or state.map_generation == previous_generation or
                        state.tile_count == 0):
                    raise TimeoutError(
                        f"OpenTTD did not publish the fixture after {mode_name}: "
                        f"generation={previous_generation}->{state.map_generation}, "
                        f"size={state.map_width}x{state.map_height}, tiles={state.tile_count}, "
                        f"response={state.response_sequence}, request={state.request_sequence}, "
                        f"status={state.status}, process={process.poll()}"
                    )
                dimensions = (state.map_width, state.map_height)
                if dimensions != fixture_dimensions:
                    raise RuntimeError(f"{mode_name} loaded unexpected dimensions: {dimensions}, expected {fixture_dimensions}")
                signature = native_terrain_signature()
                if expected_signature is not None and signature != expected_signature:
                    raise RuntimeError(f"{mode_name} did not load the same native scenario terrain")
                if edit_mode:
                    if state.company_valid:
                        raise RuntimeError("Scenario Editor retained an active company")
                    out_of_bounds = [
                        (tile.x, tile.y) for tile in state.tiles[:state.tile_count]
                        if tile.x >= state.map_width or tile.y >= state.map_height
                    ]
                    if out_of_bounds:
                        raise RuntimeError(f"Scenario Editor published out-of-bounds tiles: {out_of_bounds[:8]}")
                return state.map_generation, signature

            if args.file_catalogs_only:
                if args.mode != "singleplayer":
                    raise RuntimeError("--file-catalogs-only requires --mode singleplayer")
                saves = request_savegame_list(0)
                scenarios = request_savegame_list(1)
                heightmaps = request_savegame_list(2)
                if any(not name.lower().endswith((".sav", ".sv1", ".sv2", ".ss1")) for name in saves):
                    raise RuntimeError(f"Native savegame catalog returned an invalid file: {saves}")
                if any(not name.lower().endswith((".scn", ".sv0", ".ss0")) for name in scenarios):
                    raise RuntimeError(f"Native scenario catalog returned a non-scenario file: {scenarios}")
                if any(not name.lower().endswith((".png", ".bmp")) for name in heightmaps):
                    raise RuntimeError(f"Native heightmap catalog returned a non-heightmap file: {heightmaps}")
                if not any(name.endswith("\\" + fixture_name) for name in heightmaps):
                    raise RuntimeError(f"Native heightmap catalog omitted fixture {fixture_name}: {heightmaps}")
                first_page, first_offset, total_entries = request_file_page(2)
                if first_offset != 0 or total_entries <= 128 or len(first_page) != 128:
                    raise RuntimeError(f"Native heightmap catalog did not expose a full first page: offset={first_offset}, page={len(first_page)}, total={total_entries}")
                all_entries = list(first_page)
                next_offset = 128
                while next_offset < total_entries:
                    page, page_offset, page_total = request_file_page(2, next_offset)
                    if page_offset != next_offset or page_total != total_entries or not page:
                        raise RuntimeError(f"Native heightmap catalog paging did not advance cleanly at {next_offset}: offset={page_offset}, page={len(page)}, total={page_total}")
                    all_entries.extend(page)
                    next_offset += 128
                all_names = [name for name, _ in all_entries]
                all_basenames = {Path(name).name for name in all_names}
                if len(all_names) != total_entries or len(set(all_names)) != total_entries or not set(paged_heightmap_names).issubset(all_basenames):
                    duplicates = sorted(name for name in set(all_names) if all_names.count(name) > 1)
                    missing = sorted(set(paged_heightmap_names) - set(all_names))
                    raise RuntimeError(f"Native heightmap catalog paging omitted or duplicated entries: rows={len(all_names)}, unique={len(set(all_names))}, total={total_entries}, duplicates={duplicates[:8]}, missing={missing[:8]}")
                print(f"PASS: native heightmap catalog paged all {total_entries} entries without gaps or duplicates")
                heightmap_entries = request_file_entries_all(2)
                nested_heightmap_entry = next((name for name, modified_time in heightmap_entries
                    if file_entry_matches(name, nested_heightmap_dir.name) and modified_time == -(1 << 63)), None)
                if nested_heightmap_entry is None:
                    raise RuntimeError(f"Native heightmap catalog omitted nested directory {nested_heightmap_dir.name}: {heightmap_entries}")
                missing_scenario, missing_error, _, _ = request_command(18, 1, 0, 0, filename="ttd3d_missing_fixture.scn")
                if missing_scenario != 0 or missing_error != 0xFFFFFFFD:
                    raise RuntimeError(f"Native scenario loader accepted a missing scenario: {missing_scenario}/{missing_error}")
                nested_entries = request_browse_directory(2, nested_heightmap_entry)
                nested_heightmap_file = next((name for name, modified_time in nested_entries
                    if file_entry_matches(name, fixture_name) and modified_time != -(1 << 63)), None)
                if nested_heightmap_file is None:
                    raise RuntimeError(f"Browsing the native heightmap directory did not reveal {fixture_name}: {nested_entries}")
                if not any(name.endswith("\\" + empty_scenario_fixture_name) for name in scenarios):
                    raise RuntimeError(f"Native scenario catalog omitted valid empty fixture {empty_scenario_fixture_name}: {scenarios}")
                previous_generation = state.map_generation
                heightmap_result, heightmap_error, _, _ = request_command(18, 2, 0, 0, filename=nested_heightmap_file)
                if heightmap_result != 1:
                    raise RuntimeError(f"OpenTTD did not accept the selected native heightmap: {heightmap_result}/{heightmap_error}")
                generation_deadline = time.monotonic() + 60
                while state.map_generation == previous_generation and time.monotonic() < generation_deadline:
                    time.sleep(0.2)
                    try:
                        request_snapshot(0, 0)
                    except TimeoutError:
                        continue
                if state.map_generation == previous_generation or state.tile_count == 0:
                    raise TimeoutError("OpenTTD did not publish a generated map after loading the selected heightmap")
                root_entries = request_browse_directory_all(2, "..")
                if not any(name.endswith("\\heightmap\\" + fixture_name) and modified_time != -(1 << 63) for name, modified_time in root_entries):
                    raise RuntimeError(f"Browsing to the parent heightmap folder failed to restore {fixture_name}: {root_entries}")
                heights = {tile.corner_north_height for tile in state.tiles[:state.tile_count]}
                if len(heights) < 2:
                    raise RuntimeError("Native heightmap generation did not produce varied terrain heights")
                heightmap_signature = native_terrain_signature()
                empty_generation, empty_signature = load_scenario_transition(
                    True, state.map_generation, scenario_name=empty_scenario_fixture_name
                )
                if empty_signature == heightmap_signature:
                    raise RuntimeError("Edit Scenario left the generated heightmap unchanged")
                if args.scenario_editor_only:
                    if state.native_game_mode != 2:
                        raise RuntimeError(f"Water-class conformance did not remain in Scenario Editor: mode={state.native_game_mode}")

                    def verify_editor_water_kind(water_kind: int, native_class: int, require_zero_height: bool) -> None:
                        terraformed_sea_level_fixture = False
                        candidates = [type(tile).from_buffer_copy(tile) for tile in state.tiles[:state.tile_count]
                                      if tile.tile_type == 0 and tile.x > 1 and tile.y > 1 and
                                      tile.x < state.map_width - 2 and tile.y < state.map_height - 2 and
                                      (not require_zero_height or (tile.slope == 0 and
                                       tile.corner_north_height == tile.corner_east_height ==
                                       tile.corner_south_height == tile.corner_west_height == 0))]
                        if require_zero_height and not candidates:
                            sea_level_land = None
                            sea_water = None
                            lower_candidates = []
                            region_width = min(128, state.map_width)
                            region_height = min(128, state.map_height)
                            for region_y in range(0, state.map_height, region_height):
                                for region_x in range(0, state.map_width, region_width):
                                    request_snapshot(region_x, region_y)
                                    inside_map = lambda tile: (tile.x > 1 and tile.y > 1 and
                                        tile.x < state.map_width - 2 and tile.y < state.map_height - 2)
                                    in_bounds = lambda tile: (tile.x > 1 and tile.y > 1 and
                                        tile.x < state.map_width - 2 and tile.y < state.map_height - 2 and tile.slope == 0 and
                                        tile.corner_north_height == tile.corner_east_height ==
                                        tile.corner_south_height == tile.corner_west_height == 0)
                                    sea_level_land = next((type(tile).from_buffer_copy(tile)
                                        for tile in state.tiles[:state.tile_count]
                                        if tile.tile_type == 0 and in_bounds(tile)), None)
                                    lower_candidates.extend(
                                        type(tile).from_buffer_copy(tile)
                                        for tile in state.tiles[:state.tile_count]
                                        if tile.tile_type == 0 and inside_map(tile) and tile.slope == 0 and
                                        tile.corner_north_height == tile.corner_east_height ==
                                        tile.corner_south_height == tile.corner_west_height and
                                        tile.corner_north_height > 0
                                    )
                                    if sea_level_land is None:
                                        sea_water = next((type(tile).from_buffer_copy(tile)
                                            for tile in state.tiles[:state.tile_count]
                                            if tile.tile_type == 6 and (tile.reserved & 0x07) == 0 and
                                            ((tile.reserved >> 3) & 0x03) == 0 and in_bounds(tile)), None)
                                    if sea_level_land is not None or sea_water is not None:
                                        break
                                if sea_level_land is not None or sea_water is not None:
                                    break
                            if sea_level_land is None and sea_water is None:
                                lower_candidates.sort(key=lambda tile: (tile.corner_north_height,
                                    abs(tile.x - state.map_width // 2) + abs(tile.y - state.map_height // 2), tile.y, tile.x))
                                for candidate in lower_candidates[:64]:
                                    candidate_ok = True
                                    for corner in (0x08, 0x04, 0x02, 0x01):  # N, E, S, W
                                        lower_result, lower_error, _, _ = request_command(
                                            19, corner, candidate.x, candidate.y)
                                        if lower_result != 1:
                                            candidate_ok = False
                                            break
                                        request_snapshot(candidate.x, candidate.y)
                                        lowered = next((type(tile).from_buffer_copy(tile)
                                            for tile in state.tiles[:state.tile_count]
                                            if (tile.x, tile.y) == (candidate.x, candidate.y)), None)
                                        if lowered is None or lowered.tile_type != 0:
                                            candidate_ok = False
                                            break
                                    if candidate_ok:
                                        request_snapshot(candidate.x, candidate.y)
                                        lowered = next((type(tile).from_buffer_copy(tile)
                                            for tile in state.tiles[:state.tile_count]
                                            if (tile.x, tile.y) == (candidate.x, candidate.y)), None)
                                        if lowered is not None and lowered.slope == 0 and (
                                            lowered.corner_north_height == lowered.corner_east_height ==
                                            lowered.corner_south_height == lowered.corner_west_height == 0
                                        ):
                                            sea_level_land = lowered
                                            terraformed_sea_level_fixture = True
                                            break
                                if sea_level_land is None:
                                    raise RuntimeError(
                                        "OpenTTD could not terraform any of 64 flat editor tiles to zero height "
                                        "for native Sea conformance"
                                    )
                            if sea_level_land is None and sea_water is not None:
                                clear_sea_result, clear_sea_error, _, _ = request_command(
                                    55, 0, sea_water.x, sea_water.y, sea_water.x, sea_water.y)
                                if clear_sea_result != 1:
                                    raise RuntimeError(f"Could not expose sea-level land for Scenario Editor sea construction: {clear_sea_result}/{clear_sea_error}")
                                request_snapshot(sea_water.x, sea_water.y)
                                sea_level_land = next((type(tile).from_buffer_copy(tile)
                                    for tile in state.tiles[:state.tile_count]
                                    if (tile.x, tile.y) == (sea_water.x, sea_water.y) and
                                    tile.tile_type == 0 and in_bounds(tile)), None)
                            if sea_level_land is not None:
                                candidates = [sea_level_land]
                        candidates.sort(key=lambda tile: (abs(tile.x - state.map_width // 2) +
                                                          abs(tile.y - state.map_height // 2), tile.y, tile.x))
                        selected = None
                        quoted_cost = 0
                        request_argument = (water_kind << 2) | 2
                        for candidate in candidates[:1024]:
                            quote_result, _, quote_cost, _ = request_command(
                                70, request_argument, candidate.x, candidate.y, candidate.x, candidate.y)
                            if quote_result == 1:
                                selected, quoted_cost = candidate, quote_cost
                                break
                        if selected is None:
                            if native_class == 0 and not candidates:
                                invalid_site = next((type(tile).from_buffer_copy(tile)
                                    for tile in state.tiles[:state.tile_count]
                                    if tile.tile_type == 0 and tile.x > 1 and tile.y > 1 and
                                    tile.x < state.map_width - 2 and tile.y < state.map_height - 2), None)
                                if invalid_site is not None:
                                    request_snapshot(invalid_site.x, invalid_site.y)
                                    before_invalid = next((type(tile).from_buffer_copy(tile)
                                        for tile in state.tiles[:state.tile_count]
                                        if (tile.x, tile.y) == (invalid_site.x, invalid_site.y)), None)
                                    sea_result, sea_error, sea_cost, _ = request_command(
                                        70, request_argument, invalid_site.x, invalid_site.y, invalid_site.x, invalid_site.y)
                                    request_snapshot(invalid_site.x, invalid_site.y)
                                    after_invalid = next((tile for tile in state.tiles[:state.tile_count]
                                        if (tile.x, tile.y) == (invalid_site.x, invalid_site.y)), None)
                                    if (before_invalid is None or after_invalid is None or
                                            (before_invalid.tile_type, before_invalid.slope, before_invalid.reserved) !=
                                            (after_invalid.tile_type, after_invalid.slope, after_invalid.reserved)):
                                        raise RuntimeError(f"OpenTTD Sea quote changed editor terrain: "
                                            f"{sea_result}/{sea_error}, before={None if before_invalid is None else (before_invalid.tile_type, before_invalid.slope)}, "
                                            f"after={None if after_invalid is None else (after_invalid.tile_type, after_invalid.slope)}")
                                    if sea_result == 1:
                                        selected, quoted_cost = invalid_site, sea_cost
                                    else:
                                        print("PARTIAL: native Sea editor command rejected the available terrain without side effects; this fixture has no valid positive placement site.")
                                        return
                            if selected is None:
                                raise RuntimeError(f"OpenTTD rejected all {min(1024, len(candidates))} Scenario Editor water sites for class {native_class}")
                        request_snapshot(selected.x, selected.y)
                        before = next((tile for tile in state.tiles[:state.tile_count]
                                       if (tile.x, tile.y) == (selected.x, selected.y)), None)
                        if before is None or before.tile_type != selected.tile_type or before.slope != selected.slope:
                            raise RuntimeError("Scenario Editor water quote changed native terrain")
                        build_result, build_error, build_cost, _ = request_command(
                            70, water_kind << 2, selected.x, selected.y, selected.x, selected.y)
                        if build_result != 1 or build_cost != quoted_cost:
                            raise RuntimeError(f"OpenTTD failed native water class {native_class} build: {build_result}/{build_error}, quote/build={quoted_cost}/{build_cost}")
                        request_snapshot(selected.x, selected.y)
                        water_tile = next((tile for tile in state.tiles[:state.tile_count]
                                           if (tile.x, tile.y) == (selected.x, selected.y)), None)
                        expected_water_class = native_class
                        if (native_class == 0 and selected.tile_type == 0 and
                                selected.corner_north_height != 0):
                            expected_water_class = 1  # OpenTTD falls through from Sea to Canal above sea level.
                        if (water_tile is None or water_tile.tile_type != 6 or (water_tile.reserved & 0x07) != 0 or
                                ((water_tile.reserved >> 3) & 0x03) != expected_water_class):
                            raise RuntimeError(f"OpenTTD water class {native_class} did not converge in native tile metadata: "
                                f"expected class={expected_water_class}, tile={None if water_tile is None else (water_tile.tile_type, water_tile.raw_type, water_tile.reserved, water_tile.slope)}")
                        clear_result, clear_error, _, _ = request_command(
                            55, 0, selected.x, selected.y, selected.x, selected.y)
                        if clear_result != 1:
                            raise RuntimeError(f"OpenTTD could not clear Scenario Editor water class {native_class}: {clear_result}/{clear_error}")
                        request_snapshot(selected.x, selected.y)
                        cleared = next((tile for tile in state.tiles[:state.tile_count]
                                        if (tile.x, tile.y) == (selected.x, selected.y)), None)
                        if cleared is None or cleared.tile_type == 6:
                            raise RuntimeError(f"OpenTTD failed to clear Scenario Editor water class {native_class}")
                        fixture_source = " via native corner terraform" if terraformed_sea_level_fixture else ""
                        print(f"PASS: Scenario Editor water request class={native_class} produced native class={expected_water_class}{fixture_source}; quote/build={quoted_cost}/{build_cost}, clear verified at {(selected.x, selected.y)}")

                    verify_editor_water_kind(2, 2, False)  # WaterClass::River; accepts flat or inclined land.
                    verify_editor_water_kind(1, 0, True)   # WaterClass::Sea; requires sea-level flat land.
                    industry_types = list(state.industry_types[:state.industry_type_count])
                    if not industry_types or state.industry_types_truncated:
                        raise RuntimeError("Scenario Editor native snapshot omitted or truncated the industry type catalog")
                    available_industries = [item for item in industry_types
                                            if item.flags & 0x03 == 0x03 and item.layout_count > 0 and
                                            bytes(item.name).split(b"\0", 1)[0]]
                    if not available_industries:
                        raise RuntimeError("Scenario Editor has no enabled native industry type for the fixture landscape")
                    available_industries.sort(key=lambda item: item.layout_count <= 1)
                    multi_layout_types = [item for item in available_industries if item.layout_count > 1]
                    editor_town_result, editor_town_error, _, _ = request_command(62, 0, 64, 64)
                    if editor_town_result != 1:
                        raise RuntimeError(f"Could not prepare a town for native industry placement: {editor_town_error:#x}")
                    request_snapshot(64, 64)
                    industry_sites = [type(tile).from_buffer_copy(tile) for tile in state.tiles[:state.tile_count]
                                      if tile.tile_type == 0 and tile.x > 2 and tile.y > 2 and
                                      tile.x < state.map_width - 3 and tile.y < state.map_height - 3]
                    if industry_sites:
                        invalid_site = industry_sites[0]
                        invalid_record = available_industries[0]
                        before_money = state.company_money
                        before_tile = next(tile for tile in state.tiles[:state.tile_count]
                                           if (tile.x, tile.y) == (invalid_site.x, invalid_site.y))
                        before_tile_state = (before_tile.tile_type, before_tile.slope, before_tile.reserved,
                                             before_tile.entity_id)
                        invalid_result, invalid_error, _, _ = request_command(
                            86, invalid_record.type | (invalid_record.layout_count << 8), invalid_site.x, invalid_site.y)
                        if invalid_result != 0 or invalid_error != INVALID_REQUEST:
                            raise RuntimeError(f"OpenTTD accepted out-of-range industry layout {invalid_record.layout_count}: {invalid_result}/{invalid_error:#x}")
                        request_snapshot(invalid_site.x, invalid_site.y)
                        after_tile = next((tile for tile in state.tiles[:state.tile_count]
                                           if (tile.x, tile.y) == (invalid_site.x, invalid_site.y)), None)
                        after_tile_state = None if after_tile is None else (after_tile.tile_type, after_tile.slope,
                                                                           after_tile.reserved, after_tile.entity_id)
                        if after_tile_state != before_tile_state or state.company_money != before_money:
                            raise RuntimeError("Rejected industry layout changed native tile state or company money")
                    placed_industry = None
                    last_industry_error = 0
                    for industry in available_industries[:12]:
                        for site in industry_sites[:32]:
                            layout_limit = min(industry.layout_count, 3)
                            layouts = list(range(1, layout_limit)) + [0] if layout_limit > 1 else [0]
                            for layout in layouts:
                                result, error, cost, _ = request_command(
                                    86, industry.type | (layout << 8), site.x, site.y)
                                if result == 1:
                                    placed_industry = (industry, site, layout, cost)
                                    break
                                last_industry_error = error
                            if placed_industry:
                                break
                        if placed_industry:
                            break
                    if placed_industry is None:
                        raise RuntimeError(f"OpenTTD rejected native Scenario Editor industry placement at sampled sites (last error {last_industry_error:#x})")
                    industry, site, layout, cost = placed_industry
                    request_snapshot(site.x, site.y)
                    if not any(tile.tile_type == 8 and abs(tile.x - site.x) <= 12 and abs(tile.y - site.y) <= 12
                               for tile in state.tiles[:state.tile_count]):
                        raise RuntimeError("OpenTTD accepted editor industry placement but the native snapshot contains no industry tile")
                    if not any(entity.kind == 2 and entity.metric_d == industry.type and
                               abs(entity.tile_x - site.x) <= 12 and abs(entity.tile_y - site.y) <= 12
                               for entity in state.entities[:state.entity_count]):
                        raise RuntimeError("Native snapshot industry directory does not match the selected industry type and placement")
                    print(f"PASS: Scenario Editor catalog has {len(available_industries)} available industry types; "
                          f"{len(multi_layout_types)} have multiple layouts; placed industry {industry.type} "
                          f"({bytes(industry.name).split(bytes([0]), 1)[0].decode('utf-8', 'replace')}) "
                          f"layout {layout} at {(site.x, site.y)} for {cost}")
                    print(
                        f"PASS: OpenTTD native catalogs returned {len(saves)} saves, {len(scenarios)} scenarios and {len(heightmaps)} heightmaps; "
                        f"BMP generated terrain with {len(heights)} sampled height levels; empty fixture loaded in Scenario Editor "
                        f"at generation {empty_generation}, 256x256, no company, in-bounds tiles, terrain verified"
                    )
                    file_catalogs_completed = True
                    return 0
                town_result, town_error, _, _ = request_command(62, 0, 64, 64)
                if town_result != 1:
                    raise RuntimeError(f"OpenTTD rejected creation of the fixture town: {town_result}/{town_error:#x}")
                request_snapshot(0, 0)
                if not any(entity.kind == 3 for entity in state.entities[:state.entity_count]):
                    raise RuntimeError("Native snapshot omitted the town created for the playable scenario fixture")
                scenario_entries = request_file_entries_all(1)
                nested_scenario_entry = next((name for name, modified_time in scenario_entries
                    if file_entry_matches(name, nested_scenario_dir.name) and modified_time == -(1 << 63)), None)
                if nested_scenario_entry is None:
                    raise RuntimeError(f"Native scenario catalog omitted nested directory {nested_scenario_dir.name}: {scenario_entries}")
                request_browse_directory(1, nested_scenario_entry)
                scenario_save_result, scenario_save_error, _, _ = request_command(
                    17, 0x100, 0, 0, filename=scenario_fixture_name
                )
                if scenario_save_result != 1:
                    raise RuntimeError(f"OpenTTD rejected saving the playable fixture: {scenario_save_result}/{scenario_save_error:#x}")
                scenarios = request_savegame_list(1)
                if not any(name.endswith("\\" + scenario_fixture_name) for name in scenarios):
                    raise RuntimeError(f"Native scenario catalog omitted the generated playable fixture {scenario_fixture_name}")
                scenario_signature = native_terrain_signature()
                first_edit = args.scenario_order == "editor-to-play"
                first_generation, first_signature = load_scenario_transition(
                    first_edit, empty_generation, scenario_signature
                )
                second_generation, second_signature = load_scenario_transition(
                    not first_edit, first_generation, first_signature
                )
                root_scenarios = request_browse_directory_all(1, "..")
                if not any(name.endswith("\\" + empty_scenario_fixture_name) and modified_time != -(1 << 63) for name, modified_time in root_scenarios):
                    raise RuntimeError(f"Browsing to the parent scenario folder did not restore its catalog: {root_scenarios}")
                editor_generation = first_generation if first_edit else second_generation
                play_generation = second_generation if first_edit else first_generation
                editor_dimensions = (256, 256)
                scenario_dimensions = (256, 256)
                print(
                    f"PASS: OpenTTD native catalogs returned {len(saves)} saves, {len(scenarios)} scenarios and {len(heightmaps)} heightmaps; "
                    f"BMP generated terrain with {len(heights)} sampled height levels; "
                    f"scenario order={args.scenario_order}, Edit Scenario generation={editor_generation}, "
                    f"Play Scenario generation={play_generation}, both 256x256 with matching fixture terrain, "
                    "no editor company, and no out-of-bounds tiles"
                )
                file_catalogs_completed = True
                return 0

            def request_fleet_snapshot() -> None:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x = 0
                state.request_y = 0
                state.request_width = 0
                state.request_height = 0
                state.request_argument = 0
                state.request_kind = 32
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = state.response_sequence == sequence and state.status == 6
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready or state.tile_count != 0 or state.engine_count > 4096 or state.group_count > 1024 or state.autoreplace_rule_count > 4096:
                    raise TimeoutError("Map-wide vehicle snapshot did not complete as a fleet-only response")
                if state.groups_truncated not in (0, 1):
                    raise RuntimeError("Native group snapshot has invalid truncation state")
                engine_rows = state.engines[:state.engine_count]
                if any(item.vehicle_type not in (0, 1, 2, 3) or not bytes(item.name).split(b"\0", 1)[0] or item.purchase_cost < 0 for item in engine_rows):
                    raise RuntimeError("Native engine catalog contains malformed or unavailable vehicle data")
                if state.autoreplace_rules_truncated not in (0, 1):
                    raise RuntimeError("Native autoreplace rule snapshot has invalid truncation state")
                if any(rule.flags & ~0x01 for rule in state.autoreplace_rules[:state.autoreplace_rule_count]):
                    raise RuntimeError("Native autoreplace rule snapshot contains unsupported flags")

            def wait_for_vehicle_absent(vehicle_id: int) -> None:
                deadline = time.monotonic() + 5
                while time.monotonic() < deadline:
                    request_fleet_snapshot()
                    if (not any(vehicle.id == vehicle_id for vehicle in state.vehicles[:state.vehicle_count]) and
                            not any(detail.id == vehicle_id for detail in state.vehicle_details[:state.vehicle_detail_count])):
                        return
                    time.sleep(0.05)
                raise TimeoutError(f"Vehicle {vehicle_id} remained in OpenTTD fleet snapshots after sale")

            def request_map_overview() -> list[int]:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x = state.request_y = 0
                state.request_width = state.request_height = state.request_argument = 0
                state.request_kind = 39
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = state.response_sequence == sequence and state.status == 7
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready or state.map_overview_count != MAP_OVERVIEW_CELLS:
                    raise TimeoutError(f"Native map overview incomplete: ready={ready} response={state.response_sequence}/{sequence} status={state.status} count={state.map_overview_count}")
                invalid_overview = [(index, cell.feature_flags, cell.elevation_quarters, cell.tile_type, cell.slope, cell.owner, cell.reserved)
                    for index, cell in enumerate(state.map_overview)
                    if cell.tile_type > 10 or cell.slope > 31 or cell.feature_flags & ~0x07FF or
                       cell.elevation_quarters > 4 * 255 or not (cell.feature_flags & (1 << cell.tile_type)) or cell.reserved != 0 or
                       max(cell.corner_north_height, cell.corner_east_height, cell.corner_south_height, cell.corner_west_height) > 255 or
                       cell.elevation_quarters != cell.corner_north_height + cell.corner_east_height + cell.corner_south_height + cell.corner_west_height]
                if invalid_overview:
                    raise RuntimeError(f"Native map overview contains invalid records: {invalid_overview[:8]}")
                if state.map_width > 0 and state.map_height > 0 and state.tile_count == state.map_width * state.map_height:
                    native_tile_records = {(tile.x, tile.y): tile for tile in state.tiles[:state.tile_count]}
                    native_tiles = {key: tile.tile_type for key, tile in native_tile_records.items()}
                    if len(native_tiles) != state.map_width * state.map_height:
                        raise RuntimeError("Complete native map snapshot has duplicate or missing tile coordinates")
                    side = MAP_OVERVIEW_SIDE
                    for cell_y in range(side):
                        y0 = cell_y * state.map_height // side
                        y1 = max(y0 + 1, (cell_y + 1) * state.map_height // side)
                        for cell_x in range(side):
                            x0 = cell_x * state.map_width // side
                            x1 = max(x0 + 1, (cell_x + 1) * state.map_width // side)
                            expected_types = 0
                            for tile_y in range(y0, y1):
                                for tile_x in range(x0, x1):
                                    tile_type = native_tiles[(tile_x, tile_y)]
                                    if tile_type < 16:
                                        expected_types |= 1 << tile_type
                            cell = state.map_overview[cell_y * side + cell_x]
                            if cell.feature_flags != expected_types:
                                raise RuntimeError(
                                    f"Native map overview cell ({cell_x},{cell_y}) has feature mask "
                                    f"{cell.feature_flags:#06x}; complete tile coverage requires {expected_types:#06x}"
                                )
                        center_x = min(state.map_width - 1, ((2 * cell_x + 1) * state.map_width) // (2 * side))
                        center_y = min(state.map_height - 1, ((2 * cell_y + 1) * state.map_height) // (2 * side))
                        center_tile = native_tile_records.get((center_x, center_y))
                        if center_tile is None:
                            raise RuntimeError(f"Complete native map snapshot lacks overview center tile ({center_x},{center_y})")
                        if (cell.tile_type, cell.slope, cell.corner_north_height, cell.corner_east_height,
                            cell.corner_south_height, cell.corner_west_height) != (
                                center_tile.tile_type, center_tile.slope, center_tile.corner_north_height,
                                center_tile.corner_east_height, center_tile.corner_south_height,
                                center_tile.corner_west_height):
                            raise RuntimeError(f"Native overview terrain sample ({cell_x},{cell_y}) disagrees with its authoritative center tile")
                    print(f"PASS: all {side * side} native overview cells exactly aggregate every tile type in their covered map area")
                sample_x = min(state.map_width - 1, state.map_width // (2 * MAP_OVERVIEW_SIDE))
                sample_y = min(state.map_height - 1, state.map_height // (2 * MAP_OVERVIEW_SIDE))
                if sample_x < 128 and sample_y < 128:
                    region_sample = next((tile for tile in state.tiles[:state.tile_count]
                                          if tile.x == sample_x and tile.y == sample_y), None)
                    if region_sample is not None:
                        overview_sample = state.map_overview[0]
                        if (overview_sample.tile_type, overview_sample.slope) != (region_sample.tile_type, region_sample.slope):
                            raise RuntimeError("Native map overview sample disagrees with its corresponding authoritative region tile")
                        region_elevation_quarters = (region_sample.corner_north_height + region_sample.corner_east_height +
                                                     region_sample.corner_south_height + region_sample.corner_west_height)
                        if overview_sample.elevation_quarters != region_elevation_quarters or (
                            overview_sample.corner_north_height, overview_sample.corner_east_height,
                            overview_sample.corner_south_height, overview_sample.corner_west_height) != (
                                region_sample.corner_north_height, region_sample.corner_east_height,
                                region_sample.corner_south_height, region_sample.corner_west_height):
                            raise RuntimeError("Native map overview elevation disagrees with its corresponding authoritative region tile")
                return [cell.feature_flags for cell in state.map_overview]

            def verify_native_lock() -> tuple[tuple[int, int], int, int]:
                if not state.company_valid:
                    raise RuntimeError("Lock conformance requires a valid local OpenTTD company")
                eligible_slopes = {3, 6, 9, 12}  # Only OpenTTD's native single-edge inclines.
                candidates = [tile for tile in state.tiles[:state.tile_count]
                              if tile.slope in eligible_slopes and tile.x >= 2 and tile.y >= 2 and
                              tile.x < state.map_width - 2 and tile.y < state.map_height - 2]
                candidates.sort(key=lambda tile: (abs(tile.x - state.map_width // 2) + abs(tile.y - state.map_height // 2), tile.y, tile.x))
                site = None
                quote_cost = 0
                for tile in candidates[:1024]:
                    result, _, cost, _ = request_command(71, 1, tile.x, tile.y)
                    if result == 1 and cost > 0:
                        site = tile
                        quote_cost = cost
                        break
                if site is None:
                    raise RuntimeError(f"OpenTTD found no valid native lock site among {min(1024, len(candidates))} inclined map tiles")

                cash_before_quote = state.company_money
                request_snapshot()
                quoted_site = next((tile for tile in state.tiles[:state.tile_count]
                                    if (tile.x, tile.y) == (site.x, site.y)), None)
                if (quoted_site is None or (quoted_site.tile_type, quoted_site.slope, quoted_site.raw_type, quoted_site.owner) !=
                        (site.tile_type, site.slope, site.raw_type, site.owner) or
                        abs(state.company_money - cash_before_quote) > max(100, quote_cost // 20)):
                    raise RuntimeError("Native lock quote changed its slope tile or company cash")

                cash_before_build = state.company_money
                build_result, build_error, build_cost, _ = request_command(71, 0, site.x, site.y)
                if build_result != 1 or build_cost <= 0:
                    raise RuntimeError(f"OpenTTD rejected its quoted lock site {(site.x, site.y)}: {build_result}/{build_error}/{build_cost}")
                request_snapshot()
                tiles_by_xy = {(tile.x, tile.y): tile for tile in state.tiles[:state.tile_count]}
                center = tiles_by_xy.get((site.x, site.y))
                lock_triple = None
                lock_axis_offsets = ((1, 0), (0, 1), (-1, 0), (0, -1))
                for dx, dy in lock_axis_offsets:
                    points = ((site.x, site.y), (site.x + dx, site.y + dy), (site.x - dx, site.y - dy))
                    if all(point in tiles_by_xy and tiles_by_xy[point].tile_type == 6 and (tiles_by_xy[point].reserved & 0x07) == 2
                           for point in points):
                        lock_triple = points
                        break
                if (center is None or center.tile_type != 6 or (center.reserved & 0x07) != 2 or lock_triple is None or
                        state.company_money >= cash_before_build or
                        abs((cash_before_build - state.company_money) - build_cost) > max(100, abs(build_cost) // 20)):
                    raise RuntimeError(
                        f"OpenTTD lock build did not publish a three-part lock and debit its quoted cost: "
                        f"center={None if center is None else (center.tile_type, center.reserved, center.slope)}, "
                        f"triple={lock_triple}, cash={cash_before_build}->{state.company_money}, cost={build_cost}"
                    )
                lock_records = [tiles_by_xy[point] for point in lock_triple]
                lock_parts = {(record.reserved >> 3) & 0x03 for record in lock_records}
                lock_directions = {(record.reserved >> 5) & 0x03 for record in lock_records}
                direction = next(iter(lock_directions)) if len(lock_directions) == 1 else -1
                axis_delta = (lock_triple[1][0] - site.x, lock_triple[1][1] - site.y)
                if (lock_parts != {0, 1, 2} or len(lock_directions) != 1 or
                        ((direction & 1) == 0) != (axis_delta[0] != 0)):
                    raise RuntimeError(
                        f"OpenTTD lock part/orientation fields did not describe one coherent lock: "
                        f"parts={sorted(lock_parts)}, directions={sorted(lock_directions)}, axis={axis_delta}"
                    )

                clear_result, clear_error, clear_cost, _ = request_command(55, 0, site.x, site.y, site.x, site.y)
                if clear_result != 1:
                    raise RuntimeError(f"OpenTTD rejected removing its test lock: {clear_result}/{clear_error}")
                request_snapshot()
                remaining = {(tile.x, tile.y): tile for tile in state.tiles[:state.tile_count]}
                if any(point not in remaining or (remaining[point].tile_type == 6 and (remaining[point].reserved & 0x07) == 2)
                       for point in lock_triple):
                    raise RuntimeError("OpenTTD lock demolition left one or more lock parts in the map")
                print(f"PASS: native lock quote={quote_cost}, build={build_cost}, removal={clear_cost}; three native part codes and shared orientation={direction} verified at {lock_triple}.")
                return (site.x, site.y), quote_cost, build_cost

            request_map_overview()

            if args.lock_only:
                verify_native_lock()
                return 0

            if args.canal_only:
                if not state.company_valid:
                    raise RuntimeError("Canal-only conformance requires a valid local OpenTTD company")
                native_tiles = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                canal_start = next(
                    (item for item in state.tiles[:state.tile_count]
                     if all((item.x + dx, item.y + dy) in native_tiles and
                            native_tiles[(item.x + dx, item.y + dy)].tile_type == 0 and
                            native_tiles[(item.x + dx, item.y + dy)].slope == 0 and
                            native_tiles[(item.x + dx, item.y + dy)].owner == 16
                            for dx in range(3) for dy in range(3))),
                    None,
                )
                if canal_start is None:
                    raise RuntimeError("Native snapshot has no unowned flat three-tile diagonal for canal conformance")
                canal_points = [(canal_start.x + offset, canal_start.y + offset) for offset in range(3)]
                cash_before = state.company_money
                quote_result, quote_error, quote_cost, _ = request_command(
                    70, 3, *canal_points[0], *canal_points[-1]
                )
                if quote_result != 1 or quote_cost <= 0 or quote_error not in (0, 65535):
                    raise RuntimeError(f"Native canal quote failed: {quote_result}/{quote_error}/{quote_cost}")
                request_snapshot()
                if abs(state.company_money - cash_before) > max(100, quote_cost // 20) or any(
                    (tile := next((entry for entry in state.tiles[:state.tile_count] if (entry.x, entry.y) == point), None)) is None or tile.tile_type != 0
                    for point in canal_points
                ):
                    raise RuntimeError("Native canal quote changed cash or map tiles")
                build_result, build_error, build_cost, _ = request_command(
                    70, 1, *canal_points[0], *canal_points[-1]
                )
                if build_result != 1 or build_cost <= 0:
                    raise RuntimeError(f"Native diagonal canal build failed: {build_result}/{build_error}/{build_cost}")
                request_snapshot()
                water_positions = {(item.x, item.y) for item in state.tiles[:state.tile_count] if item.tile_type == 6}
                clear_positions = {(item.x, item.y) for item in state.tiles[:state.tile_count] if item.tile_type == 0}
                off_diagonal = {(canal_start.x + dx, canal_start.y + dy)
                                for dx in range(3) for dy in range(3)
                                if dx != dy}
                if (not set(canal_points).issubset(water_positions) or not off_diagonal.issubset(clear_positions) or
                        state.company_money >= cash_before):
                    raise RuntimeError("Native diagonal canal build did not publish water tiles and debit company cash")
                clear_cost = 0
                for point in canal_points:
                    clear_result, clear_error, tile_cost, _ = request_command(55, 0, *point, *point)
                    if clear_result != 1:
                        raise RuntimeError(f"Native canal removal failed at {point}: {clear_result}/{clear_error}")
                    clear_cost += tile_cost
                request_snapshot()
                remaining_water = {(item.x, item.y) for item in state.tiles[:state.tile_count] if item.tile_type == 6}
                if set(canal_points) & remaining_water:
                    raise RuntimeError("Native diagonal canal removal left water on the test path")
                print(f"PASS: native diagonal canal quote={quote_cost}, build={build_cost}, remove={clear_cost}; placement and cleanup verified at {canal_points}.")
                return 0

            if args.new_game_only:
                if args.mode != "singleplayer":
                    raise RuntimeError("--new-game-only requires --mode singleplayer")
                previous_generation = state.map_generation
                invalid_result, invalid_error, _, _ = request_command(56, 0, 5, 8)
                if invalid_result != 0 or invalid_error != INVALID_REQUEST:
                    raise RuntimeError(f"Native new-game minimum-size rejection mismatch: result={invalid_result}, error={invalid_error:#x}, request=5x8, protocol={state.version}")
                legal_options = {"custom_town_number": 15, "custom_industry_number": 25, "land_generator": 1,
                    "tgen_smoothness": 1, "variety": 2, "landscape": 1, "number_towns": 2,
                    "industry_density": 4, "average_height": 0, "amount_of_rivers": 2, "terrain_type": 1,
                    "sea_lakes": 2, "custom_terrain_type": 30, "custom_sea_level": 1,
                    "generation_seed": 0x1234ABCD, "starting_year": 2050,
                    "snow_coverage": 70, "desert_coverage": 30, "water_borders": 5,
                    "water_border_preset": 1, "freeform_edges": 1}
                invalid_generator_options = dict(legal_options, land_generator=2)
                invalid_generator_result, invalid_generator_error, _, _ = request_command(56, 0, 7, 7, command_new_game_options=invalid_generator_options)
                if invalid_generator_result != 0 or invalid_generator_error != INVALID_REQUEST:
                    raise RuntimeError("Native new-game adapter accepted an unknown land generator")
                invalid_year_result, invalid_year_error, _, _ = request_command(
                    56, 0, 7, 7, command_new_game_options=dict(legal_options, starting_year=5000001))
                if invalid_year_result != 0 or invalid_year_error != INVALID_REQUEST:
                    raise RuntimeError("Native new-game adapter accepted an invalid starting year")
                invalid_coverage_result, invalid_coverage_error, _, _ = request_command(
                    56, 0, 7, 7, command_new_game_options=dict(legal_options, snow_coverage=101))
                if invalid_coverage_result != 0 or invalid_coverage_error != INVALID_REQUEST:
                    raise RuntimeError("Native new-game adapter accepted climate coverage above 100 percent")
                invalid_border_result, invalid_border_error, _, _ = request_command(
                    56, 0, 7, 7, command_new_game_options=dict(legal_options, water_border_preset=2))
                if invalid_border_result != 0 or invalid_border_error != INVALID_REQUEST:
                    raise RuntimeError("Native new-game adapter accepted an inconsistent water-border preset")
                invalid_advanced_result, invalid_advanced_error, _, _ = request_command(
                    56, 0, 7, 7, command_new_game_options=dict(legal_options, number_towns=5, industry_density=7,
                        terrain_type=6, sea_lakes=5, custom_town_number=0)
                )
                if invalid_advanced_result != 0 or invalid_advanced_error != INVALID_REQUEST:
                    raise RuntimeError("Native new-game adapter accepted invalid town, industry, river or average-height options")
                # Exercise native custom town/industry counts, terrain peak and sea level.
                native_options = dict(legal_options, number_towns=4, custom_town_number=12,
                    industry_density=6, custom_industry_number=24, average_height=3, amount_of_rivers=3,
                    terrain_type=5, custom_terrain_type=42, sea_lakes=4, custom_sea_level=12)
                result, error, _, _ = request_command(56, 1, 7, 7, command_new_game_options=native_options)
                if result != 1:
                    raise RuntimeError(f"Native new-game request failed: {result}/{error}")
                deadline = time.monotonic() + 45
                while state.map_generation == previous_generation and time.monotonic() < deadline:
                    time.sleep(0.2)
                    try:
                        request_snapshot(0, 0)
                    except TimeoutError:
                        continue
                if state.map_generation == previous_generation or state.tile_count == 0:
                    raise TimeoutError(
                        "OpenTTD did not publish a new map after configured StartNewGame: "
                        f"generation={previous_generation}->{state.map_generation}, size={state.map_width}x{state.map_height}, "
                        f"tiles={state.tile_count}, status={state.status}"
                    )
                if args.intro_startup and state.native_game_mode != 1:
                    raise RuntimeError(f"Starting a native new game did not leave the intro menu: mode={state.native_game_mode}")
                if (state.map_width, state.map_height, state.native_landscape) != (128, 128, 1):
                    raise RuntimeError(
                        f"Native new-game settings were not applied: map={state.map_width}x{state.map_height}, "
                        f"landscape={state.native_landscape}"
                    )
                if (state.native_land_generator, state.native_tgen_smoothness, state.native_terrain_variety) != (1, 1, 2):
                    raise RuntimeError("OpenTTD did not retain the requested native generator/smoothness/variety settings")
                custom_settings = (state.native_number_towns, state.native_custom_town_number,
                    state.native_industry_density, state.native_custom_industry_number, state.native_average_height,
                    state.native_amount_of_rivers, state.native_terrain_type, state.native_custom_terrain_type,
                    state.native_sea_lakes, state.native_custom_sea_level)
                if custom_settings != (4, 12, 6, 24, 3, 3, 5, 42, 4, 12):
                    raise RuntimeError(f"OpenTTD did not retain native custom map-generation settings: {custom_settings}")
                if state.native_generation_seed != native_options["generation_seed"]:
                    raise RuntimeError(f"OpenTTD did not retain requested map seed: {state.native_generation_seed:#x}")
                if state.native_starting_year != native_options["starting_year"]:
                    raise RuntimeError(f"OpenTTD did not retain requested starting year: {state.native_starting_year}")
                worldgen_settings = (state.native_snow_coverage, state.native_desert_coverage, state.native_water_borders,
                    state.native_water_border_preset, state.native_freeform_edges)
                if worldgen_settings != (70, 30, 5, 1, 1):
                    raise RuntimeError(f"OpenTTD did not retain requested climate/border settings: {worldgen_settings}")
                if (state.native_newgame_map_x, state.native_newgame_map_y) != (7, 7):
                    raise RuntimeError("OpenTTD did not retain requested map dimensions")
                request_map_overview()
                seeded_fingerprint = tuple((cell.feature_flags, cell.elevation_quarters, cell.tile_type,
                    cell.slope, cell.owner) for cell in state.map_overview)
                previous_seeded_generation = state.map_generation
                repeat_result, repeat_error, _, _ = request_command(
                    56, 1, 7, 7, command_new_game_options=native_options)
                if repeat_result != 1:
                    raise RuntimeError(f"Repeated deterministic-seed new game was rejected: {repeat_result}/{repeat_error}")
                repeat_deadline = time.monotonic() + 45
                while state.map_generation == previous_seeded_generation and time.monotonic() < repeat_deadline:
                    time.sleep(0.2)
                    try:
                        request_snapshot(0, 0)
                    except TimeoutError:
                        continue
                if state.map_generation == previous_seeded_generation or state.tile_count == 0:
                    raise TimeoutError("OpenTTD did not publish the repeated seeded map")
                request_map_overview()
                repeated_fingerprint = tuple((cell.feature_flags, cell.elevation_quarters, cell.tile_type,
                    cell.slope, cell.owner) for cell in state.map_overview)
                if repeated_fingerprint != seeded_fingerprint:
                    raise RuntimeError("The same native world-generation seed/settings produced a different map overview")
                if state.native_generation_seed != native_options["generation_seed"]:
                    raise RuntimeError("OpenTTD changed the requested deterministic seed on repeat generation")
                available_alternate_road = next((record for record in state.road_types[:state.road_type_count]
                    if record.type != 0 and record.flags & 0x02), None)
                if available_alternate_road is not None:
                    alternate_road_tile = None
                    alternate_road_cost = 0
                    for candidate in state.tiles[:state.tile_count]:
                        if candidate.tile_type != 0 or candidate.slope != 0:
                            continue
                        road_result, road_error, road_cost, _ = request_command(
                            4, available_alternate_road.type << 8, candidate.x, candidate.y
                        )  # BuildRoadLong with selected native road/tram type in bits 8..15.
                        if road_result == 1:
                            alternate_road_tile = (candidate.x, candidate.y)
                            alternate_road_cost = road_cost
                            break
                    if alternate_road_tile is None or alternate_road_cost <= 0:
                        raise RuntimeError(f"OpenTTD rejected every clear flat tile for available road type {available_alternate_road.type}")
                    request_snapshot(0, 0)
                    built_alternate_road = next((tile for tile in state.tiles[:state.tile_count]
                        if (tile.x, tile.y) == alternate_road_tile), None)
                    if built_alternate_road is None or built_alternate_road.road_type != available_alternate_road.type:
                        raise RuntimeError("Selected non-base road/tram type did not reach the native tile snapshot")
                    remove_road_result, remove_road_error, _, _ = request_command(
                        5, 0, *alternate_road_tile
                    )
                    if remove_road_result != 1:
                        raise RuntimeError(f"OpenTTD failed to remove the selected non-base road: {remove_road_result}/{remove_road_error}")
                    request_snapshot(0, 0)
                    cleared_alternate_road = next((tile for tile in state.tiles[:state.tile_count]
                        if (tile.x, tile.y) == alternate_road_tile), None)
                    if cleared_alternate_road is None or cleared_alternate_road.road_type != 63 or cleared_alternate_road.road_bits:
                        raise RuntimeError("Removing the non-base road/tram type left road on the test tile")
                    print(f"PASS: selected native road/tram type {available_alternate_road.type} built for ${alternate_road_cost} and removed")
                available_alternate_rail = next((record for record in state.rail_types[:state.rail_type_count]
                    if record.type != 0 and record.flags & 0x02), None)
                if available_alternate_rail is None:
                    raise RuntimeError(f"OpenTTD did not make a non-base rail type available by {state.native_starting_year}; catalog={[(r.type, r.flags, bytes(r.name).split(bytes([0]), 1)[0]) for r in state.rail_types[:state.rail_type_count]]}")
                alternate_rail_tile = None
                alternate_rail_cost = 0
                for candidate in state.tiles[:state.tile_count]:
                    if candidate.tile_type != 0 or candidate.slope != 0:
                        continue
                    build_result, build_error, build_cost, _ = request_command(
                        2, available_alternate_rail.type << 8, candidate.x, candidate.y
                    )  # BuildSingleRail using the available non-base type in the high argument byte.
                    if build_result == 1:
                        alternate_rail_tile = (candidate.x, candidate.y)
                        alternate_rail_cost = build_cost
                        break
                if alternate_rail_tile is None or alternate_rail_cost <= 0:
                    raise RuntimeError(f"OpenTTD rejected every clear flat tile for available rail type {available_alternate_rail.type}")
                request_snapshot(0, 0)
                built_alternate_rail = next((state.tiles[index] for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) == alternate_rail_tile), None)
                if built_alternate_rail is None or built_alternate_rail.rail_type != available_alternate_rail.type or not built_alternate_rail.rail_track_bits:
                    raise RuntimeError("Selected non-base rail type did not reach the native tile snapshot")
                money_before_conversion_quote = state.company_money
                conversion_quote_result, conversion_quote_error, conversion_quote_cost, _ = request_command(
                    84, 0, *alternate_rail_tile, *alternate_rail_tile
                )  # QueryConvertRailCost: quote without posting conversion.
                if conversion_quote_result != 1 or conversion_quote_cost <= 0:
                    raise RuntimeError(f"OpenTTD failed to quote rail type conversion: {conversion_quote_result}/{conversion_quote_error}/{conversion_quote_cost}")
                request_snapshot(0, 0)
                quoted_rail = next((tile for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) == alternate_rail_tile), None)
                if quoted_rail is None or quoted_rail.rail_type != available_alternate_rail.type or state.company_money != money_before_conversion_quote:
                    raise RuntimeError("Rail conversion quote changed native rail type or company cash")
                convert_to_base_result, convert_to_base_error, convert_to_base_cost, _ = request_command(
                    82, 0, *alternate_rail_tile, *alternate_rail_tile
                )  # ConvertRailArea to the available base type.
                if convert_to_base_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native rail type conversion to base rail: {convert_to_base_result}/{convert_to_base_error}")
                request_snapshot(0, 0)
                converted_rail = next((tile for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) == alternate_rail_tile), None)
                if converted_rail is None or converted_rail.rail_type != 0 or not converted_rail.rail_track_bits:
                    raise RuntimeError("Native rail conversion did not update the rail tile type")
                convert_back_result, convert_back_error, _, _ = request_command(
                    82, available_alternate_rail.type << 8, *alternate_rail_tile, *alternate_rail_tile
                )
                if convert_back_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native rail conversion back: {convert_back_result}/{convert_back_error}")
                request_snapshot(0, 0)
                converted_rail = next((tile for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) == alternate_rail_tile), None)
                if converted_rail is None or converted_rail.rail_type != available_alternate_rail.type:
                    raise RuntimeError("Native rail conversion back did not restore selected rail type")
                print(f"PASS: native rail conversion quote=${conversion_quote_cost} without side effects; conversion to/from base type cost=${convert_to_base_cost}")
                tile_by_position = {(tile.x, tile.y): tile for tile in state.tiles[:state.tile_count]}
                alternate_rail_line = None
                alternate_rail_line_cost = 0
                for candidate in state.tiles[:state.tile_count]:
                    if candidate.tile_type != 0 or candidate.slope != 0:
                        continue
                    endpoint = tile_by_position.get((candidate.x + 1, candidate.y))
                    if endpoint is None or endpoint.tile_type != 0 or endpoint.slope != 0:
                        continue
                    line_result, line_error, line_cost, _ = request_command(
                        6, available_alternate_rail.type << 8, candidate.x, candidate.y,
                        endpoint.x, endpoint.y
                    )  # BuildRailLong with the selected non-base rail type.
                    if line_result == 1:
                        alternate_rail_line = ((candidate.x, candidate.y), (endpoint.x, endpoint.y))
                        alternate_rail_line_cost = line_cost
                        break
                if alternate_rail_line is None or alternate_rail_line_cost <= 0:
                    raise RuntimeError(f"OpenTTD rejected every flat clear two-tile route for rail type {available_alternate_rail.type}")
                request_snapshot(0, 0)
                for point in alternate_rail_line:
                    rail_tile = next((state.tiles[index] for index in range(state.tile_count)
                        if (state.tiles[index].x, state.tiles[index].y) == point), None)
                    if rail_tile is None or rail_tile.rail_type != available_alternate_rail.type or not rail_tile.rail_track_bits:
                        raise RuntimeError(f"Selected non-base rail line did not publish native type {available_alternate_rail.type} at {point}")
                remove_alternate_line_result, remove_alternate_line_error, _, _ = request_command(
                    7, available_alternate_rail.type << 8, *alternate_rail_line[0], *alternate_rail_line[1]
                )
                if remove_alternate_line_result != 1:
                    raise RuntimeError(f"OpenTTD failed to remove the non-base rail line: {remove_alternate_line_result}/{remove_alternate_line_error}")
                request_snapshot(0, 0)
                if any(next((state.tiles[index] for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) == point), None).rail_track_bits
                    for point in alternate_rail_line):
                    raise RuntimeError("Non-base rail line removal left track on the test tiles")
                station_type_argument = (1 << 1) | (available_alternate_rail.type << 8)
                alternate_station_result, alternate_station_error, alternate_station_cost, _ = request_command(
                    10, station_type_argument, *alternate_rail_tile, *alternate_rail_tile
                )  # Build a one-tile station using the selected non-base rail type.
                if alternate_station_result != 1 or alternate_station_cost <= 0:
                    raise RuntimeError(f"OpenTTD rejected the selected non-base station rail type: {alternate_station_result}/{alternate_station_error}/{alternate_station_cost}")
                remove_alternate_station_result, remove_alternate_station_error, _, _ = request_command(
                    11, 1 << 1, *alternate_rail_tile, *alternate_rail_tile
                )
                if remove_alternate_station_result != 1:
                    raise RuntimeError(f"OpenTTD failed to remove the non-base rail station: {remove_alternate_station_result}/{remove_alternate_station_error}")
                request_snapshot(0, 0)
                restored_alternate_rail = next((state.tiles[index] for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) == alternate_rail_tile), None)
                if restored_alternate_rail is None or restored_alternate_rail.rail_track_bits or restored_alternate_rail.tile_type == 5:
                    raise RuntimeError("Removing the non-base rail station did not clear its station footprint")
                rebuild_alternate_result, rebuild_alternate_error, rebuild_alternate_cost, _ = request_command(
                    2, available_alternate_rail.type << 8, *alternate_rail_tile
                )
                if rebuild_alternate_result != 1 or rebuild_alternate_cost <= 0:
                    raise RuntimeError(f"OpenTTD failed to rebuild selected non-base rail after station removal: {rebuild_alternate_result}/{rebuild_alternate_error}")
                request_snapshot(0, 0)
                restored_alternate_rail = next((state.tiles[index] for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) == alternate_rail_tile), None)
                if restored_alternate_rail is None or restored_alternate_rail.rail_type != available_alternate_rail.type or not restored_alternate_rail.rail_track_bits:
                    raise RuntimeError("Rebuilt non-base rail did not retain the selected type after station removal")

                alternate_depot_tile = None
                alternate_depot_cost = 0
                for candidate in state.tiles[:state.tile_count]:
                    if candidate.tile_type != 0 or candidate.slope != 0:
                        continue
                    depot_result, depot_error, depot_cost, _ = request_command(
                        22, available_alternate_rail.type << 8, candidate.x, candidate.y
                    )  # BuildRailDepot using the selected rail type in bits 8..15.
                    if depot_result == 1:
                        alternate_depot_tile = (candidate.x, candidate.y)
                        alternate_depot_cost = depot_cost
                        break
                if alternate_depot_tile is None or alternate_depot_cost <= 0:
                    raise RuntimeError(f"OpenTTD rejected every clear flat depot tile for rail type {available_alternate_rail.type}")
                remove_alternate_depot_result, remove_alternate_depot_error, _, _ = request_command(
                    55, 0, *alternate_depot_tile, *alternate_depot_tile
                )
                if remove_alternate_depot_result != 1:
                    raise RuntimeError(f"OpenTTD failed to clear the non-base rail depot: {remove_alternate_depot_result}/{remove_alternate_depot_error}")
                request_snapshot(0, 0)
                cleared_alternate_depot = next((state.tiles[index] for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) == alternate_depot_tile), None)
                if cleared_alternate_depot is None or cleared_alternate_depot.tile_type != 0:
                    raise RuntimeError("Non-base rail depot cleanup did not restore the clear tile")

                request_snapshot(0, 0)
                native_tunnel_candidates = [tile for tile in state.tiles[:state.tile_count]
                    if tile.tile_type not in (6, 7, 9) and tile.slope in (3, 6, 9, 12)
                    and 8 <= tile.x < min(120, state.map_width - 8)
                    and 8 <= tile.y < min(120, state.map_height - 8)]
                alternate_tunnel_tile = None
                alternate_tunnel_cost = 0
                for candidate in native_tunnel_candidates:
                    tunnel_result, tunnel_error, tunnel_cost, _ = request_command(
                        57, (available_alternate_rail.type << 8), candidate.x, candidate.y
                    )  # BuildTunnel using the selected non-base rail type.
                    if tunnel_result == 1:
                        alternate_tunnel_tile = (candidate.x, candidate.y)
                        alternate_tunnel_cost = tunnel_cost
                        break
                if alternate_tunnel_tile is None or alternate_tunnel_cost <= 0:
                    raise RuntimeError(f"OpenTTD rejected every inclined tunnel candidate for rail type {available_alternate_rail.type}")
                request_snapshot(0, 0)
                tunnel_records = [tile for tile in state.tiles[:state.tile_count] if tile.tile_type == 9 and (tile.reserved & 0x10) != 0]
                if not tunnel_records:
                    raise RuntimeError("Selected non-base rail tunnel did not publish native tunnel portals")
                clear_tunnel_result, clear_tunnel_error, _, _ = request_command(
                    55, 0, *alternate_tunnel_tile, *alternate_tunnel_tile
                )
                if clear_tunnel_result != 1:
                    raise RuntimeError(f"Could not remove the non-base rail tunnel: {clear_tunnel_result}/{clear_tunnel_error}")

                request_snapshot(0, 0)
                native_tiles_by_position = {(tile.x, tile.y): tile for tile in state.tiles[:state.tile_count]}
                alternate_bridge_candidates = []
                for distance in range(2, 7):
                    for y in range(4, state.map_height - 4):
                        for x in range(4, state.map_width - 4 - distance):
                            route = [(x + step, y) for step in range(distance + 1)]
                            if all((tile := native_tiles_by_position.get(point)) is not None and tile.tile_type == 0
                                   and tile.slope == 0 for point in route):
                                alternate_bridge_candidates.append(((x, y), (x + distance, y)))
                alternate_bridge = None
                alternate_bridge_cost = 0
                for start, end in alternate_bridge_candidates[:128]:
                    bridge_result, bridge_error, bridge_cost, _ = request_command(
                        58, available_alternate_rail.type << 8, *start, *end
                    )  # BuildBridge, rail transport/type 0, selected rail type in bits 8..15.
                    if bridge_result == 1:
                        alternate_bridge = (start, end)
                        alternate_bridge_cost = bridge_cost
                        break
                if alternate_bridge is None or alternate_bridge_cost <= 0:
                    raise RuntimeError(f"OpenTTD rejected every straight bridge candidate for rail type {available_alternate_rail.type}")
                request_snapshot(0, 0)
                bridge_heads = [tile for tile in state.tiles[:state.tile_count]
                    if tile.tile_type == 9 and (tile.reserved & 0x10) == 0 and ((tile.reserved >> 2) & 0x03) == 0]
                if len(bridge_heads) < 2:
                    raise RuntimeError("Selected non-base rail bridge did not publish native bridge heads")
                remove_alternate_bridge_result, remove_alternate_bridge_error, _, _ = request_command(
                    55, 0, *alternate_bridge[0], *alternate_bridge[0]
                )
                if remove_alternate_bridge_result != 1:
                    raise RuntimeError(f"Could not remove the non-base rail bridge: {remove_alternate_bridge_result}/{remove_alternate_bridge_error}")
                remove_alternate_result, remove_alternate_error, _, _ = request_command(
                    3, 0, alternate_rail_tile[0], alternate_rail_tile[1]
                )
                if remove_alternate_result != 1:
                    raise RuntimeError(f"OpenTTD failed to remove the non-base rail test tile: {remove_alternate_result}/{remove_alternate_error}")
                request_snapshot(0, 0)
                cleared_alternate_rail = next((state.tiles[index] for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) == alternate_rail_tile), None)
                if cleared_alternate_rail is None or cleared_alternate_rail.rail_track_bits:
                    raise RuntimeError("Non-base rail test removal did not clear the native track")
                print(f"PASS: selected native rail type {available_alternate_rail.type} single={alternate_rail_cost}, line={alternate_rail_line_cost}, station={alternate_station_cost}, depot={alternate_depot_cost}, tunnel={alternate_tunnel_cost}, bridge={alternate_bridge_cost}; native metadata and removals verified")
                clear_rows, snow_rows, desert_rows = validate_native_tile_surface_metadata(
                    state.tiles[:state.tile_count], state.native_landscape
                )
                new_game_generation = state.map_generation
                previous_editor_generation = state.map_generation
                editor_result, editor_error, _, _ = request_command(61, 0, 0, 0)  # StartScenarioEditor
                if editor_result != 1 or editor_error not in (0, 0xFFFF):
                    raise RuntimeError(f"Native Scenario Editor transition failed: {editor_result}/{editor_error:#x}")
                editor_deadline = time.monotonic() + 60
                while state.map_generation == previous_editor_generation and time.monotonic() < editor_deadline:
                    time.sleep(0.2)
                    try:
                        request_snapshot(0, 0)
                    except TimeoutError:
                        continue
                if state.map_generation == previous_editor_generation or state.tile_count == 0 or state.company_valid:
                    raise TimeoutError(
                        "OpenTTD did not enter a native editor world after StartScenarioEditor: "
                        f"generation={previous_editor_generation}->{state.map_generation}, tiles={state.tile_count}, "
                        f"company_valid={state.company_valid}, status={state.status}"
                    )
                if args.intro_startup:
                    menu_result, menu_error, _, _ = request_command(63, 0, 0, 0)  # ReturnToMenu
                    if menu_result != 1 or menu_error not in (0, 0xFFFF):
                        raise RuntimeError(f"Native return-to-menu request failed: {menu_result}/{menu_error:#x}")
                    menu_deadline = time.monotonic() + 45
                    while state.native_game_mode != 0 and time.monotonic() < menu_deadline:
                        time.sleep(0.2)
                        try:
                            request_snapshot(0, 0)
                        except TimeoutError:
                            continue
                    if state.native_game_mode != 0:
                        raise TimeoutError(f"OpenTTD did not return to its native intro menu: mode={state.native_game_mode}")
                    print("PASS: OpenTTD entered and exited a generated game/editor through its native intro menu")
                for bridge_type in range(13):
                    spec_result, spec_year, spec_speed, _ = request_command(
                        59, bridge_type | (0x100 if bridge_type % 2 else 0), 0, 0)
                    spec_name = bytes(state.command_error_text).split(b"\0", 1)[0].decode("utf-8", "replace")
                    spec_min_length = state.request_width & 0xFFFF
                    spec_max_length = (state.request_width >> 16) & 0xFFFF
                    if (spec_result != 1 or not spec_name or spec_speed < 0 or spec_year > 3000 or
                            spec_min_length > spec_max_length or state.request_height not in (0, 1)):
                        raise RuntimeError(f"OpenTTD returned invalid native bridge spec {bridge_type}: "
                                           f"result={spec_result}, name={spec_name!r}, speed={spec_speed}, "
                                           f"year={spec_year}, length={spec_min_length}..{spec_max_length}")
                print("PASS: OpenTTD returned localized names, speed, year, span limits, and availability for all 13 bridge types")
                print(
                    f"PASS: native setup generated {state.map_width}x{state.map_height} Arctic; generation "
                    f"{previous_generation}->{new_game_generation}; towns={state.native_number_towns}/{state.native_custom_town_number}; "
                    f"industries={state.native_industry_density}/{state.native_custom_industry_number}; "
                    f"average_height={state.native_average_height}; rivers={state.native_amount_of_rivers}; "
                    f"terrain={state.native_terrain_type}/{state.native_custom_terrain_type}; "
                    f"sea={state.native_sea_lakes}/{state.native_custom_sea_level}%; "
                    f"seed={state.native_generation_seed}; deterministic overview repeat verified; "
                    f"surface tiles clear={clear_rows}, snow={snow_rows}, desert={desert_rows}; "
                    f"Scenario Editor generation={state.map_generation} entered with no company"
                )
                return 0

            pause_result, pause_error, _, _ = request_command(12, 1, 0, 0)  # SetPaused(true)
            if args.mode == "singleplayer":
                if pause_result != 1:
                    raise RuntimeError(f"Native pause command failed with result/error {pause_result}/{pause_error}")
                request_snapshot()
                if state.native_paused != 1:
                    raise RuntimeError("OpenTTD did not publish paused state after native pause command")
                resume_result, resume_error, _, _ = request_command(12, 0, 0, 0)  # SetPaused(false)
                if resume_result != 1:
                    raise RuntimeError(f"Native resume command failed with result/error {resume_result}/{resume_error}")
                request_snapshot()
                if state.native_paused != 0:
                    raise RuntimeError("OpenTTD remained paused after native resume command")
            elif pause_result != 0 or pause_error != NETWORK_COMMAND_NOT_SUPPORTED:
                raise RuntimeError("Dedicated mode accepted a local bridge pause command")
            else:
                request_snapshot()
                if state.native_paused != 0:
                    raise RuntimeError("Rejected dedicated pause request changed native pause state")

            if (state.native_game_option_count > 1024 or state.native_game_option_total_count < state.native_game_option_count or
                    state.native_game_options_truncated not in (0, 1)):
                raise RuntimeError("OpenTTD published an invalid native Game Options catalog count")
            if state.native_game_options_truncated != 0 or state.native_game_option_count != state.native_game_option_total_count:
                raise RuntimeError("OpenTTD Game Options catalog is truncated; widen or page the native catalog before claiming coverage")
            if state.native_game_option_total_count <= 3:
                raise RuntimeError("OpenTTD Game Options catalog did not expand beyond the three legacy fixed settings")
            native_options = list(state.native_game_options[:state.native_game_option_count])
            option_names = [bytes(option.name).split(b"\0", 1)[0].decode("utf-8") for option in native_options]
            option_titles = [bytes(option.title).split(b"\0", 1)[0].decode("utf-8") for option in native_options]
            option_help = [bytes(option.help).split(b"\0", 1)[0].decode("utf-8") for option in native_options]
            if any(not title for title in option_titles) or sum(title != name for title, name in zip(option_titles, option_names)) < 300:
                raise RuntimeError("Native settings catalog omitted localized setting titles")
            if not any(option_help):
                raise RuntimeError("Native settings catalog omitted localized help text")
            if any(any(0xE000 <= ord(char) <= 0xE1FF for char in text) for text in (*option_titles, *option_help)):
                raise RuntimeError("Native settings text contains OpenTTD formatting control codes that the Unreal UI cannot render")
            supported_setting_groups = ("difficulty.", "game_creation.", "construction.", "ai.", "script.", "pf.",
                                        "order.", "vehicle.", "economy.", "linkgraph.", "station.", "locale.",
                                        "gui.", "network.", "sound.", "music.", "news_display.")
            if len(option_names) != len(set(option_names)) or any(not name.startswith(supported_setting_groups) for name in option_names):
                raise RuntimeError("Native Game Options catalog contains duplicate names or out-of-scope settings")
            if "game_creation.generation_seed" in option_names:
                raise RuntimeError("Unsigned/random native generation seed must use its dedicated seed control")
            option_groups = {name.split(".", 1)[0] for name in option_names}
            if not {"difficulty", "economy", "construction", "vehicle", "station", "gui"}.issubset(option_groups):
                raise RuntimeError(f"Native Settings catalog did not cover expected game/client groups: {sorted(option_groups)}")
            if not any(option.flags & (1 << 8) for option in native_options):
                raise RuntimeError("Native Settings catalog did not mark any ClientSettings entries")
            print(f"PASS: OpenTTD Settings catalog contains {len(option_names)} untruncated signed integer/boolean entries with localized titles/help across groups {sorted(option_groups)}")
            invalid_options = [option for option in native_options if option.step < 1 or option.minimum > option.maximum or not option.minimum <= option.value <= option.maximum]
            if invalid_options:
                invalid_details = [
                    (bytes(option.name).split(b"\0", 1)[0].decode("utf-8"), option.value, option.minimum,
                     option.maximum, option.default_value, option.step, option.flags)
                    for option in invalid_options[:12]
                ]
                raise RuntimeError(f"Native Game Options catalog contains invalid range/value/step records: {invalid_details}")
            if any(option.step != 1 for option in native_options if option.flags & ((1 << 1) | (1 << 2))):
                raise RuntimeError("Boolean and dropdown Game Options must advance by one native value")
            option_by_name = {name: option for name, option in zip(option_names, native_options)}
            for native_name in ("difficulty.vehicle_breakdowns", "difficulty.disasters", "economy.inflation"):
                option = option_by_name.get(native_name)
                if option is None or option.minimum > option.value or option.value > option.maximum or option.flags & ~0x1FF:
                    raise RuntimeError(f"Native Game Options catalog omitted or malformed {native_name}")
            for native_name in ("difficulty.vehicle_breakdowns", "sound.confirm"):
                option = option_by_name[native_name]
                title = bytes(option.title).split(b"\0", 1)[0].decode("utf-8")
                help_text = bytes(option.help).split(b"\0", 1)[0].decode("utf-8")
                print(f"PASS: localized setting {native_name}: {ascii(title)}; help={ascii(help_text[:120])}")

            def option_record_by_name(name: str) -> GameOptionRecord | None:
                for option in state.native_game_options[:state.native_game_option_count]:
                    if bytes(option.name).split(b"\0", 1)[0].decode("utf-8") == name:
                        return option
                return None

            def advance_option_value(option: GameOptionRecord) -> int | None:
                if option.flags & (1 << 1):
                    return 0 if option.value else 1
                step = 1 if option.flags & (1 << 2) else option.step
                candidate = option.value + step
                if candidate > option.maximum:
                    candidate = option.value - step
                return candidate if option.minimum <= candidate <= option.maximum and candidate != option.value else None

            if args.mode == "singleplayer":
                original_breakdowns = state.native_vehicle_breakdowns
                if original_breakdowns > 2:
                    raise RuntimeError(f"OpenTTD published invalid vehicle-breakdown setting {original_breakdowns}")
                selected_breakdowns = (original_breakdowns + 1) % 3
                breakdown_option_result, breakdown_option_error, _, _ = request_command(
                    67, 4, selected_breakdowns, 0, setting_name="difficulty.vehicle_breakdowns"
                )
                if breakdown_option_result != 1:
                    raise RuntimeError(f"OpenTTD rejected vehicle-breakdown setting change: {breakdown_option_error:#x}")
                setting_deadline = time.monotonic() + 5
                while time.monotonic() < setting_deadline:
                    request_snapshot()
                    if state.native_vehicle_breakdowns == selected_breakdowns:
                        break
                    time.sleep(0.05)
                if state.native_vehicle_breakdowns != selected_breakdowns:
                    raise TimeoutError("Native vehicle-breakdown setting did not converge after the accepted request")
                restore_result, restore_error, _, _ = request_command(67, 4, original_breakdowns, 0,
                    setting_name="difficulty.vehicle_breakdowns")
                if restore_result != 1:
                    raise RuntimeError(f"OpenTTD rejected restoration of vehicle-breakdown setting: {restore_error:#x}")
                setting_deadline = time.monotonic() + 5
                while time.monotonic() < setting_deadline:
                    request_snapshot()
                    if state.native_vehicle_breakdowns == original_breakdowns:
                        break
                    time.sleep(0.05)
                if state.native_vehicle_breakdowns != original_breakdowns:
                    raise TimeoutError("Native vehicle-breakdown setting did not return to its original value")
                print("PASS: native vehicle-breakdown option changed through OpenTTD and converged to requested and restored values")
                original_inflation = state.native_economy_inflation
                if original_inflation not in (0, 1):
                    raise RuntimeError(f"OpenTTD published invalid inflation setting {original_inflation}")
                unknown_setting_result, unknown_setting_error, _, _ = request_command(67, 4, 1, 0,
                    setting_name="difficulty.ttd3d_unknown_setting")
                if unknown_setting_result != 0 or unknown_setting_error != INVALID_REQUEST:
                    raise RuntimeError("OpenTTD accepted an unknown native Game Options setting name")
                invalid_inflation_result, invalid_inflation_error, _, _ = request_command(67, 4, 2, 0,
                    setting_name="economy.inflation")
                if invalid_inflation_result != 0 or invalid_inflation_error != INVALID_REQUEST:
                    raise RuntimeError("OpenTTD accepted an out-of-range inflation setting")
                request_snapshot()
                if state.native_economy_inflation != original_inflation:
                    raise RuntimeError("Rejected inflation request changed native setting state")
                selected_inflation = 1 - original_inflation
                inflation_result, inflation_error, _, _ = request_command(67, 4, selected_inflation, 0,
                    setting_name="economy.inflation")
                if inflation_result != 1:
                    raise RuntimeError(f"OpenTTD rejected inflation setting change: {inflation_error:#x}")
                setting_deadline = time.monotonic() + 5
                while time.monotonic() < setting_deadline:
                    request_snapshot()
                    if state.native_economy_inflation == selected_inflation:
                        break
                    time.sleep(0.05)
                if state.native_economy_inflation != selected_inflation:
                    raise TimeoutError("Native inflation setting did not converge after the accepted request")
                restore_result, restore_error, _, _ = request_command(67, 4, original_inflation, 0,
                    setting_name="economy.inflation")
                if restore_result != 1:
                    raise RuntimeError(f"OpenTTD rejected restoration of inflation setting: {restore_error:#x}")
                setting_deadline = time.monotonic() + 5
                while time.monotonic() < setting_deadline:
                    request_snapshot()
                    if state.native_economy_inflation == original_inflation:
                        break
                    time.sleep(0.05)
                if state.native_economy_inflation != original_inflation:
                    raise TimeoutError("Native inflation setting did not return to its original value")
                print("PASS: native inflation option changed through OpenTTD and converged to requested and restored values")
                original_disasters = state.native_difficulty_disasters
                if original_disasters not in (0, 1):
                    raise RuntimeError(f"OpenTTD published invalid disaster setting {original_disasters}")
                selected_disasters = 1 - original_disasters
                disasters_result, disasters_error, _, _ = request_command(67, 4, selected_disasters, 0,
                    setting_name="difficulty.disasters")
                if disasters_result != 1:
                    raise RuntimeError(f"OpenTTD rejected disaster setting change: {disasters_error:#x}")
                setting_deadline = time.monotonic() + 5
                while time.monotonic() < setting_deadline:
                    request_snapshot()
                    if state.native_difficulty_disasters == selected_disasters:
                        break
                    time.sleep(0.05)
                if state.native_difficulty_disasters != selected_disasters:
                    raise TimeoutError("Native disaster setting did not converge after the accepted request")
                disasters_restore, disasters_restore_error, _, _ = request_command(67, 4, original_disasters, 0,
                    setting_name="difficulty.disasters")
                if disasters_restore != 1:
                    raise RuntimeError(f"OpenTTD rejected restoration of disaster setting: {disasters_restore_error:#x}")
                setting_deadline = time.monotonic() + 5
                while time.monotonic() < setting_deadline:
                    request_snapshot()
                    if state.native_difficulty_disasters == original_disasters:
                        break
                    time.sleep(0.05)
                if state.native_difficulty_disasters != original_disasters:
                    raise TimeoutError("Native disaster setting did not return to its original value")
                print("PASS: native disaster option changed through OpenTTD and converged to requested and restored values")

                tested_setting_groups = []
                for group_name in ("construction", "vehicle", "station"):
                    candidates = [option for option in state.native_game_options[:state.native_game_option_count]
                        if bytes(option.name).split(b"\0", 1)[0].decode("utf-8").startswith(group_name + ".")
                        and option.flags & (1 << 0) and not option.flags & (1 << 3)]
                    selected_option = next((option for option in candidates if advance_option_value(option) is not None), None)
                    if selected_option is None:
                        raise RuntimeError(f"OpenTTD exposed no editable current-game {group_name} option for native write verification")
                    setting_name = bytes(selected_option.name).split(b"\0", 1)[0].decode("utf-8")
                    original_value = selected_option.value
                    changed_value = advance_option_value(selected_option)
                    change_result, change_error, _, _ = request_command(67, 4, changed_value, 0, setting_name=setting_name)
                    if change_result != 1:
                        raise RuntimeError(f"OpenTTD rejected representative {group_name} setting {setting_name}: {change_error:#x}")
                    changed_record = option_record_by_name(setting_name)
                    if changed_record is None or changed_record.value != changed_value:
                        raise RuntimeError(f"Native {group_name} setting {setting_name} did not publish its changed value")
                    restore_result, restore_error, _, _ = request_command(67, 4, original_value, 0, setting_name=setting_name)
                    if restore_result != 1:
                        raise RuntimeError(f"OpenTTD rejected restoration of {group_name} setting {setting_name}: {restore_error:#x}")
                    restored_record = option_record_by_name(setting_name)
                    if restored_record is None or restored_record.value != original_value:
                        raise RuntimeError(f"Native {group_name} setting {setting_name} did not restore its original value")
                    tested_setting_groups.append(setting_name)
                client_setting_name = "sound.confirm"
                client_option = option_record_by_name(client_setting_name)
                if client_option is None or not client_option.flags & (1 << 8) or not client_option.flags & (1 << 0):
                    raise RuntimeError("OpenTTD did not publish sound.confirm as an editable ClientSettings entry")
                original_client_value = client_option.value
                changed_client_value = 0 if original_client_value else 1
                client_change, client_error, _, _ = request_command(67, 4, changed_client_value, 0,
                    setting_name=client_setting_name)
                if client_change != 1:
                    raise RuntimeError(f"OpenTTD rejected ClientSettings write for {client_setting_name}: {client_error:#x}")
                changed_client_option = option_record_by_name(client_setting_name)
                if changed_client_option is None or changed_client_option.value != changed_client_value:
                    raise RuntimeError("Native ClientSettings write did not converge to the changed value")
                client_restore, client_restore_error, _, _ = request_command(67, 4, original_client_value, 0,
                    setting_name=client_setting_name)
                if client_restore != 1:
                    raise RuntimeError(f"OpenTTD rejected restoration of {client_setting_name}: {client_restore_error:#x}")
                restored_client_option = option_record_by_name(client_setting_name)
                if restored_client_option is None or restored_client_option.value != original_client_value:
                    raise RuntimeError("Native ClientSettings value did not restore after conformance write")
                print(f"PASS: game settings changed/restored across {tested_setting_groups}; ClientSettings {client_setting_name} changed and restored")
            else:
                breakdown_option_result, breakdown_option_error, _, _ = request_command(67, 4, 0, 0,
                    setting_name="difficulty.vehicle_breakdowns")
                if breakdown_option_result != 0 or breakdown_option_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local bridge game-setting request")
                inflation_result, inflation_error, _, _ = request_command(67, 4, 1, 0,
                    setting_name="economy.inflation")
                if inflation_result != 0 or inflation_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local bridge inflation-setting request")
                disasters_result, disasters_error, _, _ = request_command(67, 4, 1, 0,
                    setting_name="difficulty.disasters")
                if disasters_result != 0 or disasters_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local bridge disaster-setting request")
                industry_result, industry_error, _, _ = request_command(
                    86, 0, state.map_width - 1, state.map_height - 1
                )
                if industry_result != 0 or industry_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local Scenario Editor industry placement")

            speed_result, speed_error, _, _ = request_command(13, 1, 0, 0)  # SetFastForward(true)
            if args.mode == "singleplayer":
                if speed_result != 1:
                    raise RuntimeError(f"Native fast-forward request failed with result/error {speed_result}/{speed_error}")
                request_snapshot()
                if state.native_game_speed == 100:
                    raise RuntimeError("OpenTTD did not publish fast-forward speed")
                normal_result, normal_error, _, _ = request_command(13, 0, 0, 0)
                if normal_result != 1:
                    raise RuntimeError(f"Native normal-speed request failed with result/error {normal_result}/{normal_error}")
                request_snapshot()
                if state.native_game_speed != 100:
                    raise RuntimeError("OpenTTD did not restore normal game speed")
            elif speed_result != 0 or speed_error != NETWORK_COMMAND_NOT_SUPPORTED:
                raise RuntimeError("Dedicated mode accepted local fast-forward control")
            else:
                request_snapshot()
                if state.native_game_speed != 100:
                    raise RuntimeError("Rejected dedicated fast-forward request changed game speed")

            tunnel_result, tunnel_error, _, _ = request_command(
                57, 0, state.map_width - 1, state.map_height - 1
            )  # BuildTunnel, rail; map-border tile must fail native placement validation.
            if args.mode == "singleplayer":
                if tunnel_result != 0 or tunnel_error == NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Native tunnel request did not reach OpenTTD placement validation")
            elif tunnel_result != 0 or tunnel_error != NETWORK_COMMAND_NOT_SUPPORTED:
                raise RuntimeError("Dedicated mode accepted a local tunnel construction request")

            convert_rail_result, convert_rail_error, _, _ = request_command(
                82, 0, state.map_width - 1, state.map_height - 1, state.map_width - 1, state.map_height - 1
            )
            if args.mode == "singleplayer":
                if convert_rail_result != 0 or convert_rail_error == NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Native rail conversion request did not reach OpenTTD placement validation")
            elif convert_rail_result != 0 or convert_rail_error != NETWORK_COMMAND_NOT_SUPPORTED:
                raise RuntimeError("Dedicated mode accepted local rail conversion")

            convert_road_result, convert_road_error, _, _ = request_command(
                83, 0, state.map_width - 1, state.map_height - 1, state.map_width - 1, state.map_height - 1
            )
            if args.mode == "singleplayer":
                if convert_road_result != 0 or convert_road_error == NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Native road conversion request did not reach OpenTTD placement validation")
            elif convert_road_result != 0 or convert_road_error != NETWORK_COMMAND_NOT_SUPPORTED:
                raise RuntimeError("Dedicated mode accepted local road conversion")

            for convert_query_kind, description in ((84, "rail"), (85, "road")):
                quote_result, quote_error, _, _ = request_command(
                    convert_query_kind, 0, state.map_width - 1, state.map_height - 1,
                    state.map_width - 1, state.map_height - 1
                )
                if args.mode == "singleplayer":
                    if quote_result != 0 or quote_error == NETWORK_COMMAND_NOT_SUPPORTED:
                        raise RuntimeError(f"Native {description} conversion quote did not reach OpenTTD validation")
                elif quote_result != 0 or quote_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError(f"Dedicated mode accepted a local {description} conversion quote")

            bridge_result, bridge_error, _, _ = request_command(
                58, 0, state.map_width - 1, state.map_height - 1, 1, 1
            )  # BuildBridge; invalid diagonal/border endpoints must be rejected or denied by authority.
            if args.mode == "singleplayer":
                if bridge_result != 0 or bridge_error == NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Native bridge request did not reach OpenTTD placement validation")
            elif bridge_result != 0 or bridge_error != NETWORK_COMMAND_NOT_SUPPORTED:
                raise RuntimeError("Dedicated mode accepted a local bridge construction request")

            waypoint_probe_result, waypoint_probe_error, _, _ = request_command(
                79, 0, state.map_width - 1, state.map_height - 1
            )  # BuildRailWaypoint; the border tile is invalid for construction.
            if args.mode == "singleplayer":
                if waypoint_probe_result != 0 or waypoint_probe_error == NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Native waypoint request did not reach OpenTTD placement validation")
            elif waypoint_probe_result != 0 or waypoint_probe_error != NETWORK_COMMAND_NOT_SUPPORTED:
                raise RuntimeError("Dedicated mode accepted a local waypoint construction request")

            waypoint_quote_probe_result, waypoint_quote_probe_error, _, _ = request_command(
                79, 0x80, state.map_width - 1, state.map_height - 1
            )  # Quote-only waypoint request must still require native authority.
            if args.mode == "singleplayer":
                if waypoint_quote_probe_result != 0 or waypoint_quote_probe_error == NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Waypoint cost quote did not reach OpenTTD validation")
            elif waypoint_quote_probe_result != 0 or waypoint_quote_probe_error != NETWORK_COMMAND_NOT_SUPPORTED:
                raise RuntimeError("Dedicated mode accepted a local waypoint cost quote")

            waypoint_live_quote_result, waypoint_live_quote_error, _, _ = request_command(
                81, 0, state.map_width - 1, state.map_height - 1
            )  # Dedicated live preview quote must still require native authority.
            if args.mode == "singleplayer":
                if waypoint_live_quote_result != 0 or waypoint_live_quote_error == NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Live waypoint preview quote did not reach OpenTTD validation")
            elif waypoint_live_quote_result != 0 or waypoint_live_quote_error != NETWORK_COMMAND_NOT_SUPPORTED:
                raise RuntimeError("Dedicated mode accepted a local live waypoint preview quote")

            waypoint_remove_probe_result, waypoint_remove_probe_error, _, _ = request_command(
                80, 0, state.map_width - 1, state.map_height - 1
            )  # RemoveRailWaypoint; border tile is invalid for removal.
            if args.mode == "singleplayer":
                if waypoint_remove_probe_result != 0 or waypoint_remove_probe_error == NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Native waypoint removal request did not reach OpenTTD validation")
            elif waypoint_remove_probe_result != 0 or waypoint_remove_probe_error != NETWORK_COMMAND_NOT_SUPPORTED:
                raise RuntimeError("Dedicated mode accepted a local waypoint removal request")

            # Commands run only against this isolated, disposable generated world.
            rail_result, rail_error, rail_cost, rail_extra = request_command(2, 0, single_rail_tile[0], single_rail_tile[1])  # BuildSingleRail, Track::X
            signal_result, signal_error, signal_cost, signal_extra = request_command(
                8, 0, single_rail_tile[0], single_rail_tile[1]
            )  # BuildSignal, Track::X
            if args.mode == "singleplayer":
                request_snapshot()
                signals_after_build = {
                    (state.tiles[index].x, state.tiles[index].y): state.tiles[index]
                    for index in range(state.tile_count)
                }
                built_signal = signals_after_build.get(single_rail_tile)
                if built_signal is None or (built_signal.feature_flags & 0x01) == 0 or built_signal.signal_trackdirs == 0:
                    raise RuntimeError("Native signal build completed without directional signal presence in the tile snapshot")
                if built_signal.signal_green_trackdirs & ~built_signal.signal_trackdirs:
                    raise RuntimeError("Native signal snapshot reports a green direction without a signal")
            signal_remove_result, signal_remove_error, signal_remove_cost, signal_remove_extra = request_command(
                9, 0, single_rail_tile[0], single_rail_tile[1]
            )  # RemoveSignal, Track::X
            if args.mode == "singleplayer":
                request_snapshot()
                signals_after_remove = {
                    (state.tiles[index].x, state.tiles[index].y): state.tiles[index]
                    for index in range(state.tile_count)
                }
                removed_signal = signals_after_remove.get(single_rail_tile)
                if removed_signal is None or (removed_signal.feature_flags & 0x01) != 0 or removed_signal.signal_trackdirs != 0:
                    raise RuntimeError("Native signal removal completed but the tile snapshot still reports signals")
                # Build native path-one-way semaphore signals through the packed
                # request options, then verify OpenTTD publishes their semantics.
                path_semaphore_argument = 0 | (5 << 3) | (1 << 6)
                path_signal_result, path_signal_error, _, _ = request_command(
                    8, path_semaphore_argument, single_rail_tile[0], single_rail_tile[1]
                )
                if path_signal_result != 1:
                    raise RuntimeError(f"Native path semaphore signal build failed with {path_signal_result}/{path_signal_error}")
                request_snapshot()
                signal_tile = next((state.tiles[index] for index in range(state.tile_count)
                                    if (state.tiles[index].x, state.tiles[index].y) == single_rail_tile), None)
                if signal_tile is None or signal_tile.signal_trackdirs == 0:
                    raise RuntimeError("Native path signal was missing from the post-build tile snapshot")
                for trackdir in range(16):
                    if signal_tile.signal_trackdirs & (1 << trackdir):
                        native_type = (signal_tile.signal_type_by_trackdir >> (trackdir * 3)) & 0x7
                        if native_type != 5 or not (signal_tile.signal_semaphore_trackdirs & (1 << trackdir)):
                            raise RuntimeError("OpenTTD snapshot did not preserve path-one-way semaphore signal settings")
                remove_path_signal_result, remove_path_signal_error, _, _ = request_command(
                    9, 0, single_rail_tile[0], single_rail_tile[1]
                )
                if remove_path_signal_result != 1:
                    raise RuntimeError(f"Native path signal cleanup failed with {remove_path_signal_result}/{remove_path_signal_error}")
                # signal_tile is the latest authoritative snapshot of the same
                # rail segment; avoid inserting a region read between the
                # asynchronous native signal removal and the next command.
                straight_rail = signal_tile
                if straight_rail is None or straight_rail.rail_track_bits not in (0x01, 0x02):
                    raise RuntimeError("Waypoint fixture rail is not a native straight X/Y segment")
                waypoint_axis = 0 if straight_rail.rail_track_bits == 0x01 else 1
                parallel_tile = (single_rail_tile[0], single_rail_tile[1] + 1) if waypoint_axis == 0 else (single_rail_tile[0] + 1, single_rail_tile[1])
                parallel_rail_result, parallel_rail_error, _, _ = request_command(
                    2, waypoint_axis, parallel_tile[0], parallel_tile[1]
                )  # Build a second parallel track for rectangular waypoint placement.
                if parallel_rail_result != 1:
                    raise RuntimeError(f"Could not build parallel waypoint fixture rail: {parallel_rail_result}/{parallel_rail_error}")
                request_snapshot()
                waypoint_fixture = {
                    (state.tiles[index].x, state.tiles[index].y): (
                        state.tiles[index].rail_track_bits, state.tiles[index].station_type,
                        state.tiles[index].entity_id, state.tiles[index].tile_type,
                    )
                    for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) in (single_rail_tile, parallel_tile)
                }
                money_before_waypoint_quote = state.company_money
                waypoint_quote_result, waypoint_quote_error, waypoint_quote_cost, _ = request_command(
                    79, waypoint_axis | (1 << 1) | 0x80, single_rail_tile[0], single_rail_tile[1]
                )  # QueryCost only for a two-track waypoint; bit 7 suppresses execution.
                if waypoint_quote_result != 1 or waypoint_quote_cost != 900:
                    raise RuntimeError(f"Native two-track waypoint quote expected 900, got {waypoint_quote_result}/{waypoint_quote_error}/{waypoint_quote_cost}")
                waypoint_preview_result, waypoint_preview_error, waypoint_preview_cost, _ = request_command(
                    81, waypoint_axis | (1 << 1), single_rail_tile[0], single_rail_tile[1]
                )  # Dedicated read-only request used by the drag preview.
                if waypoint_preview_result != 1 or waypoint_preview_cost != waypoint_quote_cost:
                    raise RuntimeError(f"Live waypoint preview quote mismatch: {waypoint_preview_result}/{waypoint_preview_error}/{waypoint_preview_cost}")
                request_snapshot()
                waypoint_after_quote = {
                    (state.tiles[index].x, state.tiles[index].y): (
                        state.tiles[index].rail_track_bits, state.tiles[index].station_type,
                        state.tiles[index].entity_id, state.tiles[index].tile_type,
                    )
                    for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) in (single_rail_tile, parallel_tile)
                }
                if state.company_money != money_before_waypoint_quote or any(
                    point not in waypoint_after_quote or point not in waypoint_fixture or
                    waypoint_after_quote[point] != waypoint_fixture[point]
                    for point in (single_rail_tile, parallel_tile)
                ):
                    raise RuntimeError("Waypoint QueryCost changed track, station identity or company cash")
                print(f"PASS: native two-track waypoint quote cost={waypoint_quote_cost}; no station, rail, or cash side effects")
                waypoint_result, waypoint_error, waypoint_cost, _ = request_command(
                    79, waypoint_axis | (1 << 1), single_rail_tile[0], single_rail_tile[1]
                )
                if waypoint_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native rail waypoint construction: {waypoint_result}/{waypoint_error}")
            rail_line_result, rail_line_error, rail_line_cost, rail_line_extra = request_command(
                6, 0, rail_pair[0][0], rail_pair[0][1], rail_pair[1][0], rail_pair[1][1]
            )  # BuildRailLine, Track::X
            if args.mode == "singleplayer":
                request_snapshot()
                built_waypoint = next((state.tiles[index] for index in range(state.tile_count)
                                       if (state.tiles[index].x, state.tiles[index].y) == single_rail_tile), None)
                if built_waypoint is None or built_waypoint.station_type != 7 or built_waypoint.rail_track_bits != straight_rail.rail_track_bits:
                    raise RuntimeError("Native waypoint command did not publish the expected rail waypoint and preserved track")
                built_parallel_waypoint = next((state.tiles[index] for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) == parallel_tile), None)
                if built_parallel_waypoint is None or built_parallel_waypoint.station_type != 7 or built_parallel_waypoint.rail_track_bits != straight_rail.rail_track_bits:
                    raise RuntimeError("Native multi-track waypoint did not include its second parallel track")
                print(f"PASS: native two-track rail waypoint built on {('X' if waypoint_axis == 0 else 'Y')}-axis rails at {single_rail_tile} and {parallel_tile}; cost={waypoint_cost}; station type and track axes verified")
                remove_waypoint_result, remove_waypoint_error, _, _ = request_command(
                    80, waypoint_axis | (1 << 1), single_rail_tile[0], single_rail_tile[1]
                )  # Remove both waypoint platforms while preserving the underlying rails.
                if remove_waypoint_result != 1:
                    raise RuntimeError(f"Native rail waypoint removal failed: {remove_waypoint_result}/{remove_waypoint_error}")
                request_snapshot()
                restored_rail = next((state.tiles[index] for index in range(state.tile_count)
                                      if (state.tiles[index].x, state.tiles[index].y) == single_rail_tile), None)
                if restored_rail is None or restored_rail.rail_track_bits != straight_rail.rail_track_bits:
                    raise RuntimeError("Native waypoint removal did not restore the underlying rail tile")
                restored_parallel_rail = next((state.tiles[index] for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) == parallel_tile), None)
                if restored_parallel_rail is None or restored_parallel_rail.rail_track_bits != straight_rail.rail_track_bits:
                    raise RuntimeError("Native waypoint removal did not preserve the second underlying rail")
                print("PASS: native two-track waypoint removal preserved both OpenTTD rail tiles")
                remove_parallel_result, remove_parallel_error, _, _ = request_command(
                    3, waypoint_axis, parallel_tile[0], parallel_tile[1]
                )  # RemoveSingleRail test fixture cleanup.
                if remove_parallel_result != 1:
                    raise RuntimeError(f"Could not remove parallel rail fixture after waypoint check: {remove_parallel_result}/{remove_parallel_error}")
                rail_bits_after_build = {
                    (state.tiles[index].x, state.tiles[index].y): state.tiles[index].rail_track_bits
                    for index in range(state.tile_count)
                }
                if rail_bits_after_build.get(rail_pair[0], 0) == 0 or rail_bits_after_build.get(rail_pair[1], 0) == 0:
                    raise RuntimeError("Native rail drag command completed without track bits appearing on both tiles")
                if not any(features & (1 << 1) for features in request_map_overview()):
                    raise RuntimeError("Native map overview failed to detect the built railway feature")
            rail_line_remove_result, rail_line_remove_error, rail_line_remove_cost, rail_line_remove_extra = request_command(
                7, 0, rail_pair[0][0], rail_pair[0][1], rail_pair[1][0], rail_pair[1][1]
            )  # RemoveRailLine, Track::X
            if args.mode == "singleplayer":
                request_snapshot()
                rail_bits_after_remove = {
                    (state.tiles[index].x, state.tiles[index].y): state.tiles[index].rail_track_bits
                    for index in range(state.tile_count)
                }
                if rail_bits_after_remove.get(rail_pair[0], 0) != 0 or rail_bits_after_remove.get(rail_pair[1], 0) != 0:
                    raise RuntimeError("Native rail removal completed but track bits remain on the test tiles")
                rail_rebuild_result, rail_rebuild_error, _, _ = request_command(
                    6, 0, rail_pair[0][0], rail_pair[0][1], rail_pair[1][0], rail_pair[1][1]
                )
                if rail_rebuild_result != 1:
                    raise RuntimeError(f"Could not rebuild rail for native dynamite test: {rail_rebuild_result}/{rail_rebuild_error}")
                clear_rail_result, clear_rail_error, _, _ = request_command(
                    55, 0, rail_pair[0][0], rail_pair[0][1], rail_pair[1][0], rail_pair[1][1]
                )
                if clear_rail_result != 1:
                    raise RuntimeError(f"Native ClearArea rejected the two-tile rail footprint: {clear_rail_result}/{clear_rail_error}")
                request_snapshot()
                rail_after_dynamite = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                if any(rail_after_dynamite.get(point) is None or rail_after_dynamite[point].tile_type != 0 or
                       rail_after_dynamite[point].rail_track_bits != 0 for point in rail_pair):
                    raise RuntimeError(f"Native dynamite did not clear both rail tiles: {[(p, rail_after_dynamite.get(p).tile_type if rail_after_dynamite.get(p) else None) for p in rail_pair]}")
            road_result, road_error, road_cost, road_extra = request_command(4, 0, road_start[0], road_start[1], road_end[0], road_end[1])  # Build road drag, Axis::X
            if args.mode == "singleplayer":
                request_snapshot()
                road_bits_after_build = {
                    (state.tiles[index].x, state.tiles[index].y): state.tiles[index].road_bits
                    for index in range(state.tile_count)
                }
                if road_bits_after_build.get(road_pair[0], 0) == 0 or road_bits_after_build.get(road_pair[1], 0) == 0:
                    raise RuntimeError("Native road drag command completed without road bits appearing on both tiles")
                if not any(features & (1 << 2) for features in request_map_overview()):
                    raise RuntimeError("Native map overview failed to detect the built road feature")
            remove_result, remove_error, remove_cost, remove_extra = request_command(5, 0, road_start[0], road_start[1], road_end[0], road_end[1])  # Remove road drag, Axis::X
            if args.mode == "singleplayer":
                time.sleep(0.25)
                request_snapshot()
                road_bits_after_remove = {
                    (state.tiles[index].x, state.tiles[index].y): state.tiles[index].road_bits
                    for index in range(state.tile_count)
                }
                if road_bits_after_remove.get(road_pair[0], 0) != 0 or road_bits_after_remove.get(road_pair[1], 0) != 0:
                    raise RuntimeError(
                        f"Native road removal left road bits: start={road_bits_after_remove.get(road_pair[0], -1)}, "
                        f"end={road_bits_after_remove.get(road_pair[1], -1)} at {road_pair}; removal cost={remove_cost}; "
                        f"bridge extra error={remove_extra}"
                    )
                road_rebuild_result, road_rebuild_error, _, _ = request_command(
                    4, 0, road_start[0], road_start[1], road_end[0], road_end[1]
                )
                if road_rebuild_result != 1:
                    raise RuntimeError(f"Could not rebuild road for native dynamite test: {road_rebuild_result}/{road_rebuild_error}")
                clear_road_result, clear_road_error, _, _ = request_command(
                    55, 0, road_start[0], road_start[1], road_end[0], road_end[1]
                )
                if clear_road_result != 1:
                    raise RuntimeError(f"Native ClearArea rejected the two-tile road footprint: {clear_road_result}/{clear_road_error}")
                request_snapshot()
                road_after_dynamite = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                if any(road_after_dynamite.get(point) is None or road_after_dynamite[point].tile_type != 0 or
                       road_after_dynamite[point].road_bits != 0 for point in road_pair):
                    raise RuntimeError(f"Native dynamite did not clear both road tiles: {[(p, road_after_dynamite.get(p).tile_type if road_after_dynamite.get(p) else None) for p in road_pair]}")
            station_result, station_error, station_cost, station_extra = request_command(
                10, 4, station_rectangle[0][0], station_rectangle[0][1],
                station_rectangle[5][0], station_rectangle[5][1]
            )  # Build a native 2-platform x 3-tile rail station
            if args.mode == "singleplayer":
                request_snapshot()
                station_tiles_after_build = {
                    (state.tiles[index].x, state.tiles[index].y): state.tiles[index]
                    for index in range(state.tile_count)
                }
                if any(station_tiles_after_build.get(tile) is None or station_tiles_after_build[tile].tile_type != 5
                       or station_tiles_after_build[tile].station_type != 0 for tile in station_rectangle):
                    raise RuntimeError(f"Native 2-platform rail station build did not create all six station tiles at {station_rectangle}")
                if not any(features & (1 << 5) for features in request_map_overview()):
                    raise RuntimeError("Native map overview failed to detect the built station feature")
                built_station_id = station_tiles_after_build[station_pair[0]].entity_id
                built_station = next((entity for entity in state.entities[:state.entity_count]
                                      if entity.kind == 1 and entity.id == built_station_id), None)
                if built_station is None or not bytes(built_station.name).split(b"\0", 1)[0]:
                    raise RuntimeError("Newly built native station did not publish its OpenTTD name metadata")
                built_station = NativeEntityRecord.from_buffer_copy(bytes(built_station))
                if built_station.metric_c > 255 or built_station.metric_d > 64 or built_station.cargo_rating_mask.bit_count() != built_station.metric_d:
                    raise RuntimeError("Native station cargo rating aggregates are inconsistent")
                if state.station_cargo_count > 8192 or state.station_cargo_truncated != 0:
                    raise RuntimeError("Native station cargo detail table is invalid or unexpectedly truncated")
                cargo_rows = [row for row in state.station_cargo[:state.station_cargo_count] if row.station_id == built_station_id]
                cargo_types = [row.cargo_type for row in cargo_rows]
                if len(cargo_types) != len(set(cargo_types)) or any(row.cargo_type >= 64 or row.flags & ~0x03 for row in cargo_rows):
                    raise RuntimeError("Native station per-cargo records contain duplicate IDs or invalid flags")
                for row in cargo_rows:
                    bit = 1 << row.cargo_type
                    if bool(row.flags & 0x01) != bool(built_station.cargo_acceptance_mask & bit):
                        raise RuntimeError("Native station cargo acceptance detail disagrees with its aggregate mask")
                    if bool(row.flags & 0x02) != bool(built_station.cargo_rating_mask & bit):
                        raise RuntimeError("Native station cargo rating detail disagrees with its aggregate mask")
                if sum(row.waiting for row in cargo_rows) != built_station.metric_b:
                    raise RuntimeError("Native station per-cargo waiting counts disagree with the aggregate")
                directory_total, directory_rows = request_entity_directory()
                if directory_total != len(directory_rows):
                    raise RuntimeError(f"Native entity directory page omitted rows: total={directory_total}, page={len(directory_rows)}")
                directory_keys = [(row.kind, row.id) for row in directory_rows]
                if len(directory_keys) != len(set(directory_keys)):
                    raise RuntimeError("Native entity directory returned duplicate station/industry/town IDs")
                directory_station = next((row for row in directory_rows if row.kind == 1 and row.id == built_station_id), None)
                if directory_station is None or (directory_station.tile_x, directory_station.tile_y) != (built_station.tile_x, built_station.tile_y):
                    raise RuntimeError(f"Map-wide native station directory omitted or mislocated station id={built_station_id}; total={directory_total}, rows={len(directory_rows)}, region=({built_station.tile_x},{built_station.tile_y},{bytes(built_station.name)!r}), directory={None if directory_station is None else (directory_station.tile_x, directory_station.tile_y, bytes(directory_station.name))}")
            station_remove_result, station_remove_error, station_remove_cost, station_remove_extra = request_command(
                11, 4, station_rectangle[0][0], station_rectangle[0][1],
                station_rectangle[5][0], station_rectangle[5][1]
            )  # Remove native 2-platform rail station rectangle
            if args.mode == "singleplayer":
                time.sleep(0.25)
                request_snapshot()
                station_tiles_after_remove = {
                    (state.tiles[index].x, state.tiles[index].y): state.tiles[index].tile_type
                    for index in range(state.tile_count)
                }
                if any(station_tiles_after_remove.get(tile) == 5 for tile in station_rectangle):
                    raise RuntimeError(f"Native rail station removal left station tiles at {station_rectangle}")
                depot_result, depot_error, _, _ = request_command(22, 3, depot_tile[0], depot_tile[1])
                if depot_result != 1:
                    raise RuntimeError(f"OpenTTD rejected a clear flat train depot: {depot_result}/{depot_error}")
                request_fleet_snapshot()
                published_cargo_types = [item.cargo_type for item in state.cargos[:state.cargo_count]]
                if len(set(published_cargo_types)) != len(published_cargo_types):
                    raise RuntimeError(f"Native cargo catalog repeated cargo IDs: {published_cargo_types}")
                native_cargo_classes = {
                    bytes(item.name).split(b"\0", 1)[0].decode("utf-8", "replace"): item.reserved[0] | (item.reserved[1] << 8)
                    for item in state.cargos[:state.cargo_count]
                }
                for cargo_name, class_bit in (("Passengers", 0), ("Coal", 4), ("Oil", 6)):
                    classes = native_cargo_classes.get(cargo_name)
                    if classes is None or not (classes & (1 << class_bit)):
                        raise RuntimeError(f"Native CargoClasses metadata omitted {cargo_name} class bit {class_bit}")
                def has_alternate_refit(engine: EngineRecord) -> bool:
                    return any(cargo.cargo_type != engine.cargo_type and
                               (engine.refit_mask & (1 << cargo.cargo_type))
                               for cargo in state.cargos[:state.cargo_count])

                train_engine = next((item for item in state.engines[:state.engine_count]
                                     if item.vehicle_type == 0 and not (item.flags & 0x01)), None)
                if train_engine is None:
                    raise RuntimeError("Native engine catalog did not publish a buildable train locomotive")
                train_engine_class = train_engine.reserved[0]
                if train_engine_class > 4:
                    raise RuntimeError(f"Native train engine catalog returned invalid EngineClass {train_engine_class}")
                ship_engine = next((item for item in state.engines[:state.engine_count]
                                    if item.vehicle_type == 2 and any(
                                        cargo.cargo_type != item.cargo_type and
                                        (item.refit_mask & (1 << cargo.cargo_type))
                                        for cargo in state.cargos[:state.cargo_count]
                                    )), None)
                if ship_engine is None:
                    raise RuntimeError("Native engine catalog did not publish a buildable ship")
                water_tiles = {(item.x, item.y) for item in state.tiles[:state.tile_count]
                               if item.tile_type == 6 and item.slope == 0}
                ship_depot_tile = next(((x, y) for x, y in water_tiles if (x + 1, y) in water_tiles), None)
                if ship_depot_tile is None:
                    for overview_index, cell in enumerate(state.map_overview[:state.map_overview_count]):
                        if not (cell.feature_flags & (1 << 6)):
                            continue
                        center_x = ((2 * (overview_index % 64) + 1) * state.map_width) // 128
                        center_y = ((2 * (overview_index // 64) + 1) * state.map_height) // 128
                        region_x = max(1, min(center_x - 64, state.map_width - 128))
                        region_y = max(1, min(center_y - 64, state.map_height - 128))
                        request_snapshot(region_x, region_y)
                        water_tiles = {(item.x, item.y) for item in state.tiles[:state.tile_count]
                                       if item.tile_type == 6 and item.slope == 0}
                        ship_depot_tile = next(((x, y) for x, y in water_tiles if (x + 1, y) in water_tiles), None)
                        if ship_depot_tile is not None:
                            break
                if ship_depot_tile is None:
                    raise RuntimeError("Snapshot did not contain two adjacent flat water tiles for a ship depot")
                ship_depot_result, ship_depot_error, _, _ = request_command(
                    41, 0, ship_depot_tile[0], ship_depot_tile[1]
                )
                if ship_depot_result != 1:
                    raise RuntimeError(f"OpenTTD rejected a native two-tile ship depot: {ship_depot_result}/{ship_depot_error}")
                request_fleet_snapshot()
                ship_ids_before_purchase = {
                    vehicle.id for vehicle in state.vehicles[:state.vehicle_count]
                    if vehicle.vehicle_type == 2 and vehicle.owner == state.local_company
                }
                buy_ship_result, buy_ship_error, _, _ = request_command(
                    42, ship_engine.id, ship_depot_tile[0], ship_depot_tile[1]
                )
                if buy_ship_result != 1:
                    raise RuntimeError(f"OpenTTD rejected purchasing its first available ship: {buy_ship_result}/{buy_ship_error}")
                request_fleet_snapshot()
                ship = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                             if vehicle.vehicle_type == 2 and vehicle.owner == state.local_company and
                             vehicle.id not in ship_ids_before_purchase), None)
                if ship is None:
                    raise RuntimeError(
                        "Native ship purchase succeeded but no newly created local ship appeared in the fleet snapshot: "
                        f"before={sorted(ship_ids_before_purchase)}, "
                        f"after={[vehicle.id for vehicle in state.vehicles[:state.vehicle_count] if vehicle.vehicle_type == 2 and vehicle.owner == state.local_company]}"
                    )
                ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == ship.id), None)
                if ship_detail is None or ship_detail.refit_mask != ship_engine.refit_mask:
                    raise RuntimeError("Native ship detail refit mask did not match its OpenTTD engine catalog mask")
                refit_cargo = next((cargo for cargo in state.cargos[:state.cargo_count]
                                    if cargo.cargo_type != ship.cargo_type and
                                    ship_detail is not None and (ship_detail.refit_mask & (1 << cargo.cargo_type))), None)
                if ship_detail is None or refit_cargo is None:
                    raise RuntimeError(f"Purchased refittable ship did not publish a distinct native cargo choice: cargo={ship.cargo_type}, mask={ship_detail.refit_mask if ship_detail else 0:#x}")
                native_refit_options = request_refit_options(ship.id)
                if not native_refit_options:
                    raise RuntimeError("OpenTTD returned no native refit choices for a refittable ship")
                option_keys = [(option.cargo_type, option.subtype) for option in native_refit_options]
                if len(option_keys) != len(set(option_keys)):
                    raise RuntimeError("Native refit option list contains duplicate cargo/subtype choices")
                if any(option.cargo_type >= 64 or not (ship_detail.refit_mask & (1 << option.cargo_type)) for option in native_refit_options):
                    raise RuntimeError("Native refit option list contains a cargo outside the vehicle's OpenTTD refit mask")
                for cargo_id in {option.cargo_type for option in native_refit_options}:
                    if not any(option.cargo_type == cargo_id and option.subtype == 0xFF for option in native_refit_options):
                        raise RuntimeError("Native refit option list omitted OpenTTD's keep-current-subtype choice")
                native_refit_option = next((option for option in native_refit_options if option.cargo_type == refit_cargo.cargo_type), None)
                if native_refit_option is None:
                    raise RuntimeError("OpenTTD native refit option query omitted a cargo accepted by its vehicle mask")
                ship_refit_result, ship_refit_error, _, _ = request_command(44, native_refit_option.subtype, ship.id, native_refit_option.cargo_type)
                if ship_refit_result != 1:
                    raise RuntimeError(f"OpenTTD rejected refitting the native ship: {ship_refit_result}/{ship_refit_error}")
                request_fleet_snapshot()
                refitted_ship = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                      if vehicle.id == ship.id), None)
                if refitted_ship is None or refitted_ship.cargo_type != refit_cargo.cargo_type:
                    raise RuntimeError("Native ship refit command succeeded but cargo type did not update in the fleet snapshot")
                dock_build_tile = None
                visited_regions: set[tuple[int, int]] = set()
                coast_offsets = ((1, 0), (-1, 0), (0, 1), (0, -1))
                for overview_index, cell in enumerate(state.map_overview[:state.map_overview_count]):
                    if not (cell.feature_flags & (1 << 6)):
                        continue
                    center_x = ((2 * (overview_index % 64) + 1) * state.map_width) // 128
                    center_y = ((2 * (overview_index // 64) + 1) * state.map_height) // 128
                    region_x = max(1, min(center_x - 64, state.map_width - 128))
                    region_y = max(1, min(center_y - 64, state.map_height - 128))
                    if (region_x, region_y) in visited_regions:
                        continue
                    visited_regions.add((region_x, region_y))
                    request_snapshot(region_x, region_y)
                    region_tiles = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                    candidates = []
                    for (x, y), item in region_tiles.items():
                        if item.tile_type != 0 or item.slope == 0:
                            continue
                        if any(region_tiles.get((x + dx, y + dy)) is not None and
                               region_tiles[(x + dx, y + dy)].tile_type == 6 and
                               region_tiles.get((x + 2 * dx, y + 2 * dy)) is not None and
                               region_tiles[(x + 2 * dx, y + 2 * dy)].tile_type == 6
                               for dx, dy in coast_offsets):
                            candidates.append((x, y))
                    for candidate in candidates:
                        dock_result, _, _, _ = request_command(40, 0, candidate[0], candidate[1])
                        if dock_result == 1:
                            dock_build_tile = candidate
                            break
                    if dock_build_tile is not None:
                        break
                if dock_build_tile is None:
                    raise RuntimeError("OpenTTD smoke map did not yield a valid native dock site")
                request_snapshot(*dock_build_tile)
                dock_tile = next((item for item in state.tiles[:state.tile_count]
                                  if (item.x, item.y) == dock_build_tile), None)
                if dock_tile is None or dock_tile.tile_type != 5 or dock_tile.station_type != 5 or dock_tile.reserved > 3:
                    raise RuntimeError("Native dock command succeeded but its authoritative station tile was not published")
                dock_station_type = int(dock_tile.station_type)
                ship_order_result, ship_order_error, _, _ = request_command(
                    24, 0, ship.id, dock_tile.entity_id
                )
                if ship_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected inserting a native dock order on the ship: {ship_order_result}/{ship_order_error}")
                request_fleet_snapshot()
                ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == ship.id), None)
                dock_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                   if order.vehicle_id == ship.id and order.order_index == 0), None)
                if ship_detail is None or ship_detail.order_count != 1 or dock_order is None or dock_order.destination != dock_tile.entity_id:
                    raise RuntimeError("Native ship dock order was not retained in authoritative vehicle order state")
                ship_second_order_result, ship_second_order_error, _, _ = request_command(
                    24, 1, ship.id, dock_tile.entity_id
                )
                if ship_second_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected a second ship dock order: {ship_second_order_result}/{ship_second_order_error}")
                request_fleet_snapshot()
                ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == ship.id), None)
                ship_orders = sorted((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                      if order.vehicle_id == ship.id), key=lambda order: order.order_index)
                if ship_detail is None or ship_detail.manual_order_count != 2 or len(ship_orders) != 2:
                    raise RuntimeError("Second ship dock order was not retained in native order state")
                depot_insert_result, depot_insert_error, _, depot_insert_extra = request_command(93, 2, ship.id, 0)
                if depot_insert_result != 1:
                    raise RuntimeError(f"OpenTTD rejected inserting a persistent nearest-depot order for ship {ship.id} (detail={ship_detail.id if ship_detail else None}): {depot_insert_result}/{depot_insert_error}, extra={depot_insert_extra}")
                request_fleet_snapshot()
                depot_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                    if order.vehicle_id == ship.id and order.order_index == 2), None)
                if (depot_order is None or depot_order.order_type != 2 or depot_order.destination != 0xFFFF or
                        depot_order.depot_order_type != 0x02 or depot_order.depot_action_type != 0x02):
                    raise RuntimeError("Nearest-depot order did not converge in OpenTTD's authoritative order snapshot")
                depot_action_result, depot_action_error, _, _ = request_command(50, (2 << 8) | 4, ship.id, 2)
                if depot_action_result != 1:
                    raise RuntimeError(f"OpenTTD rejected configuring nearest-depot stop action: {depot_action_result}/{depot_action_error}")
                request_fleet_snapshot()
                depot_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                    if order.vehicle_id == ship.id and order.order_index == 2), None)
                if depot_order is None or (depot_order.depot_action_type & 0x03) != 0x03:
                    raise RuntimeError("Nearest-depot stop action did not converge in OpenTTD's authoritative snapshot")
                delete_depot_result, delete_depot_error, _, _ = request_command(36, 0, ship.id, 2)
                if delete_depot_result != 1:
                    raise RuntimeError(f"OpenTTD rejected deleting the nearest-depot order: {delete_depot_result}/{delete_depot_error}")
                request_fleet_snapshot()
                ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == ship.id), None)
                if ship_detail is None or ship_detail.manual_order_count != 2:
                    raise RuntimeError("Deleting the nearest-depot order did not restore the original ship order list")
                conditional_insert_result, conditional_insert_error, _, _ = request_command(
                    92, 2, ship.id, 0
                )
                if conditional_insert_result != 1:
                    raise RuntimeError(f"OpenTTD rejected inserting a native conditional order: {conditional_insert_result}/{conditional_insert_error}")
                request_fleet_snapshot()
                conditional_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                          if order.vehicle_id == ship.id and order.order_index == 2), None)
                if conditional_order is None or conditional_order.order_type != 7:
                    raise RuntimeError("Native conditional order insertion did not appear in the authoritative order snapshot")
                conditional_order_fields = []
                for modify_flag, value in ((5, 1), (6, 5), (7, 37), (8, 1)):
                    result, error, _, _ = request_command(50, (value << 8) | modify_flag, ship.id, 2)
                    if result != 1:
                        raise RuntimeError(f"OpenTTD rejected conditional field {modify_flag}={value}: {result}/{error}")
                    request_fleet_snapshot()
                    conditional_order_fields.append((modify_flag, value))
                conditional_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                          if order.vehicle_id == ship.id and order.order_index == 2), None)
                if (conditional_order is None or conditional_order.order_type != 7 or
                        conditional_order.condition_variable != 1 or conditional_order.condition_comparator != 5 or
                        conditional_order.condition_value != 37 or conditional_order.condition_skip_to_order != 1):
                    raise RuntimeError("Native conditional order fields did not converge in OpenTTD's authoritative order snapshot")
                delete_conditional_result, delete_conditional_error, _, _ = request_command(36, 0, ship.id, 2)
                if delete_conditional_result != 1:
                    raise RuntimeError(f"OpenTTD rejected deleting the native conditional order: {delete_conditional_result}/{delete_conditional_error}")
                request_fleet_snapshot()
                ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == ship.id), None)
                if ship_detail is None or ship_detail.manual_order_count != 2:
                    raise RuntimeError("Deleting the native conditional order did not restore the original ship order list")
                original_current_order = ship_detail.current_order_index
                skip_target_order = (original_current_order + 1) % ship_detail.manual_order_count
                skip_order_result, skip_order_error, _, _ = request_command(87, 0, ship.id, skip_target_order)
                if skip_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected skipping a ship to a selected order: {skip_order_result}/{skip_order_error}")
                request_fleet_snapshot()
                ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == ship.id), None)
                if ship_detail is None or ship_detail.current_order_index != skip_target_order:
                    raise RuntimeError("Skip-to-order did not update OpenTTD's authoritative current vehicle order")
                restore_order_result, restore_order_error, _, _ = request_command(87, 0, ship.id, original_current_order)
                if restore_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected restoring the ship's original current order: {restore_order_result}/{restore_order_error}")
                ship_move_order_result, ship_move_order_error, _, _ = request_command(35, 1 << 16, ship.id, 0)
                if ship_move_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected moving a ship dock order: {ship_move_order_result}/{ship_move_order_error}")
                ship_delete_order_result, ship_delete_order_error, _, _ = request_command(36, 0, ship.id, 1)
                if ship_delete_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected deleting a ship order: {ship_delete_order_result}/{ship_delete_order_error}")
                request_fleet_snapshot()
                ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == ship.id), None)
                ship_orders = [order for order in state.vehicle_orders[:state.vehicle_order_count]
                               if order.vehicle_id == ship.id]
                if ship_detail is None or ship_detail.manual_order_count != 1 or len(ship_orders) != 1:
                    raise RuntimeError("Deleting the second ship order did not update authoritative order state")
                original_ship_orders = [(order.order_type, order.destination, order.flags, order.refit_cargo)
                                        for order in ship_orders]
                clone_copy_result, clone_copy_error, _, _ = request_command(60, 0, ship.id, 0)
                if clone_copy_result != 1:
                    raise RuntimeError(f"OpenTTD rejected copying a ship with orders: {clone_copy_result}/{clone_copy_error}")
                clone_share_result, clone_share_error, _, _ = request_command(60, 1, ship.id, 0)
                if clone_share_result != 1:
                    raise RuntimeError(f"OpenTTD rejected sharing ship orders: {clone_share_result}/{clone_share_error}")
                request_fleet_snapshot()
                ship_clones = [vehicle for vehicle in state.vehicles[:state.vehicle_count]
                               if vehicle.vehicle_type == 2 and vehicle.owner == state.local_company and vehicle.id != ship.id]
                if len(ship_clones) != 2:
                    raise RuntimeError(f"Native clone commands created {len(ship_clones)} ship clones, expected two")
                original_ship_id = ship.id
                clone_details = {detail.id: detail for detail in state.vehicle_details[:state.vehicle_detail_count]}
                clone_orders = {vehicle.id: sorted((order.order_type, order.destination, order.flags, order.refit_cargo)
                               for order in state.vehicle_orders[:state.vehicle_order_count] if order.vehicle_id == vehicle.id)
                               for vehicle in ship_clones}
                if any(vehicle.id not in clone_details or not (clone_details[vehicle.id].state_flags & 0x10)
                       for vehicle in ship_clones):
                    raise RuntimeError(
                        f"Cloned ships did not appear stopped inside their depot: "
                        f"{[(vehicle.id, None if vehicle.id not in clone_details else clone_details[vehicle.id].state_flags) for vehicle in ship_clones]}"
                    )
                shared_list_clones = [vehicle.id for vehicle in ship_clones if clone_details[vehicle.id].state_flags & 0x20]
                if len(shared_list_clones) != 1 or not (clone_details[ship.id].state_flags & 0x20):
                    raise RuntimeError(
                        f"OpenTTD CloneOrder(CO_SHARE) did not publish one shared list: source="
                        f"{(clone_details[ship.id].state_flags, clone_details[ship.id].manual_order_count)}, "
                        f"clones={[(vehicle.id, clone_details[vehicle.id].state_flags, clone_details[vehicle.id].manual_order_count) for vehicle in ship_clones]}"
                    )
                if any(clone_orders[vehicle.id] != sorted(original_ship_orders) for vehicle in ship_clones):
                    raise RuntimeError("Cloned ships did not preserve their source ship orders")
                shared_clone = None
                for candidate in ship_clones:
                    shared_insert_result, shared_insert_error, _, _ = request_command(
                        24, 1, candidate.id, dock_tile.entity_id)
                    if shared_insert_result != 1:
                        raise RuntimeError(f"OpenTTD rejected inserting a clone order: {shared_insert_result}/{shared_insert_error}")
                    request_fleet_snapshot()
                    candidate_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                             if detail.id == candidate.id), None)
                    source_ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                               if detail.id == ship.id), None)
                    if (candidate_detail is not None and source_ship_detail is not None and
                            candidate_detail.manual_order_count == 2 and source_ship_detail.manual_order_count == 2):
                        shared_clone = candidate
                        break
                    independent_delete_result, independent_delete_error, _, _ = request_command(
                        36, 0, candidate.id, 1)
                    if independent_delete_result != 1:
                        raise RuntimeError(f"OpenTTD rejected cleaning copied clone orders: {independent_delete_result}/{independent_delete_error}")
                    request_fleet_snapshot()
                if shared_clone is None:
                    final_details = {detail.id: detail.manual_order_count for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == ship.id or any(detail.id == vehicle.id for vehicle in ship_clones)}
                    raise RuntimeError(
                        "Editing either clone did not demonstrate shared orders on the shared-order clone: "
                        f"source={ship.id}, clones={[vehicle.id for vehicle in ship_clones]}, counts={final_details}"
                    )
                shared_delete_result, shared_delete_error, _, _ = request_command(36, 0, shared_clone.id, 1)
                if shared_delete_result != 1:
                    raise RuntimeError(f"OpenTTD rejected restoring shared ship orders: {shared_delete_result}/{shared_delete_error}")
                request_fleet_snapshot()
                clone_ids = [vehicle.id for vehicle in ship_clones]
                for clone_id in clone_ids:
                    clone_sell_result, clone_sell_error, _, _ = request_command(43, 0, clone_id, 0)
                    if clone_sell_result != 1:
                        raise RuntimeError(f"OpenTTD rejected selling a cloned ship: {clone_sell_result}/{clone_sell_error}")
                    wait_for_vehicle_absent(clone_id)
                request_fleet_snapshot()
                ship = next((vehicle for vehicle in state.vehicles[:state.vehicle_count] if vehicle.id == original_ship_id), None)
                if ship is None:
                    raise RuntimeError(
                        f"The original native ship disappeared while the two clones were sold: "
                        f"original={original_ship_id}, clone_ids={clone_ids}, "
                        f"current_ships={[vehicle.id for vehicle in state.vehicles[:state.vehicle_count] if vehicle.vehicle_type == 2 and vehicle.owner == state.local_company]}"
                    )
                ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == ship.id), None)
                if ship_detail is None:
                    raise RuntimeError("The original native ship lost its primary-vehicle detail after clone sale")
                ship_was_stopped = bool(ship_detail.state_flags & 0x01)
                ship_start_result, ship_start_error, _, _ = request_command(25, 0, ship.id, 0)
                if ship_start_result != 1:
                    native_error = bytes(state.command_error_text).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                    raise RuntimeError(
                        f"OpenTTD rejected starting native ship {ship.id}: {ship_start_result}/{ship_start_error}; "
                        f"native error={native_error!r}; vehicle owner={ship.owner}, type={ship.vehicle_type}, "
                        f"company={state.local_company}, valid={state.company_valid}"
                    )
                request_fleet_snapshot()
                ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == ship.id), None)
                if ship_detail is None or bool(ship_detail.state_flags & 0x01) == ship_was_stopped:
                    raise RuntimeError("Native ship start/stop command did not change authoritative stopped state")
                request_fleet_snapshot()
                ship_ids_before_second_purchase = {
                    vehicle.id for vehicle in state.vehicles[:state.vehicle_count]
                    if vehicle.vehicle_type == 2 and vehicle.owner == state.local_company
                }
                buy_second_ship_result, buy_second_ship_error, _, _ = request_command(
                    42, ship_engine.id, ship_depot_tile[0], ship_depot_tile[1]
                )
                if buy_second_ship_result != 1:
                    raise RuntimeError(f"OpenTTD rejected purchasing a second native ship: {buy_second_ship_result}/{buy_second_ship_error}")
                request_fleet_snapshot()
                second_ship = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                    if vehicle.vehicle_type == 2 and vehicle.owner == state.local_company and
                                    vehicle.id not in ship_ids_before_second_purchase), None)
                if second_ship is None:
                    raise RuntimeError(
                        "Second native ship purchase succeeded but no newly created local ship appeared in the fleet snapshot: "
                        f"before={sorted(ship_ids_before_second_purchase)}, "
                        f"after={[vehicle.id for vehicle in state.vehicles[:state.vehicle_count] if vehicle.vehicle_type == 2 and vehicle.owner == state.local_company]}"
                    )
                second_ship_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                           if detail.id == second_ship.id), None)
                if second_ship_detail is None or not (second_ship_detail.state_flags & 0x10):
                    raise RuntimeError(
                        f"Second purchased ship was not reported stopped in its depot: ship={second_ship.id}, "
                        f"detail={None if second_ship_detail is None else {'flags': second_ship_detail.state_flags, 'orders': second_ship_detail.order_count, 'manual': second_ship_detail.manual_order_count}}, "
                        f"vehicle={[(item.x, item.y, item.speed, item.direction) for item in state.vehicles[:state.vehicle_count] if item.id == second_ship.id]}"
                    )
                sell_ship_result, sell_ship_error, _, _ = request_command(43, 0, second_ship.id, 0)
                if sell_ship_result != 1:
                    raise RuntimeError(f"OpenTTD rejected selling its ship in the depot: {sell_ship_result}/{sell_ship_error}")
                wait_for_vehicle_absent(second_ship.id)
                buy_train_result, buy_train_error, _, _ = request_command(23, train_engine.id, depot_tile[0], depot_tile[1])
                if buy_train_result != 1:
                    raise RuntimeError(f"OpenTTD rejected purchasing its first available train engine: {buy_train_result}/{buy_train_error}")
                request_snapshot()
                depot_record = next((item for item in state.tiles[:state.tile_count]
                                     if (item.x, item.y) == depot_tile), None)
                if depot_record is None or (depot_record.feature_flags & 0x08) == 0 or depot_record.reserved != 3:
                    raise RuntimeError("Native depot tile snapshot omitted the depot marker or entrance direction")
                visible_vehicle_ids = {vehicle.id for vehicle in state.vehicles[:state.vehicle_count]}
                train = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                              if vehicle.id in visible_vehicle_ids and vehicle.owner == state.local_company and vehicle.role_flags & 0x01 and vehicle.vehicle_type == 0), None)
                if train is None:
                    raise RuntimeError("Native train purchase succeeded but no primary train appeared in the snapshot")
                if train.reserved != train_engine_class:
                    raise RuntimeError(f"Purchased train EngineClass {train.reserved} did not match its catalog entry {train_engine_class}")
                if not any(amount != 0 for year in state.finance_years[:state.finance_year_count]
                           for amount in year.category_amounts):
                    raise RuntimeError("Native finance snapshot did not include the construction/purchase ledger")
                first_train_id = train.id
                groups_before = {group.id for group in state.groups[:state.group_count]}
                create_group_result, create_group_error, _, _ = request_command(72, 0, 0, 0xFFFF)
                if create_group_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native train group creation: {create_group_result}/{create_group_error}")
                request_fleet_snapshot()
                created_group = next((group for group in state.groups[:state.group_count]
                                      if group.id not in groups_before and group.vehicle_type == 0), None)
                if created_group is None:
                    raise RuntimeError("Native create-group command did not publish a new train group")
                group_id = created_group.id
                rename_group_result, rename_group_error, _, _ = request_command(
                    73, 0, group_id, 0, filename="TTD3D Fleet Group")
                if rename_group_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native group rename: {rename_group_result}/{rename_group_error}")
                request_fleet_snapshot()
                created_group = next((group for group in state.groups[:state.group_count] if group.id == group_id), None)
                if created_group is None or bytes(created_group.name).split(b"\0", 1)[0] != b"TTD3D Fleet Group":
                    raise RuntimeError(f"Native group rename did not converge in the fleet snapshot: id={group_id}, name={None if created_group is None else bytes(created_group.name)!r}, groups={[(g.id, bytes(g.name).split(bytes([0]), 1)[0]) for g in state.groups[:state.group_count]]}")
                train_engines = [engine for engine in state.engines[:state.engine_count]
                                 if engine.vehicle_type == 0 and bool(engine.flags & 0x01) == bool(train_engine.flags & 0x01)]
                autoreplace_pair = None
                for old_engine in train_engines:
                    for new_engine in train_engines:
                        if old_engine.id == new_engine.id:
                            continue
                        replace_result, _, _, _ = request_command(
                            76, 0, group_id, old_engine.id, command_width=new_engine.id)
                        if replace_result == 1:
                            autoreplace_pair = (old_engine.id, new_engine.id)
                            break
                    if autoreplace_pair is not None:
                        break
                if autoreplace_pair is None:
                    raise RuntimeError("No compatible native train engine pair accepted an autoreplace rule")
                request_fleet_snapshot()
                old_engine_id, new_engine_id = autoreplace_pair
                rule = next((entry for entry in state.autoreplace_rules[:state.autoreplace_rule_count]
                             if entry.group_id == group_id and entry.from_engine == old_engine_id), None)
                if (rule is None or rule.to_engine != new_engine_id or rule.flags & 0x01 or
                        not bytes(rule.from_name).split(b"\0", 1)[0] or
                        not bytes(rule.to_name).split(b"\0", 1)[0]):
                    raise RuntimeError("Native autoreplace rule did not appear with its requested engines and policy")
                replace_old_result, replace_old_error, _, _ = request_command(
                    76, 1, group_id, old_engine_id, command_width=new_engine_id)
                if replace_old_result != 1:
                    raise RuntimeError(f"OpenTTD rejected setting replace-when-old policy: {replace_old_result}/{replace_old_error}")
                request_fleet_snapshot()
                rule = next((entry for entry in state.autoreplace_rules[:state.autoreplace_rule_count]
                             if entry.group_id == group_id and entry.from_engine == old_engine_id), None)
                if rule is None or not (rule.flags & 0x01):
                    raise RuntimeError("Native autoreplace old-age policy did not converge")
                remove_rule_result, remove_rule_error, _, _ = request_command(
                    76, 0, group_id, old_engine_id, command_width=0xFFFF)
                if remove_rule_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native autoreplace rule removal: {remove_rule_result}/{remove_rule_error}")
                request_fleet_snapshot()
                if any(entry.group_id == group_id and entry.from_engine == old_engine_id
                       for entry in state.autoreplace_rules[:state.autoreplace_rule_count]):
                    raise RuntimeError("Removed native autoreplace rule remained in the snapshot")
                for rule_scope in (0xFFFD, 0xFFFE):
                    scope_result, scope_error, _, _ = request_command(
                        76, 0, rule_scope, old_engine_id, command_width=new_engine_id)
                    if scope_result != 1:
                        raise RuntimeError(f"OpenTTD rejected native autoreplace scope {rule_scope:#x}: {scope_result}/{scope_error}")
                    request_fleet_snapshot()
                    if not any(entry.group_id == rule_scope and entry.from_engine == old_engine_id and
                               entry.to_engine == new_engine_id
                               for entry in state.autoreplace_rules[:state.autoreplace_rule_count]):
                        raise RuntimeError(f"Native autoreplace scope {rule_scope:#x} did not appear in the snapshot")
                    scope_remove_result, scope_remove_error, _, _ = request_command(
                        76, 0, rule_scope, old_engine_id, command_width=0xFFFF)
                    if scope_remove_result != 1:
                        raise RuntimeError(f"OpenTTD rejected removing autoreplace scope {rule_scope:#x}: {scope_remove_result}/{scope_remove_error}")
                request_fleet_snapshot()
                child_group_result, child_group_error, _, _ = request_command(72, 0, 0, group_id)
                if child_group_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native subgroup creation: {child_group_result}/{child_group_error}")
                request_fleet_snapshot()
                child_group = next((entry for entry in state.groups[:state.group_count]
                                    if entry.id != group_id and entry.parent_id == group_id), None)
                if child_group is None:
                    raise RuntimeError("Native subgroup creation did not publish the requested parent link")
                flag_result, flag_error, _, _ = request_command(77, 1, group_id, 0, command_width=1)
                if flag_result != 1:
                    raise RuntimeError(f"OpenTTD rejected recursive group replacement protection: {flag_result}/{flag_error}")
                request_fleet_snapshot()
                parent_after_flag = next((entry for entry in state.groups[:state.group_count] if entry.id == group_id), None)
                child_after_flag = next((entry for entry in state.groups[:state.group_count] if entry.id == child_group.id), None)
                if parent_after_flag is None or child_after_flag is None or not (parent_after_flag.flags & 0x01) or not (child_after_flag.flags & 0x01):
                    raise RuntimeError("Recursive native group protection did not propagate to its subgroup")
                reset_flag_result, reset_flag_error, _, _ = request_command(77, 0, group_id, 0, command_width=1)
                if reset_flag_result != 1:
                    raise RuntimeError(f"OpenTTD rejected resetting recursive group protection: {reset_flag_result}/{reset_flag_error}")
                request_fleet_snapshot()
                move_group_root_result, move_group_root_error, _, _ = request_command(
                    78, 0, child_group.id, 0xFFFF)
                if move_group_root_result != 1:
                    raise RuntimeError(f"OpenTTD rejected making subgroup a root group: {move_group_root_result}/{move_group_root_error}")
                request_fleet_snapshot()
                child_after_detach = next((entry for entry in state.groups[:state.group_count]
                                           if entry.id == child_group.id), None)
                if child_after_detach is None or child_after_detach.parent_id != 0xFFFF:
                    raise RuntimeError("Native reparent-to-root did not converge in the group snapshot")
                move_group_parent_result, move_group_parent_error, _, _ = request_command(
                    78, 0, child_group.id, group_id)
                if move_group_parent_result != 1:
                    raise RuntimeError(f"OpenTTD rejected restoring subgroup parent: {move_group_parent_result}/{move_group_parent_error}")
                request_fleet_snapshot()
                child_after_attach = next((entry for entry in state.groups[:state.group_count]
                                           if entry.id == child_group.id), None)
                if child_after_attach is None or child_after_attach.parent_id != group_id:
                    raise RuntimeError("Native group parent change did not converge in the group snapshot")
                assign_group_result, assign_group_error, _, _ = request_command(
                    75, 0, first_train_id, group_id)
                if assign_group_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native train group assignment: {assign_group_result}/{assign_group_error}")
                request_fleet_snapshot()
                grouped_train = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                      if vehicle.id == first_train_id), None)
                grouped_group = next((group for group in state.groups[:state.group_count] if group.id == group_id), None)
                if grouped_train is None or grouped_train.group_id != group_id or grouped_group is None or grouped_group.vehicle_count != 1:
                    raise RuntimeError("Native train group assignment did not converge in vehicle and group counts")
                ungroup_result, ungroup_error, _, _ = request_command(75, 0, first_train_id, 0xFFFE)
                if ungroup_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native train ungroup: {ungroup_result}/{ungroup_error}")
                request_fleet_snapshot()
                ungrouped_train = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                        if vehicle.id == first_train_id), None)
                if ungrouped_train is None or ungrouped_train.group_id != 0xFFFE:
                    raise RuntimeError("Native ungroup command did not restore OpenTTD's default group")
                delete_group_result, delete_group_error, _, _ = request_command(74, 0, group_id, 0)
                if delete_group_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native group deletion: {delete_group_result}/{delete_group_error}")
                request_fleet_snapshot()
                if any(group.id == group_id for group in state.groups[:state.group_count]):
                    raise RuntimeError("Deleted native vehicle group remained in the fleet snapshot")
                print("PASS: native group hierarchy/flags and group/all/default autoreplace set/update/remove plus assignment lifecycle converged")
                train_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == first_train_id), None)
                if train_detail is None or train_detail.order_count != 0:
                    raise RuntimeError("New native train did not publish its initial vehicle detail record")
                rename_result, rename_error, _, _ = request_command(38, 0, first_train_id, 0, filename="TTD3D smoke train")
                if rename_result != 1:
                    raise RuntimeError(f"OpenTTD rejected renaming its native train: {rename_result}/{rename_error}")
                request_snapshot()
                train_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == first_train_id), None)
                if train_detail is None or bytes(train_detail.name).split(b"\0", 1)[0] != b"TTD3D smoke train":
                    raise RuntimeError("Native train rename was not published in vehicle details")
                reset_name_result, reset_name_error, _, _ = request_command(38, 0, first_train_id, 0, filename="")
                if reset_name_result != 1:
                    raise RuntimeError(f"OpenTTD rejected resetting the native train name: {reset_name_result}/{reset_name_error}")
                request_snapshot()
                train_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == first_train_id), None)
                if train_detail is None or bytes(train_detail.name).split(b"\0", 1)[0]:
                    raise RuntimeError("Resetting a native train name did not restore OpenTTD's default name")
                request_fleet_snapshot()
                wagon_engine = next((item for item in state.engines[:state.engine_count]
                                     if item.vehicle_type == 0 and (item.flags & 0x01)), None)
                if wagon_engine is None:
                    catalog = [(item.id, item.flags, item.cargo_type, item.refit_mask,
                                bytes(item.name).split(b"\0", 1)[0].decode("utf-8", "replace"))
                               for item in state.engines[:state.engine_count] if item.vehicle_type == 0]
                    cargo_catalog = [(item.cargo_type, bytes(item.name).split(b"\0", 1)[0].decode("utf-8", "replace"))
                                     for item in state.cargos[:state.cargo_count]]
                    raise RuntimeError(f"Native engine catalog did not publish an alternate-refittable train wagon: {catalog}; cargo={cargo_catalog}")
                buy_wagon_result, buy_wagon_error, _, _ = request_command(23, wagon_engine.id, depot_tile[0], depot_tile[1])
                if buy_wagon_result != 1:
                    raise RuntimeError(f"OpenTTD rejected purchasing a train wagon: {buy_wagon_result}/{buy_wagon_error}")
                request_fleet_snapshot()
                free_wagon = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                   if vehicle.vehicle_type == 0 and vehicle.owner == state.local_company and (vehicle.role_flags & 0x08)), None)
                if free_wagon is None:
                    raise RuntimeError("Purchased wagon was not exposed as an attachable free wagon")
                first_wagon_id = free_wagon.id
                attach_result, attach_error, _, _ = request_command(33, 1, first_wagon_id, first_train_id)
                if attach_result != 1:
                    raise RuntimeError(f"OpenTTD rejected attaching a depot wagon to its train: {attach_result}/{attach_error}")
                request_fleet_snapshot()
                attached_wagon = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                       if vehicle.id == first_wagon_id), None)
                if attached_wagon is None or (attached_wagon.role_flags & 0x08) or attached_wagon.consist_head_id != first_train_id:
                    raise RuntimeError("Attached wagon did not publish its authoritative consist head")
                train_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == first_train_id), None)
                if train_detail is None or (train_detail.refit_mask & wagon_engine.refit_mask) != wagon_engine.refit_mask:
                    raise RuntimeError("Train detail did not aggregate the attached wagon's native refit mask")
                train_refit_cargo = next((cargo for cargo in state.cargos[:state.cargo_count]
                                          if cargo.cargo_type != attached_wagon.cargo_type and train_detail is not None and
                                          (train_detail.refit_mask & (1 << cargo.cargo_type))), None)
                train_refit_verified = False
                if train_refit_cargo is not None:
                    train_refit_result, train_refit_error, _, _ = request_command(
                        44, 0, first_train_id, train_refit_cargo.cargo_type
                    )
                    if train_refit_result != 1:
                        raise RuntimeError(f"OpenTTD rejected refitting the native train consist: {train_refit_result}/{train_refit_error}")
                    request_fleet_snapshot()
                    refitted_wagon = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                           if vehicle.id == first_wagon_id), None)
                    if refitted_wagon is None or refitted_wagon.cargo_type != train_refit_cargo.cargo_type:
                        raise RuntimeError("Native train refit did not update the attached wagon cargo in the fleet snapshot")
                    train_refit_verified = True
                buy_second_wagon_result, buy_second_wagon_error, _, _ = request_command(
                    23, wagon_engine.id, depot_tile[0], depot_tile[1]
                )
                if buy_second_wagon_result != 1:
                    raise RuntimeError(f"OpenTTD rejected purchasing a second train wagon: {buy_second_wagon_result}/{buy_second_wagon_error}")
                request_fleet_snapshot()
                second_free_wagon = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                          if vehicle.vehicle_type == 0 and vehicle.owner == state.local_company and (vehicle.role_flags & 0x08) and vehicle.id != first_wagon_id), None)
                if second_free_wagon is None:
                    raise RuntimeError("Second purchased wagon was not published as a free wagon")
                second_wagon_id = second_free_wagon.id
                attach_second_result, attach_second_error, _, _ = request_command(33, 0, second_wagon_id, first_train_id)
                if attach_second_result != 1:
                    raise RuntimeError(f"OpenTTD rejected attaching a second wagon: {attach_second_result}/{attach_second_error}")
                reorder_result, reorder_error, _, _ = request_command(33, 0, first_wagon_id, second_wagon_id)
                if reorder_result != 1:
                    raise RuntimeError(f"OpenTTD rejected reordering train wagons: {reorder_result}/{reorder_error}")
                request_fleet_snapshot()
                moved_second = next((vehicle for vehicle in state.vehicles[:state.vehicle_count] if vehicle.id == second_wagon_id), None)
                moved_first = next((vehicle for vehicle in state.vehicles[:state.vehicle_count] if vehicle.id == first_wagon_id), None)
                if moved_second is None or moved_first is None or moved_second.next_vehicle_id != first_wagon_id:
                    raise RuntimeError("Train consist snapshot did not reflect the requested wagon order")
                detach_result, detach_error, _, _ = request_command(33, 2, second_wagon_id, 0)
                if detach_result != 1:
                    raise RuntimeError(f"OpenTTD rejected detaching a wagon in the depot: {detach_result}/{detach_error}")
                request_fleet_snapshot()
                detached_wagon = next((vehicle for vehicle in state.vehicles[:state.vehicle_count] if vehicle.id == second_wagon_id), None)
                if detached_wagon is None or (detached_wagon.role_flags & 0x08) == 0:
                    raise RuntimeError("Detached wagon did not return to the free-wagon list")
                sell_wagon_result, sell_wagon_error, _, _ = request_command(34, 0, second_wagon_id, 0)
                if sell_wagon_result != 1:
                    raise RuntimeError(f"OpenTTD rejected selling the free wagon in its depot: {sell_wagon_result}/{sell_wagon_error}")
                request_fleet_snapshot()
                if any(vehicle.id == second_wagon_id for vehicle in state.vehicles[:state.vehicle_count]):
                    raise RuntimeError("Sold train wagon remained in the authoritative fleet snapshot")
                road_depot_result, road_depot_error, _, _ = request_command(28, 1, road_depot_tile[0], road_depot_tile[1])
                if road_depot_result != 1:
                    raise RuntimeError(f"OpenTTD rejected a clear flat road depot: {road_depot_result}/{road_depot_error}")
                request_fleet_snapshot()
                road_engine = next((item for item in state.engines[:state.engine_count]
                                    if item.vehicle_type == 1), None)
                if road_engine is None:
                    raise RuntimeError("Native engine catalog did not publish a buildable road vehicle")
                buy_road_result, buy_road_error, _, _ = request_command(29, road_engine.id, road_depot_tile[0], road_depot_tile[1])
                if buy_road_result != 1:
                    raise RuntimeError(f"OpenTTD rejected purchasing its first available road vehicle: {buy_road_result}/{buy_road_error}")
                request_snapshot()
                road_depot_record = next((item for item in state.tiles[:state.tile_count]
                                          if (item.x, item.y) == road_depot_tile), None)
                if road_depot_record is None or (road_depot_record.feature_flags & 0x10) == 0 or road_depot_record.reserved != 1:
                    raise RuntimeError("Native road depot snapshot omitted its marker or entrance direction")
                road_vehicle = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                     if vehicle.owner == state.local_company and vehicle.role_flags & 0x01 and vehicle.vehicle_type == 1), None)
                if road_vehicle is None:
                    raise RuntimeError("Native road vehicle purchase succeeded but no primary road vehicle appeared in the snapshot")
                first_road_vehicle_id = road_vehicle.id
                road_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == first_road_vehicle_id), None)
                if road_detail is None or road_detail.refit_mask != road_engine.refit_mask:
                    raise RuntimeError("Native road vehicle detail refit mask did not match its engine catalog mask")
                road_refit_cargo = next((cargo for cargo in state.cargos[:state.cargo_count]
                                         if cargo.cargo_type != road_vehicle.cargo_type and road_detail is not None and
                                         (road_detail.refit_mask & (1 << cargo.cargo_type))), None)
                road_refit_verified = False
                if road_refit_cargo is not None:
                    road_refit_result, road_refit_error, _, _ = request_command(
                        44, 0, first_road_vehicle_id, road_refit_cargo.cargo_type
                    )
                    if road_refit_result != 1:
                        raise RuntimeError(f"OpenTTD rejected refitting the native road vehicle: {road_refit_result}/{road_refit_error}")
                    request_fleet_snapshot()
                    refitted_road_vehicle = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                                  if vehicle.id == first_road_vehicle_id), None)
                    if refitted_road_vehicle is None or refitted_road_vehicle.cargo_type != road_refit_cargo.cargo_type:
                        raise RuntimeError("Native road refit did not change authoritative cargo type")
                    road_refit_verified = True
                request_snapshot(128, 128)
                off_region_vehicle_ids = {vehicle.id for vehicle in state.vehicles[:state.vehicle_count]}
                if first_train_id in off_region_vehicle_ids or first_road_vehicle_id in off_region_vehicle_ids:
                    offenders = [(vehicle.id, vehicle.vehicle_type, vehicle.x // 16, vehicle.y // 16)
                                 for vehicle in state.vehicles[:state.vehicle_count]
                                 if vehicle.id in (first_train_id, first_road_vehicle_id)]
                    raise RuntimeError(f"Vehicle region snapshot unexpectedly included vehicles outside its tile bounds: {offenders}")
                request_fleet_snapshot()
                fleet_vehicle_ids = {vehicle.id for vehicle in state.vehicles[:state.vehicle_count]}
                if first_train_id not in fleet_vehicle_ids or first_road_vehicle_id not in fleet_vehicle_ids:
                    raise RuntimeError("Map-wide fleet snapshot omitted vehicles outside the requested viewport region")
                request_snapshot()
                first_road_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                          if detail.id == first_road_vehicle_id), None)
                if first_road_detail is None or not (first_road_detail.state_flags & 0x10):
                    raise RuntimeError("Newly purchased native road vehicle was not reported inside its depot")
                sell_road_result, sell_road_error, _, _ = request_command(31, 0, first_road_vehicle_id, 0)
                if sell_road_result != 1:
                    raise RuntimeError(f"OpenTTD rejected selling a road vehicle inside its depot: {sell_road_result}/{sell_road_error}")
                wait_for_vehicle_absent(first_road_vehicle_id)
                rebuy_road_result, rebuy_road_error, _, _ = request_command(
                    29, 0xFFFFFFFF, road_depot_tile[0], road_depot_tile[1]
                )
                if rebuy_road_result != 1:
                    raise RuntimeError(f"OpenTTD rejected rebuying a road vehicle for lifecycle checks: {rebuy_road_result}/{rebuy_road_error}")
                request_snapshot()
                road_vehicle = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                     if vehicle.owner == state.local_company and vehicle.role_flags & 0x01 and vehicle.vehicle_type == 1), None)
                if road_vehicle is None:
                    raise RuntimeError("Native road vehicle could not be recreated after depot sale")
                road_rebuild_result, road_rebuild_error, _, _ = request_command(
                    4, 0, road_pair[0][0], road_pair[0][1], road_pair[1][0], road_pair[1][1]
                )
                if road_rebuild_result != 1:
                    raise RuntimeError(f"Could not build native road under a road stop: {road_rebuild_result}/{road_rebuild_error}")
                request_snapshot()
                road_vehicle_is_bus = bool(road_vehicle.role_flags & 0x04)
                road_stop_type = 0 if road_vehicle_is_bus else 1
                expected_road_station_type = 3 if road_vehicle_is_bus else 2
                road_stop_tile = road_pair[0]
                road_stop_result, road_stop_error, _, _ = request_command(
                    30, road_stop_type, road_stop_tile[0], road_stop_tile[1]
                )
                if road_stop_result != 1:
                    raise RuntimeError(f"OpenTTD rejected a compatible native road stop: {road_stop_result}/{road_stop_error}")
                request_snapshot()
                road_stop_record = next((item for item in state.tiles[:state.tile_count]
                                         if (item.x, item.y) == road_stop_tile), None)
                if road_stop_record is None or road_stop_record.tile_type != 5 or road_stop_record.station_type != expected_road_station_type:
                    raise RuntimeError("Native road stop snapshot omitted its bus/truck station marker")
                road_station_id = road_stop_record.entity_id
                insert_road_order_result, insert_road_order_error, _, _ = request_command(
                    24, 0, road_vehicle.id, road_station_id
                )
                if insert_road_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected road stop order for vehicle={road_vehicle.id} station={road_station_id}: {insert_road_order_result}/{insert_road_order_error}")
                request_snapshot()
                road_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == road_vehicle.id), None)
                road_orders = [order for order in state.vehicle_orders[:state.vehicle_order_count]
                               if order.vehicle_id == road_vehicle.id]
                if road_detail is None or road_detail.manual_order_count != 1 or len(road_orders) != 1 or road_orders[0].destination != road_station_id:
                    raise RuntimeError("Native road vehicle order snapshot did not reflect the inserted road stop order")
                clear_road_orders_result, clear_road_orders_error, _, _ = request_command(27, 0, road_vehicle.id, 0)
                if clear_road_orders_result != 1:
                    raise RuntimeError(f"OpenTTD rejected clearing native road vehicle orders: {clear_road_orders_result}/{clear_road_orders_error}")
                request_snapshot()
                road_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == road_vehicle.id), None)
                if road_detail is None or road_detail.manual_order_count != 0:
                    raise RuntimeError("Native road vehicle clear-orders did not clear its authoritative order list")
                road_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == road_vehicle.id), None)
                if road_detail is None:
                    raise RuntimeError("Native road vehicle did not publish its primary vehicle detail record")
                road_stopped = bool(road_detail.state_flags & 0x01)
                road_start_result, road_start_error, _, _ = request_command(25, 0, road_vehicle.id, 0)
                if road_start_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native road vehicle start/stop: {road_start_result}/{road_start_error}")
                request_snapshot()
                road_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                    if detail.id == road_vehicle.id), None)
                if road_detail is None or bool(road_detail.state_flags & 0x01) == road_stopped:
                    raise RuntimeError("Native road vehicle start/stop did not change the authoritative stopped state")
                road_stop_result, road_stop_error, _, _ = request_command(25, 0, road_vehicle.id, 0)
                if road_stop_result != 1:
                    raise RuntimeError(f"OpenTTD rejected restoring native road vehicle stopped state: {road_stop_result}/{road_stop_error}")
                for station_footprint in (station_pair, second_station_pair):
                    clear_station_result, clear_station_error, _, _ = request_command(
                        55, 0, station_footprint[0][0], station_footprint[0][1],
                        station_footprint[1][0], station_footprint[1][1]
                    )
                    if clear_station_result != 1:
                        raise RuntimeError(
                            f"Could not clear native station-test footprint {station_footprint}: "
                            f"{clear_station_result}/{clear_station_error}"
                        )
                station_again, station_again_error, _, _ = request_command(
                    10, 2, station_pair[0][0], station_pair[0][1], station_pair[1][0], station_pair[1][1]
                )
                if station_again != 1:
                    raise RuntimeError(f"Could not rebuild a native station for vehicle-order verification: {station_again}/{station_again_error}")
                request_snapshot()
                station_tiles = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                test_station = station_tiles[station_pair[0]].entity_id
                second_station_result, second_station_error, _, _ = request_command(
                    10, 3, second_station_pair[0][0], second_station_pair[0][1],
                    second_station_pair[1][0], second_station_pair[1][1]
                )
                if second_station_result != 1:
                    raise RuntimeError(f"OpenTTD rejected building a second native rail station: {second_station_result}/{second_station_error}")
                request_snapshot()
                second_station_tiles = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                second_test_station = second_station_tiles[second_station_pair[0]].entity_id
                if second_test_station == test_station:
                    raise RuntimeError("Second native rail station unexpectedly joined the first station")
                insert_order_result, insert_order_error, _, _ = request_command(24, 0, train.id, test_station)
                if insert_order_result != 1:
                    request_snapshot()
                    station_entity = next((entity for entity in state.entities[:state.entity_count]
                                           if entity.kind == 1 and entity.id == test_station), None)
                    station_tile = next((item for item in state.tiles[:state.tile_count]
                                         if (item.x, item.y) == station_pair[0]), None)
                    raise RuntimeError(
                        "OpenTTD rejected train-to-station order: "
                        f"result={insert_order_result}, error={insert_order_error}, "
                        f"extra={state.command_extra_error}, train={train.id}, "
                        f"station={test_station}, facilities={None if station_entity is None else station_entity.metric_a}, "
                        f"tile={None if station_tile is None else (station_tile.tile_type, station_tile.station_type, station_tile.entity_id)}"
                    )
                request_snapshot()
                train_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == train.id), None)
                train_orders = [order for order in state.vehicle_orders[:state.vehicle_order_count]
                                if order.vehicle_id == train.id]
                if train_detail is None or train_detail.order_count != 1 or train_detail.manual_order_count != 1:
                    raise RuntimeError("Native train did not publish its inserted station-order counts")
                if (len(train_orders) != 1 or train_orders[0].order_index != 0 or train_orders[0].order_type != 1 or
                        train_orders[0].destination != test_station):
                    raise RuntimeError("Native train order snapshot does not match the inserted station destination")
                insert_second_order_result, insert_second_order_error, _, _ = request_command(
                    24, 1, train.id, second_test_station
                )
                if insert_second_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected a second valid order for move testing: {insert_second_order_result}/{insert_second_order_error}")
                move_order_result, move_order_error, _, _ = request_command(35, 1 << 16, train.id, 0)
                if move_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected moving a vehicle order: {move_order_result}/{move_order_error}")
                request_snapshot()
                moved_orders = sorted((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == train.id), key=lambda order: order.order_index)
                if len(moved_orders) != 2 or [order.destination for order in moved_orders] != [second_test_station, test_station]:
                    raise RuntimeError("Native vehicle order move did not reorder authoritative destinations")
                delete_order_result, delete_order_error, _, _ = request_command(36, 0, train.id, 0)
                if delete_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected deleting one vehicle order: {delete_order_result}/{delete_order_error}")
                request_snapshot()
                remaining_manual_orders = [order for order in state.vehicle_orders[:state.vehicle_order_count]
                                           if order.vehicle_id == train.id]
                if len(remaining_manual_orders) != 1 or remaining_manual_orders[0].destination != test_station:
                    raise RuntimeError("Native vehicle order deletion removed or changed the wrong order")
                original_stopped = bool(train_detail.state_flags & 0x01)
                start_result, start_error, _, _ = request_command(25, 0, train.id, 0)
                if start_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native train start/stop: {start_result}/{start_error}")
                request_snapshot()
                train_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == train.id), None)
                if train_detail is None or bool(train_detail.state_flags & 0x01) == original_stopped:
                    raise RuntimeError("Native train start/stop did not change the authoritative stopped state")
                depot_order_result, depot_order_error, _, _ = request_command(37, 0, train.id, 0)
                if depot_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected its native train-to-depot command: {depot_order_result}/{depot_order_error}")
                request_snapshot()
                train_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == train.id), None)
                if train_detail is None or train_detail.current_order_type != 2 or not (train_detail.reserved & 0x08):
                    raise RuntimeError("Native train-to-depot command did not publish its halt-in-depot order state")
                service_order_result, service_order_error, _, _ = request_command(37, 1, train.id, 0)
                if service_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected its native send-for-service command: {service_order_result}/{service_order_error}")
                request_snapshot()
                train_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == train.id), None)
                if train_detail is None or train_detail.current_order_type != 2 or (train_detail.reserved & 0x08):
                    raise RuntimeError("Native send-for-service did not clear the depot halt action")
                stop_result, stop_error, _, _ = request_command(25, 0, train.id, 0)
                if stop_result != 1:
                    raise RuntimeError(f"OpenTTD rejected restoring native train stop state: {stop_result}/{stop_error}")
                initial_direction = train.direction
                reverse_result, reverse_error, _, _ = request_command(26, 0, train.id, 0)
                if reverse_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native train reversal: {reverse_result}/{reverse_error}")
                request_snapshot()
                reversed_train = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                       if vehicle.id == train.id), None)
                train_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == train.id), None)
                if reversed_train is None or train_detail is None or not (train_detail.state_flags & 0x10) or reversed_train.direction != initial_direction:
                    raise RuntimeError("OpenTTD depot reversal semantics or native in-depot status did not match the snapshot")
                clear_orders_result, clear_orders_error, _, _ = request_command(27, 0, train.id, 0)
                if clear_orders_result != 1:
                    raise RuntimeError(f"OpenTTD rejected clearing native train orders: {clear_orders_result}/{clear_orders_error}")
                request_snapshot()
                train_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                     if detail.id == train.id), None)
                remaining_orders = [order for order in state.vehicle_orders[:state.vehicle_order_count]
                                    if order.vehicle_id == train.id]
                if train_detail is None or train_detail.manual_order_count != 0 or remaining_orders:
                    raise RuntimeError("Native clear-orders action left station orders on the train")
            else:
                depot_result, depot_error, _, _ = request_command(22, 3, depot_tile[0], depot_tile[1])
                buy_train_result, buy_train_error, _, _ = request_command(23, 0xFFFFFFFF, depot_tile[0], depot_tile[1])
                insert_order_result, insert_order_error, _, _ = request_command(24, 0, 0, 0)
                start_stop_result, start_stop_error, _, _ = request_command(25, 0, 0, 0)
                if start_stop_result != 0 or start_stop_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local vehicle start/stop command")
                reverse_result, reverse_error, _, _ = request_command(26, 0, 0, 0)
                clear_orders_result, clear_orders_error, _, _ = request_command(27, 0, 0, 0)
                move_order_result, move_order_error, _, _ = request_command(35, 0, 0, 0)
                delete_order_result, delete_order_error, _, _ = request_command(36, 0, 0, 0)
                skip_order_result, skip_order_error, _, _ = request_command(87, 0, 0, 0)
                if skip_order_result != 0 or skip_order_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local vehicle skip-to-order command")
                conditional_order_result, conditional_order_error, _, _ = request_command(92, 0, 0, 0)
                if conditional_order_result != 0 or conditional_order_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local conditional-order insertion")
                nearest_depot_order_result, nearest_depot_order_error, _, _ = request_command(93, 0, 0, 0)
                if nearest_depot_order_result != 0 or nearest_depot_order_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local nearest-depot order insertion")
                depot_order_result, depot_order_error, _, _ = request_command(37, 0, 0, 0)
                if depot_order_result != 0 or depot_order_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted the local train-to-depot command")
                rename_result, rename_error, _, _ = request_command(38, 0, 0, 0, filename="not allowed")
                if rename_result != 0 or rename_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local vehicle rename")
                sell_ship_result, sell_ship_error, _, _ = request_command(43, 0, 0, 0)
                if sell_ship_result != 0 or sell_ship_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local ship sale command")
                clone_result, clone_error, _, _ = request_command(60, 0, 0, 0)
                if clone_result != 0 or clone_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local vehicle clone command")
                refit_result, refit_error, _, _ = request_command(44, 0, 0, 0)
                if refit_result != 0 or refit_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local vehicle refit command")
                road_depot_result, road_depot_error, _, _ = request_command(28, 1, road_depot_tile[0], road_depot_tile[1])
                buy_road_result, buy_road_error, _, _ = request_command(29, 0xFFFFFFFF, road_depot_tile[0], road_depot_tile[1])
                road_stop_result, road_stop_error, _, _ = request_command(30, 0, road_start[0], road_start[1])
                sell_road_result, sell_road_error, _, _ = request_command(31, 0, 0, 0)
                if any(result != 0 or error != NETWORK_COMMAND_NOT_SUPPORTED for result, error in (
                    (road_depot_result, road_depot_error), (buy_road_result, buy_road_error),
                    (road_stop_result, road_stop_error), (sell_road_result, sell_road_error)
                )):
                    raise RuntimeError("Dedicated mode did not reject road infrastructure and vehicle commands via native network authority")
                airport_result, airport_error, _, _ = request_command(47, 0, 0, 0)
                aircraft_result, aircraft_error, _, _ = request_command(48, 0xFFFFFFFF, 0, 0)
                if any(result != 0 or error != NETWORK_COMMAND_NOT_SUPPORTED for result, error in (
                    (airport_result, airport_error), (aircraft_result, aircraft_error)
                )):
                    raise RuntimeError("Dedicated mode accepted a local airport or aircraft command")
                sell_aircraft_result, sell_aircraft_error, _, _ = request_command(49, 0, 0, 0)
                if sell_aircraft_result != 0 or sell_aircraft_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local aircraft sale")
                modify_order_result, modify_order_error, _, _ = request_command(50, 3 | (2 << 8), 0, 0)
                if modify_order_result != 0 or modify_order_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local order modification")
                timetable_result, timetable_error, _, _ = request_command(51, 5 << 8, 0, 0)
                if timetable_result != 0 or timetable_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local timetable modification")
                bulk_timetable_result, bulk_timetable_error, _, _ = request_command(88, 5 << 8, 0, 0)
                if bulk_timetable_result != 0 or bulk_timetable_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local bulk timetable modification")
                autofill_result, autofill_error, _, _ = request_command(89, 1, 0, 0)
                if autofill_result != 0 or autofill_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local timetable autofill modification")
                on_time_result, on_time_error, _, _ = request_command(90, 5, 0, 1)
                if on_time_result != 0 or on_time_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local timetable on-time modification")
                timetable_start_result, timetable_start_error, _, _ = request_command(91, 5, 1950, 1 << 8)
                if timetable_start_result != 0 or timetable_start_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local timetable start-date modification")
                order_refit_result, order_refit_error, _, _ = request_command(52, 0, 0, 0)
                if order_refit_result != 0 or order_refit_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local vehicle order-refit command")
            blocked_build_result, blocked_build_error, blocked_build_cost, blocked_build_extra = request_command(
                2, 0, blocked_tile[0], blocked_tile[1]
            )  # BuildSingleRail on an occupied native house tile must fail
            native_blocked_error = bytes(state.command_error_text).split(b"\0", 1)[0].decode("utf-8", "replace")
            if args.mode == "singleplayer":
                if blocked_build_result != 0 or not native_blocked_error:
                    raise RuntimeError(
                        "OpenTTD's rejected rail command did not include localized error text: "
                        f"result={blocked_build_result}, error={blocked_build_error}, text={native_blocked_error!r}"
                    )
            if args.mode == "singleplayer":
                request_fleet_snapshot()
                if state.airport_count != len(airport_catalog):
                    raise RuntimeError(
                        f"Fleet snapshots dropped the native airport catalog: "
                        f"initial={len(airport_catalog)}, fleet={state.airport_count}"
                    )
                clear_result, clear_error, _, _ = request_command(55, 0, tree_to_clear.x, tree_to_clear.y)
                if clear_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native single-tile tree demolition: {clear_result}/{clear_error}")
                request_snapshot()
                cleared_native_tile = next((item for item in state.tiles[:state.tile_count]
                                            if (item.x, item.y) == (tree_to_clear.x, tree_to_clear.y)), None)
                if cleared_native_tile is None or cleared_native_tile.tile_type != 0:
                    raise RuntimeError("Native ClearArea command did not replace the selected tree tile with clear terrain")
                request_snapshot()
                land_candidate = next(
                    (item for item in state.tiles[:state.tile_count]
                     if item.tile_type == 0 and item.slope == 0 and item.owner == 16
                     and (item.x, item.y) != (tree_to_clear.x, tree_to_clear.y)),
                    None,
                )
                if land_candidate is None:
                    owner_counts = {}
                    for item in state.tiles[:state.tile_count]:
                        if item.tile_type == 0 and item.slope == 0:
                            owner_counts[item.owner] = owner_counts.get(item.owner, 0) + 1
                    raise RuntimeError(f"Native snapshot has no unowned flat clear tile for owned-land purchase; owners={owner_counts}, local={state.local_company}")
                land_cash_before = state.company_money
                land_result, land_error, land_cost, _ = request_command(
                    68, 0, land_candidate.x, land_candidate.y, land_candidate.x, land_candidate.y
                )
                if land_result != 1 or land_cost <= 0:
                    raise RuntimeError(
                        f"OpenTTD rejected native owned-land purchase: result={land_result}, "
                        f"error={land_error}, cost={land_cost}, tile={(land_candidate.x, land_candidate.y)}"
                    )
                request_snapshot()
                purchased_land = next((item for item in state.tiles[:state.tile_count]
                                       if (item.x, item.y) == (land_candidate.x, land_candidate.y)), None)
                if purchased_land is None or purchased_land.owner != state.local_company:
                    raise RuntimeError("OpenTTD owned-land purchase did not publish local-company tile ownership")
                if state.company_money >= land_cash_before:
                    raise RuntimeError("OpenTTD owned-land purchase did not debit company cash")
                print(
                    f"PASS: native owned-land purchase at {(land_candidate.x, land_candidate.y)}; "
                    f"cost={land_cost}; ownership and company cash verified."
                )
                quote_candidate = next(
                    (item for item in state.tiles[:state.tile_count]
                     if item.tile_type == 0 and item.slope == 0 and item.owner == 16
                     and (item.x, item.y) != (land_candidate.x, land_candidate.y)),
                    None,
                )
                if quote_candidate is None:
                    raise RuntimeError("Native snapshot has no second unowned flat tile for quote-only verification")
                quote_cash_before = state.company_money
                quote_result, quote_error, quote_cost, _ = request_command(
                    68, 2, quote_candidate.x, quote_candidate.y, quote_candidate.x, quote_candidate.y
                )
                if quote_result != 1 or quote_cost <= 0 or quote_error not in (0, 65535):
                    raise RuntimeError(
                        f"OpenTTD rejected owned-land quote: result={quote_result}, "
                        f"error={quote_error}, cost={quote_cost}"
                    )
                request_snapshot()
                quoted_land = next((item for item in state.tiles[:state.tile_count]
                                    if (item.x, item.y) == (quote_candidate.x, quote_candidate.y)), None)
                if (quoted_land is None or quoted_land.owner != 16 or
                        abs(state.company_money - quote_cash_before) > max(100, quote_cost // 20)):
                    raise RuntimeError("Owned-land quote changed ownership or company cash")
                print(f"PASS: native owned-land quote at {(quote_candidate.x, quote_candidate.y)}; cost={quote_cost}; no purchase side effects.")
                tree_candidate = next(
                    (item for item in state.tiles[:state.tile_count]
                     if item.tile_type == 0 and item.slope == 0 and item.owner == 16
                     and (item.x, item.y) not in {(land_candidate.x, land_candidate.y), (quote_candidate.x, quote_candidate.y)}),
                    None,
                )
                if tree_candidate is None:
                    raise RuntimeError("Native snapshot has no unowned flat tile for tree planting")
                tree_cash_before = state.company_money
                tree_quote_result, tree_quote_error, tree_quote_cost, _ = request_command(
                    69, 0x2FF, tree_candidate.x, tree_candidate.y, tree_candidate.x, tree_candidate.y
                )
                if tree_quote_result != 1 or tree_quote_cost <= 0 or tree_quote_error not in (0, 65535):
                    raise RuntimeError(
                        f"OpenTTD rejected random-tree quote: result={tree_quote_result}, "
                        f"error={tree_quote_error}, cost={tree_quote_cost}"
                    )
                request_snapshot()
                quoted_tree_tile = next((item for item in state.tiles[:state.tile_count]
                                         if (item.x, item.y) == (tree_candidate.x, tree_candidate.y)), None)
                if (abs(state.company_money - tree_cash_before) > max(100, tree_quote_cost // 20) or
                        quoted_tree_tile is None or quoted_tree_tile.tile_type != 0):
                    raise RuntimeError(
                        f"Tree planting quote changed company cash or terrain: cash {tree_cash_before}->{state.company_money}; "
                        f"tile={(tree_candidate.x, tree_candidate.y)} now={None if quoted_tree_tile is None else (quoted_tree_tile.tile_type, quoted_tree_tile.owner)}"
                    )
                if state.native_tree_type_count == 0:
                    raise RuntimeError("OpenTTD did not publish any buildable tree types for the current landscape")
                selected_tree_type = state.native_tree_type_base
                tree_result, tree_error, tree_cost, _ = request_command(
                    69, selected_tree_type, tree_candidate.x, tree_candidate.y, tree_candidate.x, tree_candidate.y
                )
                if tree_result != 1 or tree_cost <= 0:
                    raise RuntimeError(
                        f"OpenTTD rejected native random-tree planting: result={tree_result}, "
                        f"error={tree_error}, cost={tree_cost}"
                    )
                request_snapshot()
                planted_tree = next((item for item in state.tiles[:state.tile_count]
                                     if (item.x, item.y) == (tree_candidate.x, tree_candidate.y)), None)
                if (planted_tree is None or planted_tree.tile_type != 4 or planted_tree.entity_id != selected_tree_type or
                        state.company_money >= tree_cash_before):
                    raise RuntimeError(
                        f"OpenTTD tree planting did not publish selected species {selected_tree_type} and debit cash: "
                        f"tile={None if planted_tree is None else (planted_tree.tile_type, planted_tree.entity_id)}"
                    )
                print(
                    f"PASS: native random-tree planting at {(tree_candidate.x, tree_candidate.y)}; "
                    f"quote={tree_quote_cost}; selected type={selected_tree_type}; build={tree_cost}; terrain and cash verified."
                )
                tiles_by_xy = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                excluded_land_tiles = {(land_candidate.x, land_candidate.y), (quote_candidate.x, quote_candidate.y), (tree_candidate.x, tree_candidate.y)}
                canal_candidate = next(
                    (item for item in state.tiles[:state.tile_count]
                     if all((item.x + dx, item.y + dy) in tiles_by_xy and
                            tiles_by_xy[(item.x + dx, item.y + dy)].tile_type == 0 and
                            tiles_by_xy[(item.x + dx, item.y + dy)].slope == 0 and
                            tiles_by_xy[(item.x + dx, item.y + dy)].owner == 16 and
                            (item.x + dx, item.y + dy) not in excluded_land_tiles
                            for dx in range(3) for dy in range(3))),
                    None,
                )
                if canal_candidate is None:
                    raise RuntimeError("Native snapshot has no unowned flat three-tile diagonal for canal conformance")
                canal_tiles = [(canal_candidate.x + offset, canal_candidate.y + offset) for offset in range(3)]
                canal_rectangle = {(canal_candidate.x + dx, canal_candidate.y + dy)
                                   for dx in range(3) for dy in range(3)}
                off_diagonal_canal_tiles = canal_rectangle - set(canal_tiles)
                canal_cash_before = state.company_money
                canal_quote_result, canal_quote_error, canal_quote_cost, _ = request_command(
                    70, 3, canal_candidate.x, canal_candidate.y, canal_tiles[-1][0], canal_tiles[-1][1]
                )
                if canal_quote_result != 1 or canal_quote_cost <= 0 or canal_quote_error not in (0, 65535):
                    raise RuntimeError(f"OpenTTD rejected canal quote: result={canal_quote_result}, error={canal_quote_error}, cost={canal_quote_cost}")
                request_snapshot()
                quoted_canal_tiles = {(item.x, item.y): item for item in state.tiles[:state.tile_count] if (item.x, item.y) in canal_tiles}
                if (abs(state.company_money - canal_cash_before) > max(100, canal_quote_cost // 20) or len(quoted_canal_tiles) != len(canal_tiles) or
                        any(quoted_canal_tiles[position].tile_type != 0 for position in canal_tiles)):
                    raise RuntimeError("Canal quote changed company cash or terrain")
                canal_result, canal_error, canal_cost, _ = request_command(
                    70, 1, canal_candidate.x, canal_candidate.y, canal_tiles[-1][0], canal_tiles[-1][1]
                )
                if canal_result != 1 or canal_cost <= 0:
                    raise RuntimeError(f"OpenTTD rejected canal construction: result={canal_result}, error={canal_error}, cost={canal_cost}")
                request_snapshot()
                built_canal_tiles = {(item.x, item.y): item for item in state.tiles[:state.tile_count] if item.tile_type == 6}
                built_land_tiles = {(item.x, item.y) for item in state.tiles[:state.tile_count] if item.tile_type == 0}
                built_canal_tile = built_canal_tiles.get(canal_tiles[0])
                canal_cash_after_build = state.company_money
                if (any(position not in built_canal_tiles for position in canal_tiles) or
                        built_canal_tile is None or built_canal_tile.tile_type != 6 or
                        not off_diagonal_canal_tiles.issubset(built_land_tiles) or
                        canal_cash_after_build >= canal_cash_before or
                        abs((canal_cash_before - canal_cash_after_build) - canal_cost) > max(100, abs(canal_cost) // 20)):
                    raise RuntimeError(
                        f"OpenTTD canal construction did not publish water and debit company cash: "
                        f"tiles={[((position), (built_canal_tiles[position].tile_type, built_canal_tiles[position].owner) if position in built_canal_tiles else None) for position in canal_tiles]}, "
                        f"cash={canal_cash_before}->{state.company_money}, command={canal_result}/{canal_error}/{canal_cost}"
                    )
                remove_canal_cost = 0
                for position in canal_tiles:
                    remove_canal_result, remove_canal_error, tile_clear_cost, _ = request_command(
                        55, 0, *position, *position
                    )
                    if remove_canal_result != 1:
                        raise RuntimeError(f"OpenTTD could not remove conformance canal tile {position}: {remove_canal_result}/{remove_canal_error}")
                    remove_canal_cost += tile_clear_cost
                request_snapshot()
                restored_canal_tiles = {(item.x, item.y): item for item in state.tiles[:state.tile_count] if (item.x, item.y) in canal_tiles}
                cash_after_removal = state.company_money
                expected_canal_cash = canal_cash_after_build - remove_canal_cost
                if (len(restored_canal_tiles) != len(canal_tiles) or
                        any(restored_canal_tiles[position].tile_type == 6 for position in canal_tiles) or
                        abs(cash_after_removal - expected_canal_cash) > max(100, abs(remove_canal_cost) // 20)):
                    raise RuntimeError(
                        f"OpenTTD failed to restore conformance canal tiles/cash: "
                        f"tiles={[(position, restored_canal_tiles[position].tile_type) for position in canal_tiles if position in restored_canal_tiles]}, "
                        f"cash={cash_after_removal}, expected={expected_canal_cash}, clear cost={remove_canal_cost}"
                    )
                print(f"PASS: native diagonal canal quote={canal_quote_cost}, build={canal_cost}, clear={remove_canal_cost}; three-tile placement/removal and cash convergence verified at {canal_tiles}.")
                verify_native_lock()
                request_snapshot()
                current_clear_tiles = {(item.x, item.y) for item in state.tiles[:state.tile_count]
                                       if item.tile_type == 0 and item.slope == 0}
                current_hq_anchor = next(
                    ((x, y) for x, y in current_clear_tiles
                     if all((x + dx, y + dy) in current_clear_tiles for dy in range(2) for dx in range(2))),
                    None,
                )
                if current_hq_anchor is None:
                    raise RuntimeError("Current native snapshot has no clear 2x2 HQ construction site")
                hq_rectangle = tuple((current_hq_anchor[0] + dx, current_hq_anchor[1] + dy)
                                     for dy in range(2) for dx in range(2))
                hq_result, hq_error, hq_cost, _ = request_command(54, 0, *current_hq_anchor)
                if hq_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native company HQ construction: {hq_result}/{hq_error} cost={hq_cost}")
                request_snapshot()
                hq_tiles = [item for item in state.tiles[:state.tile_count] if item.tile_type == 10 and item.raw_type == 4]
                expected_hq_anchor = current_hq_anchor[1] * state.map_width + current_hq_anchor[0]
                if len(hq_tiles) != 4 or any(item.owner != state.local_company or item.parent_id != expected_hq_anchor for item in hq_tiles):
                    raise RuntimeError(f"Native HQ command did not publish four correctly owned/anchored object tiles: {[(item.x, item.y, item.owner, item.parent_id) for item in hq_tiles]}")
                request_fleet_snapshot()
                aircraft_engine = next((item for item in state.engines[:state.engine_count]
                                        if item.vehicle_type == 3), None)
                if aircraft_engine is None:
                    raise RuntimeError(f"Native engine catalog did not publish a buildable aircraft; types={[item.vehicle_type for item in state.engines[:state.engine_count]]}")
                airport_candidates = [
                    (x, y)
                    for x in range(2, max(2, state.map_width - 4))
                    for y in range(2, max(2, state.map_height - 3))
                    if all((x + dx, y + dy) in clear_tiles and (x + dx, y + dy) not in used_tiles
                           for dx in range(4) for dy in range(3))
                ]
                airport_candidates.sort(key=lambda point: abs(point[0] - state.map_width // 2) + abs(point[1] - state.map_height // 2))
                airport_site = None
                for candidate in airport_candidates[:64]:
                    invalid_layout_result, invalid_layout_error, _, _ = request_command(
                        47, 0xFF00, candidate[0], candidate[1]
                    )
                    if invalid_layout_result != 0:
                        raise RuntimeError(
                            f"OpenTTD accepted out-of-range airport layout 255: "
                            f"result={invalid_layout_result}, error={invalid_layout_error}"
                        )
                    airport_result, airport_error, _, _ = request_command(47, 0, candidate[0], candidate[1])
                    if airport_result == 1:
                        airport_site = candidate
                        break
                if airport_site is None:
                    raise RuntimeError(f"OpenTTD rejected all candidate small-airport sites: {airport_candidates[:8]}")
                request_snapshot(airport_site[0], airport_site[1])
                airport_tile_records = [item for item in state.tiles[:state.tile_count]
                                        if item.tile_type == 5 and item.station_type == 1]
                request_fleet_snapshot()
                for _ in range(16):
                    borrow_result, borrow_error, _, _ = request_command(20, 0, 0, 0)
                    if borrow_result != 1:
                        break
                    request_fleet_snapshot()
                    if state.company_money >= 300_000:
                        break
                buy_aircraft_result = 0
                buy_aircraft_error = 0xFFFF
                buy_aircraft_cost = 0
                for airport_tile in airport_tile_records:
                    for aircraft_candidate in (item for item in state.engines[:state.engine_count]
                                               if item.vehicle_type == 3):
                        buy_aircraft_result, buy_aircraft_error, buy_aircraft_cost, _ = request_command(
                            48, aircraft_candidate.id, airport_tile.x, airport_tile.y
                        )
                        if buy_aircraft_result == 1:
                            aircraft_engine = aircraft_candidate
                            airport_site = (airport_tile.x, airport_tile.y)
                            break
                    if buy_aircraft_result == 1:
                        break
                if buy_aircraft_result != 1:
                    raise RuntimeError(f"OpenTTD rejected aircraft purchase at a native airport: {buy_aircraft_result}/{buy_aircraft_error} cost={buy_aircraft_cost} money={state.company_money}; site={airport_site}; airport_tiles={[(item.x, item.y, item.entity_id, item.owner, item.raw_type) for item in airport_tile_records[:8]]}; engines={[ (item.id, bytes(item.name).split(bytes([0]),1)[0].decode('utf-8','replace')) for item in state.engines[:state.engine_count] if item.vehicle_type == 3]}")
                request_fleet_snapshot()
                aircraft = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                 if vehicle.vehicle_type == 3 and vehicle.owner == state.local_company), None)
                if aircraft is None or aircraft.engine_id != aircraft_engine.id:
                    raise RuntimeError("Native aircraft purchase succeeded but the aircraft was absent from OpenTTD's fleet snapshot")
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft.id), None)
                aircraft_start_result, aircraft_start_error, _, _ = request_command(25, 0, aircraft.id, 0)
                if aircraft_start_result != 1:
                    raise RuntimeError(f"OpenTTD rejected starting the aircraft from its hangar: {aircraft_start_result}/{aircraft_start_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft.id), None)
                if aircraft_detail is None or aircraft_detail.state_flags & 0x01:
                    raise RuntimeError("Starting the aircraft did not clear OpenTTD's native stopped state")
                aircraft_stop_result, aircraft_stop_error, _, _ = request_command(25, 0, aircraft.id, 0)
                if aircraft_stop_result != 1:
                    raise RuntimeError(f"OpenTTD rejected stopping the aircraft from its hangar: {aircraft_stop_result}/{aircraft_stop_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft.id), None)
                if aircraft_detail is None or not (aircraft_detail.state_flags & 0x01):
                    raise RuntimeError("Stopping the aircraft did not restore OpenTTD's native stopped state")
                aircraft_rename_result, aircraft_rename_error, _, _ = request_command(
                    38, 0, aircraft.id, 0, filename="TTD3D Air Test")
                if aircraft_rename_result != 1:
                    raise RuntimeError(f"OpenTTD rejected renaming the aircraft: {aircraft_rename_result}/{aircraft_rename_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft.id), None)
                if aircraft_detail is None or bytes(aircraft_detail.name).split(bytes([0]), 1)[0].decode("utf-8") != "TTD3D Air Test":
                    raise RuntimeError("Aircraft rename succeeded but its authoritative native name did not update")
                aircraft_reset_name_result, aircraft_reset_name_error, _, _ = request_command(
                    38, 0, aircraft.id, 0, filename="")
                if aircraft_reset_name_result != 1:
                    raise RuntimeError(f"OpenTTD rejected resetting the aircraft name: {aircraft_reset_name_result}/{aircraft_reset_name_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft.id), None)
                if aircraft_detail is None or bytes(aircraft_detail.name).split(bytes([0]), 1)[0]:
                    raise RuntimeError("Resetting the aircraft name did not restore the default native name")
                aircraft_refit_cargo = next((cargo for cargo in state.cargos[:state.cargo_count]
                                              if cargo.cargo_type != aircraft.cargo_type and
                                              aircraft_detail is not None and
                                              (aircraft_detail.refit_mask & (1 << cargo.cargo_type))), None)
                if aircraft_detail is None or aircraft_detail.refit_mask != aircraft_engine.refit_mask:
                    raise RuntimeError("Aircraft detail refit mask did not match its OpenTTD engine catalog mask")
                aircraft_refit_options = request_refit_options(aircraft.id)
                if aircraft_refit_cargo is not None:
                    aircraft_refit_option = next((option for option in aircraft_refit_options
                                                  if option.cargo_type == aircraft_refit_cargo.cargo_type), None)
                    if aircraft_refit_option is None:
                        raise RuntimeError("OpenTTD aircraft refit query omitted a cargo accepted by its native mask")
                    aircraft_refit_result, aircraft_refit_error, _, _ = request_command(
                        44, aircraft_refit_option.subtype, aircraft.id, aircraft_refit_option.cargo_type)
                    if aircraft_refit_result != 1:
                        raise RuntimeError(f"OpenTTD rejected the aircraft refit in its hangar: {aircraft_refit_result}/{aircraft_refit_error}")
                    request_fleet_snapshot()
                    aircraft = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                     if vehicle.id == aircraft.id), None)
                    if aircraft is None or aircraft.cargo_type != aircraft_refit_cargo.cargo_type:
                        raise RuntimeError("Aircraft refit command succeeded but authoritative cargo type did not update")
                    aircraft_refit_verified = aircraft.cargo_type
                else:
                    aircraft_refit_verified = "no alternate vanilla cargo"
                airport_station_id = next(item.entity_id for item in airport_tile_records
                                          if item.tile_type == 5 and item.station_type == 1)
                aircraft_order_result, aircraft_order_error, _, _ = request_command(
                    24, 0, aircraft.id, airport_station_id)
                if aircraft_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected an aircraft order to its airport: {aircraft_order_result}/{aircraft_order_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft.id), None)
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft.id and order.destination == airport_station_id), None)
                if aircraft_detail is None or aircraft_detail.manual_order_count != 1 or aircraft_order is None:
                    raise RuntimeError("Aircraft airport order command succeeded but its authoritative order was not published")
                aircraft_load_result, aircraft_load_error, _, _ = request_command(
                    50, 3 | (2 << 8), aircraft.id, 0)
                aircraft_unload_result, aircraft_unload_error, _, _ = request_command(
                    50, 2 | (1 << 8), aircraft.id, 0)
                if aircraft_load_result != 1 or aircraft_unload_result != 1:
                    raise RuntimeError(f"OpenTTD rejected aircraft load/unload order settings: {aircraft_load_result}/{aircraft_load_error}, {aircraft_unload_result}/{aircraft_unload_error}")
                request_fleet_snapshot()
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft.id and order.order_index == 0), None)
                if aircraft_order is None or aircraft_order.load_type != 2 or aircraft_order.unload_type != 1:
                    raise RuntimeError("Aircraft load/unload settings did not match their authoritative OpenTTD order state")
                order_refit_cargo = aircraft_refit_option.cargo_type if aircraft_refit_cargo is not None else aircraft.cargo_type
                invalid_order_refit_result, _, _, _ = request_command(52, 0xFC, aircraft.id, 0)
                if invalid_order_refit_result != 0:
                    raise RuntimeError("Bridge accepted an invalid aircraft order-refit cargo instead of preserving OpenTTD validation")
                aircraft_order_refit_result, aircraft_order_refit_error, _, _ = request_command(
                    52, order_refit_cargo, aircraft.id, 0)
                if aircraft_order_refit_result != 1:
                    raise RuntimeError(f"OpenTTD rejected aircraft station-order refit cargo: {aircraft_order_refit_result}/{aircraft_order_refit_error}")
                request_fleet_snapshot()
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft.id and order.order_index == 0), None)
                if aircraft_order is None or aircraft_order.refit_cargo != order_refit_cargo or not (aircraft_order.flags & 0x04):
                    raise RuntimeError("Aircraft order cargo refit was not reflected in OpenTTD's native order record")
                aircraft_auto_refit_result, aircraft_auto_refit_error, _, _ = request_command(
                    52, 0xFD, aircraft.id, 0)
                if aircraft_auto_refit_result != 1:
                    raise RuntimeError(f"OpenTTD rejected aircraft automatic station refit: {aircraft_auto_refit_result}/{aircraft_auto_refit_error}")
                request_fleet_snapshot()
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft.id and order.order_index == 0), None)
                if aircraft_order is None or aircraft_order.refit_cargo != 0xFD or not (aircraft_order.flags & 0x08):
                    raise RuntimeError("Aircraft automatic-refit order did not match OpenTTD's authoritative order record")
                aircraft_no_refit_result, aircraft_no_refit_error, _, _ = request_command(
                    52, 0xFE, aircraft.id, 0)
                if aircraft_no_refit_result != 1:
                    raise RuntimeError(f"OpenTTD rejected clearing aircraft order refit: {aircraft_no_refit_result}/{aircraft_no_refit_error}")
                request_fleet_snapshot()
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft.id and order.order_index == 0), None)
                if aircraft_order is None or aircraft_order.refit_cargo != 0xFE or aircraft_order.flags & 0x0C:
                    raise RuntimeError("Cleared aircraft order refit was not reflected in OpenTTD's native order record")
                aircraft_order_refit_commands = (aircraft_order_refit_result, aircraft_auto_refit_result, aircraft_no_refit_result)
                aircraft_wait_result, aircraft_wait_error, _, _ = request_command(
                    51, 5 << 8, aircraft.id, 0)
                aircraft_travel_result, aircraft_travel_error, _, _ = request_command(
                    51, 1 | (7 << 8), aircraft.id, 0)
                if aircraft_wait_result != 1 or aircraft_travel_result != 1:
                    raise RuntimeError(f"OpenTTD rejected aircraft timetable edits: {aircraft_wait_result}/{aircraft_wait_error}, {aircraft_travel_result}/{aircraft_travel_error}")
                request_fleet_snapshot()
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft.id and order.order_index == 0), None)
                timetable_mode_used = state.native_timetable_mode
                ticks_per_unit = 74 if timetable_mode_used == 0 else 37 if timetable_mode_used == 1 else 1
                print(f"Timetable verification mode={timetable_mode_used}; stored wait/travel={aircraft_order.wait_time if aircraft_order else -1}/{aircraft_order.travel_time if aircraft_order else -1}; scale={ticks_per_unit}")
                if (aircraft_order is None or aircraft_order.wait_time != 5 * ticks_per_unit or
                        aircraft_order.travel_time != 7 * ticks_per_unit or (aircraft_order.flags & 0x03) != 0x03):
                    raise RuntimeError("Aircraft timetable edits did not match OpenTTD's authoritative native units and flags")
                aircraft_second_order_result, aircraft_second_order_error, _, _ = request_command(
                    24, 1, aircraft.id, airport_station_id)
                if aircraft_second_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected a second aircraft airport order: {aircraft_second_order_result}/{aircraft_second_order_error}")
                bulk_wait_result, bulk_wait_error, _, _ = request_command(
                    88, 4 << 8, aircraft.id, 0)
                bulk_travel_result, bulk_travel_error, _, _ = request_command(
                    88, 1 | (6 << 8), aircraft.id, 0)
                if bulk_wait_result != 1 or bulk_travel_result != 1:
                    raise RuntimeError(f"OpenTTD rejected bulk aircraft timetable edits: {bulk_wait_result}/{bulk_wait_error}, {bulk_travel_result}/{bulk_travel_error}")
                request_fleet_snapshot()
                aircraft_bulk_orders = [order for order in state.vehicle_orders[:state.vehicle_order_count]
                                         if order.vehicle_id == aircraft.id and order.order_index < 2]
                aircraft_bulk_orders.sort(key=lambda order: order.order_index)
                if (len(aircraft_bulk_orders) != 2 or
                        any(order.wait_time != 4 * ticks_per_unit or order.travel_time != 6 * ticks_per_unit or
                            (order.flags & 0x03) != 0x03 for order in aircraft_bulk_orders)):
                    raise RuntimeError("Bulk timetable values did not converge to both native aircraft order records")
                autofill_result, autofill_error, _, _ = request_command(89, 3, aircraft.id, 0)
                if autofill_result != 1:
                    raise RuntimeError(f"OpenTTD rejected enabling wait-preserving timetable autofill: {autofill_result}/{autofill_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                         if detail.id == aircraft.id), None)
                if aircraft_detail is None or (aircraft_detail.state_flags & 0x40) == 0 or (aircraft_detail.state_flags & 0x80) != 0:
                    raise RuntimeError("Native timetable autofill state did not appear in the fleet snapshot")
                stop_autofill_result, stop_autofill_error, _, _ = request_command(89, 0, aircraft.id, 0)
                if stop_autofill_result != 1:
                    raise RuntimeError(f"OpenTTD rejected stopping timetable autofill: {stop_autofill_result}/{stop_autofill_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                         if detail.id == aircraft.id), None)
                if aircraft_detail is None or (aircraft_detail.state_flags & 0x40) != 0:
                    raise RuntimeError("Stopped timetable autofill remained set in the native fleet snapshot")
                aircraft_autofill_results = (autofill_result, stop_autofill_result)
                timetable_start_result, timetable_start_error, _, _ = request_command(
                    91, 1 | (1 << 8) | (1 << 16), aircraft.id, 1950)
                if timetable_start_result != 1:
                    raise RuntimeError(f"OpenTTD rejected the native shared timetable start date: {timetable_start_result}/{timetable_start_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                         if detail.id == aircraft.id), None)
                if (aircraft_detail is None or aircraft_detail.timetable_start_year != 1950 or
                        aircraft_detail.timetable_start_month != 1 or aircraft_detail.timetable_start_day != 1 or
                        (aircraft_detail.state_flags & 0x80) != 0):
                    raise RuntimeError("Native timetable start date did not converge to February 1, 1950 or incorrectly started the timetable")
                print("PASS: native timetable start date set and read back as 1950-02-01 with shared-order scope")
                on_time_result, on_time_error, _, _ = request_command(90, 1, aircraft.id, 0)
                if on_time_result != 1:
                    raise RuntimeError(f"OpenTTD rejected the shared-vehicle on-time request: {on_time_result}/{on_time_error}")
                print("PASS: OpenTTD accepted SetVehicleOnTime with shared-order scope after native timetable setup")
                aircraft_move_result, aircraft_move_error, _, _ = request_command(
                    35, 1 << 16, aircraft.id, 0)
                if aircraft_move_result != 1:
                    raise RuntimeError(f"OpenTTD rejected moving an aircraft order: {aircraft_move_result}/{aircraft_move_error}")
                aircraft_delete_result, aircraft_delete_error, _, _ = request_command(
                    36, 0, aircraft.id, 1)
                if aircraft_delete_result != 1:
                    raise RuntimeError(f"OpenTTD rejected deleting an aircraft order: {aircraft_delete_result}/{aircraft_delete_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft.id), None)
                if aircraft_detail is None or aircraft_detail.manual_order_count != 1:
                    raise RuntimeError("Aircraft order deletion did not update its authoritative manual-order count")
                aircraft_clear_result, aircraft_clear_error, _, _ = request_command(
                    27, 0, aircraft.id, 0)
                if aircraft_clear_result != 1:
                    raise RuntimeError(f"OpenTTD rejected clearing aircraft orders: {aircraft_clear_result}/{aircraft_clear_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft.id), None)
                if aircraft_detail is None or aircraft_detail.manual_order_count != 0:
                    raise RuntimeError("Clearing aircraft orders did not update its authoritative manual-order count")
                sell_aircraft_result, sell_aircraft_error, _, _ = request_command(49, 0, aircraft.id, 0)
                if sell_aircraft_result != 1:
                    raise RuntimeError(f"OpenTTD rejected selling its newly purchased aircraft in the hangar: {sell_aircraft_result}/{sell_aircraft_error}")
                wait_for_vehicle_absent(aircraft.id)
                request_snapshot(airport_site[0], airport_site[1])
                if not any(item.tile_type == 5 and item.station_type == 1
                           for item in state.tiles[:state.tile_count]):
                    raise RuntimeError("Small airport construction succeeded but its native airport tiles were not published")

                if blocked_build_result != 0 or blocked_build_error in (0xFFFF, NETWORK_COMMAND_NOT_SUPPORTED):
                    raise RuntimeError(
                        f"Native invalid rail placement did not return an OpenTTD failure: "
                        f"{blocked_build_result}/{blocked_build_error}"
                    )
                request_snapshot()
                tile_after_rejected_build = next(
                    (state.tiles[index] for index in range(state.tile_count)
                     if (state.tiles[index].x, state.tiles[index].y) == blocked_tile),
                    None,
                )
                if tile_after_rejected_build is None or tile_after_rejected_build.tile_type != 3:
                    raise RuntimeError("Rejected rail construction changed the native house tile")
                terraform_result = 0
                terraform_error = 0
                initial_corners = None
                for candidate_tile in terraform_tiles[:128]:
                    before_tile = next(item for item in state.tiles[:state.tile_count]
                                       if (item.x, item.y) == candidate_tile)
                    candidate_corners = (before_tile.corner_north_height, before_tile.corner_east_height,
                                         before_tile.corner_south_height, before_tile.corner_west_height)
                    terraform_result, terraform_error, _, _ = request_command(19, 0x108, candidate_tile[0], candidate_tile[1])
                    if terraform_result == 1:
                        terraform_tile = candidate_tile
                        initial_corners = candidate_corners
                        break
                if terraform_result != 1 or initial_corners is None:
                    raise RuntimeError(f"No clear tile accepted native north-corner raise (last result/error {terraform_result}/{terraform_error})")
                request_snapshot()
                raised_tile = next(item for item in state.tiles[:state.tile_count] if (item.x, item.y) == terraform_tile)
                if raised_tile.corner_north_height <= initial_corners[0]:
                    raise RuntimeError("OpenTTD terraform command succeeded but did not raise the selected corner")
                terraform_lower, terraform_lower_error, _, _ = request_command(19, 0x008, terraform_tile[0], terraform_tile[1])
                if terraform_lower != 1:
                    raise RuntimeError(f"Native north-corner lower failed: {terraform_lower}/{terraform_lower_error}")
                request_snapshot()
                restored_tile = next(item for item in state.tiles[:state.tile_count] if (item.x, item.y) == terraform_tile)
                restored_corners = (restored_tile.corner_north_height, restored_tile.corner_east_height,
                                    restored_tile.corner_south_height, restored_tile.corner_west_height)
                if restored_corners != initial_corners:
                    raise RuntimeError(f"Native raise/lower round trip did not restore terrain: {initial_corners} -> {restored_corners}")
                level_start, level_end = level_land_pair
                level_result, level_error, _, _ = request_command(53, 0, *level_start, *level_end)
                if level_result != 1:
                    raise RuntimeError(f"Native LevelLand rejected the selected clear area {level_land_pair}: {level_result}/{level_error}")
                request_snapshot()
                levelled_tiles = [next(item for item in state.tiles[:state.tile_count] if (item.x, item.y) == point)
                                  for point in level_land_pair]
                levelled_corners = [tuple((item.corner_north_height, item.corner_east_height,
                                           item.corner_south_height, item.corner_west_height)) for item in levelled_tiles]
                if levelled_tiles[0].corner_north_height != levelled_tiles[1].corner_north_height:
                    raise RuntimeError(f"OpenTTD LevelLand did not align both selected tile heights: {levelled_corners}")
                initial_cash, initial_loan = state.company_money, state.company_loan
                borrow_result, borrow_error, _, _ = request_command(20, 0, 0, 0)  # IncreaseLoan, one native interval
                if borrow_result != 1:
                    raise RuntimeError(f"Native loan increase failed: {borrow_result}/{borrow_error}")
                request_snapshot()
                if state.company_loan <= initial_loan or state.company_money <= initial_cash:
                    raise RuntimeError("Native loan increase did not update OpenTTD cash and loan")
                repay_result, repay_error, _, _ = request_command(21, 0, 0, 0)  # DecreaseLoan, one native interval
                if repay_result != 1:
                    raise RuntimeError(f"Native loan repayment failed: {repay_result}/{repay_error}")
                request_snapshot()
                if state.company_loan != initial_loan or abs(state.company_money - initial_cash) > 100:
                    raise RuntimeError(
                        "Native loan interval borrow/repay did not restore debt or keep cash drift within $100: "
                        f"initial={(initial_loan, initial_cash)}, final={(state.company_loan, state.company_money)}"
                    )

            save_result, save_error, _, _ = request_command(14, 0, 0, 0)  # QuickSave
            if args.mode == "singleplayer":
                if save_result != 1:
                    raise RuntimeError(f"OpenTTD quick save failed with result/error {save_result}/{save_error}")
                saves = request_savegame_list()
                if not any(file_entry_matches(name, "ttd3d_quick.sav") for name in saves):
                    raise RuntimeError(f"Native savegame list omitted quick save: {saves}")
                scenario_files = request_savegame_list(1)
                heightmap_files = request_savegame_list(2)
                if any(not name.lower().endswith((".scn", ".sv0", ".ss0")) for name in scenario_files):
                    raise RuntimeError(f"Native scenario catalog returned a non-scenario file: {scenario_files}")
                if any(not name.lower().endswith((".png", ".bmp")) for name in heightmap_files):
                    raise RuntimeError(f"Native heightmap catalog returned a non-heightmap file: {heightmap_files}")
                named_save_result, named_save_error, _, _ = request_command(17, 0, 0, 0, filename="ttd3d_bridge_named")
                if named_save_result != 1:
                    raise RuntimeError(f"Native named save failed: {named_save_result}/{named_save_error}")
                if not any(file_entry_matches(name, "ttd3d_bridge_named.sav") for name in request_savegame_list()):
                    raise RuntimeError("Native savegame list omitted newly created named save")
                overwrite_result, overwrite_error, _, _ = request_command(17, 0, 0, 0, filename="ttd3d_bridge_named")
                if overwrite_result != 0 or overwrite_error != 0xFFFFFFFC:
                    raise RuntimeError(f"Named save did not require overwrite confirmation: {overwrite_result}/{overwrite_error}")
                overwrite_result, overwrite_error, _, _ = request_command(17, 1, 0, 0, filename="ttd3d_bridge_named")
                if overwrite_result != 1:
                    raise RuntimeError(f"Confirmed native save overwrite failed: {overwrite_result}/{overwrite_error}")
                request_snapshot()
                saved_tile = next((item for item in state.tiles[:state.tile_count]
                                   if (item.x, item.y) == single_rail_tile), None)
                if saved_tile is None or saved_tile.rail_track_bits == 0:
                    raise RuntimeError("Expected test rail was missing before quick save")
                saved_map_generation = state.map_generation
                remove_saved_rail, remove_saved_error, _, _ = request_command(
                    3, 0, single_rail_tile[0], single_rail_tile[1]
                )  # RemoveSingleRail
                if remove_saved_rail != 1:
                    raise RuntimeError(f"Could not mutate test map before quick load: {remove_saved_rail}/{remove_saved_error}")
                request_snapshot()
                removed_tile = next((item for item in state.tiles[:state.tile_count]
                                     if (item.x, item.y) == single_rail_tile), None)
                if removed_tile is None or removed_tile.rail_track_bits != 0:
                    raise RuntimeError("Native rail removal did not change the test tile before quick load")
                load_result, load_error, _, _ = request_command(15, 0, 0, 0)  # QuickLoad
                if load_result != 1:
                    raise RuntimeError(f"OpenTTD quick load was not accepted: {load_result}/{load_error}")
                load_deadline = time.monotonic() + 15
                while state.map_generation == saved_map_generation and time.monotonic() < load_deadline:
                    time.sleep(0.05)
                if state.map_generation == saved_map_generation:
                    raise TimeoutError("OpenTTD quick load did not replace the native map")
                request_snapshot()
                loaded_tile = next((item for item in state.tiles[:state.tile_count]
                                    if (item.x, item.y) == single_rail_tile), None)
                if loaded_tile is None or loaded_tile.rail_track_bits == 0:
                    raise RuntimeError("Quick load did not restore authoritative native rail state")
                named_generation = state.map_generation
                remove_named_rail, named_remove_error, _, _ = request_command(3, 0, single_rail_tile[0], single_rail_tile[1])
                if remove_named_rail != 1:
                    raise RuntimeError(f"Could not mutate map before named load: {remove_named_rail}/{named_remove_error}")
                named_load_result, named_load_error, _, _ = request_command(18, 0, 0, 0, filename="ttd3d_bridge_named.sav")
                if named_load_result != 1:
                    raise RuntimeError(f"Named native load was not accepted: {named_load_result}/{named_load_error}")
                load_deadline = time.monotonic() + 15
                while state.map_generation == named_generation and time.monotonic() < load_deadline:
                    time.sleep(0.05)
                if state.map_generation == named_generation:
                    raise TimeoutError("Named native load did not replace the current map")
                request_snapshot()
                named_loaded_tile = next((item for item in state.tiles[:state.tile_count]
                                          if (item.x, item.y) == single_rail_tile), None)
                if named_loaded_tile is None or named_loaded_tile.rail_track_bits == 0:
                    raise RuntimeError("Named native load did not restore authoritative rail state")

                previous_generation = state.map_generation
                invalid_new_game_result, invalid_new_game_error, _, _ = request_command(56, 0, 5, 8)
                if invalid_new_game_result != 0 or invalid_new_game_error != INVALID_REQUEST:
                    raise RuntimeError(f"Native new-game minimum-size rejection mismatch: result={invalid_new_game_result}, error={invalid_new_game_error:#x}, request=5x8, protocol={state.version}")
                legal_options = {"custom_town_number": 15, "custom_industry_number": 25, "land_generator": 1,
                    "tgen_smoothness": 1, "variety": 2, "landscape": 1, "number_towns": 2,
                    "industry_density": 4, "average_height": 0, "amount_of_rivers": 2, "terrain_type": 1,
                    "sea_lakes": 2, "custom_terrain_type": 30, "custom_sea_level": 1,
                    "generation_seed": 0x1234ABCD, "starting_year": 1955,
                    "snow_coverage": 70, "desert_coverage": 30, "water_borders": 5,
                    "water_border_preset": 1, "freeform_edges": 1}
                invalid_generator_options = dict(legal_options, land_generator=2)
                invalid_generator_result, invalid_generator_error, _, _ = request_command(56, 0, 7, 7, command_new_game_options=invalid_generator_options)
                if invalid_generator_result != 0 or invalid_generator_error != INVALID_REQUEST:
                    raise RuntimeError("Native new-game adapter accepted an unknown land generator")
                invalid_year_result, invalid_year_error, _, _ = request_command(
                    56, 0, 7, 7, command_new_game_options=dict(legal_options, starting_year=5000001))
                if invalid_year_result != 0 or invalid_year_error != INVALID_REQUEST:
                    raise RuntimeError("Native new-game adapter accepted an invalid starting year")
                invalid_coverage_result, invalid_coverage_error, _, _ = request_command(
                    56, 0, 7, 7, command_new_game_options=dict(legal_options, desert_coverage=101))
                if invalid_coverage_result != 0 or invalid_coverage_error != INVALID_REQUEST:
                    raise RuntimeError("Native new-game adapter accepted climate coverage above 100 percent")
                invalid_border_result, invalid_border_error, _, _ = request_command(
                    56, 0, 7, 7, command_new_game_options=dict(legal_options, water_borders=32))
                if invalid_border_result != 0 or invalid_border_error != INVALID_REQUEST:
                    raise RuntimeError("Native new-game adapter accepted an invalid water-border mask")
                invalid_advanced_result, invalid_advanced_error, _, _ = request_command(
                    56, 0, 7, 7, command_new_game_options=dict(legal_options, number_towns=5, industry_density=7,
                        terrain_type=6, sea_lakes=5, custom_town_number=0)
                )
                if invalid_advanced_result != 0 or invalid_advanced_error != INVALID_REQUEST:
                    raise RuntimeError("Native new-game adapter accepted invalid advanced generation settings")
                native_options = dict(legal_options, number_towns=4, custom_town_number=12,
                    industry_density=6, custom_industry_number=24, average_height=3, amount_of_rivers=3,
                    terrain_type=5, custom_terrain_type=42, sea_lakes=4, custom_sea_level=12)
                new_game_result, new_game_error, _, _ = request_command(56, 1, 7, 7, command_new_game_options=native_options)
                if new_game_result != 1:
                    raise RuntimeError(f"Native new game request failed: {new_game_result}/{new_game_error}")
                generation_deadline = time.monotonic() + 45
                while state.map_generation == previous_generation and time.monotonic() < generation_deadline:
                    time.sleep(0.25)
                    try:
                        request_snapshot(0, 0)
                    except TimeoutError:
                        # OpenTTD may temporarily have no loaded map while generating.
                        continue
                if state.map_generation == previous_generation or state.tile_count == 0:
                    raise TimeoutError("OpenTTD did not publish a new authoritative map after StartNewGame")
                if state.calendar_year < 1900 or state.company_valid == 0:
                    raise RuntimeError("New random game did not publish its native date/company state")
                if (state.map_width, state.map_height, state.native_landscape) != (128, 128, 1):
                    raise RuntimeError(
                        f"Native new-game settings were not applied: map={state.map_width}x{state.map_height}, "
                        f"landscape={state.native_landscape}"
                    )
                if (state.native_land_generator, state.native_tgen_smoothness, state.native_terrain_variety) != (1, 1, 2):
                    raise RuntimeError("OpenTTD did not retain the requested native generator/smoothness/variety settings")
                custom_settings = (state.native_number_towns, state.native_custom_town_number,
                    state.native_industry_density, state.native_custom_industry_number, state.native_average_height,
                    state.native_amount_of_rivers, state.native_terrain_type, state.native_custom_terrain_type,
                    state.native_sea_lakes, state.native_custom_sea_level)
                if custom_settings != (4, 12, 6, 24, 3, 3, 5, 42, 4, 12):
                    raise RuntimeError(f"OpenTTD did not retain native custom map-generation settings: {custom_settings}")
                if state.native_generation_seed != native_options["generation_seed"]:
                    raise RuntimeError(f"OpenTTD did not retain native custom map seed: {state.native_generation_seed:#x}")
                if state.native_starting_year != native_options["starting_year"]:
                    raise RuntimeError(f"OpenTTD did not retain native custom starting year: {state.native_starting_year}")
                worldgen_settings = (state.native_snow_coverage, state.native_desert_coverage, state.native_water_borders,
                    state.native_water_border_preset, state.native_freeform_edges)
                if worldgen_settings != (70, 30, 5, 1, 1):
                    raise RuntimeError(f"OpenTTD did not retain native custom climate/border settings: {worldgen_settings}")
                if (state.native_newgame_map_x, state.native_newgame_map_y) != (7, 7):
                    raise RuntimeError("OpenTTD did not retain native custom map dimensions")
                for bridge_type in range(13):
                    spec_result, spec_year, spec_speed, _ = request_command(
                        59, bridge_type | (0x100 if bridge_type % 2 else 0), 0, 0)
                    spec_name = bytes(state.command_error_text).split(b"\0", 1)[0].decode("utf-8", "replace")
                    spec_min_length = state.request_width & 0xFFFF
                    spec_max_length = (state.request_width >> 16) & 0xFFFF
                    if (spec_result != 1 or not spec_name or spec_speed < 0 or spec_year > 3000 or
                            spec_min_length > spec_max_length or state.request_height not in (0, 1)):
                        raise RuntimeError(f"OpenTTD returned invalid native bridge spec {bridge_type}: "
                                           f"result={spec_result}, name={spec_name!r}, speed={spec_speed}, "
                                           f"year={spec_year}, length={spec_min_length}..{spec_max_length}")
                print("PASS: OpenTTD returned localized names, speed, year, span limits, and availability for all 13 bridge types")
                clear_rows, snow_rows, desert_rows = validate_native_tile_surface_metadata(
                    state.tiles[:state.tile_count], state.native_landscape
                )
                print(
                    f"PASS: native StartNewGame replaced map generation {previous_generation} "
                    f"with {state.map_generation}; map=128x128; climate=Arctic; date={state.calendar_year}-"
                    f"{state.calendar_month + 1:02d}-{state.calendar_day:02d}; company={state.local_company} valid=True; "
                    f"towns={state.native_number_towns}/{state.native_custom_town_number}; "
                    f"industries={state.native_industry_density}/{state.native_custom_industry_number}; "
                    f"average_height={state.native_average_height}; rivers={state.native_amount_of_rivers}; "
                    f"terrain={state.native_terrain_type}/{state.native_custom_terrain_type}; "
                    f"sea={state.native_sea_lakes}/{state.native_custom_sea_level}%; "
                    f"surface tiles clear={clear_rows}, snow={snow_rows}, desert={desert_rows}"
                )
            else:
                load_result, load_error, _, _ = request_command(15, 0, 0, 0)  # QuickLoad
                if (save_result, save_error) != (0, NETWORK_COMMAND_NOT_SUPPORTED) or (load_result, load_error) != (0, NETWORK_COMMAND_NOT_SUPPORTED):
                    raise RuntimeError("Dedicated mode accepted local quick save/load commands")
                names = request_savegame_list()
                scenario_load_result, scenario_load_error, _, _ = request_command(18, 1, 0, 0, filename="not_allowed.scn")
                heightmap_load_result, heightmap_load_error, _, _ = request_command(18, 2, 0, 0, filename="not_allowed.bmp")
                if (scenario_load_result, scenario_load_error) != (0, NETWORK_COMMAND_NOT_SUPPORTED) or (heightmap_load_result, heightmap_load_error) != (0, NETWORK_COMMAND_NOT_SUPPORTED):
                    raise RuntimeError("Dedicated mode accepted a local scenario or heightmap load request")
                named_result, named_error, _, _ = request_command(17, 0, 0, 0, filename="must_not_save")
                if named_result != 0 or named_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local named save")
                terraform_result, terraform_error, _, _ = request_command(19, 0x108, terraform_tile[0], terraform_tile[1])
                if terraform_result != 0 or terraform_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local terraform command")
                level_land_result, level_land_error, _, _ = request_command(
                    53, 0, terraform_tile[0], terraform_tile[1], terraform_tile[0], terraform_tile[1]
                )
                if level_land_result != 0 or level_land_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local area leveling command")
                clear_result, clear_error, _, _ = request_command(55, 0, tree_to_clear.x, tree_to_clear.y)
                if clear_result != 0 or clear_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local area demolition command")
                buy_land_result, buy_land_error, _, _ = request_command(
                    68, 0, terraform_tile[0], terraform_tile[1], terraform_tile[0], terraform_tile[1]
                )
                if buy_land_result != 0 or buy_land_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local land purchase command")
                plant_trees_result, plant_trees_error, _, _ = request_command(
                    69, 0xFF, terraform_tile[0], terraform_tile[1], terraform_tile[0], terraform_tile[1]
                )
                if plant_trees_result != 0 or plant_trees_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local tree planting command")
                build_canal_result, build_canal_error, _, _ = request_command(
                    70, 0, terraform_tile[0], terraform_tile[1], terraform_tile[0], terraform_tile[1]
                )
                if build_canal_result != 0 or build_canal_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local canal construction command")
                for water_kind in (1, 2):
                    editor_water_result, editor_water_error, _, _ = request_command(
                        70, water_kind << 2, terraform_tile[0], terraform_tile[1], terraform_tile[0], terraform_tile[1]
                    )
                    if editor_water_result != 0 or editor_water_error != NETWORK_COMMAND_NOT_SUPPORTED:
                        raise RuntimeError(f"Dedicated mode accepted local editor water class {water_kind}")
                build_lock_result, build_lock_error, _, _ = request_command(71, 0, terraform_tile[0], terraform_tile[1])
                if build_lock_result != 0 or build_lock_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local lock construction command")
                hq_result, hq_error, _, _ = request_command(54, 0, *hq_rectangle[0])
                if hq_result != 0 or hq_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local company HQ construction")
                loan_result, loan_error, _, _ = request_command(20, 0, 0, 0)
                if loan_result != 0 or loan_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local loan command")
                rename_result, rename_error, _, _ = request_command(38, 0, 0, 0, filename="not allowed")
                if rename_result != 0 or rename_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local vehicle rename")
                new_game_result, new_game_error, _, _ = request_command(56, 0, 8, 8)  # StartNewGame
                if new_game_result != 0 or new_game_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local new-game request")
                editor_result, editor_error, _, _ = request_command(61, 0, 0, 0)  # StartScenarioEditor
                if editor_result != 0 or editor_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local Scenario Editor request")
                autoreplace_result, autoreplace_error, _, _ = request_command(76, 0, 0, 0, command_width=1)
                group_flag_result, group_flag_error, _, _ = request_command(77, 1, 0, 0, command_width=1)
                if (autoreplace_result != 0 or autoreplace_error != NETWORK_COMMAND_NOT_SUPPORTED or
                        group_flag_result != 0 or group_flag_error != NETWORK_COMMAND_NOT_SUPPORTED):
                    raise RuntimeError("Dedicated mode accepted local autoreplace or vehicle-group settings")
                group_parent_result, group_parent_error, _, _ = request_command(78, 0, 0, 0xFFFF)
                if group_parent_result != 0 or group_parent_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local vehicle-group reparenting")
                print("PASS: dedicated authority rejected local StartNewGame, Scenario Editor, autoreplace, group settings and reparenting")

            if args.mode == "dedicated":
                move_rail_result, move_rail_error, _, _ = request_command(33, 1, 0, 0)
                sell_train_result, sell_train_error, _, _ = request_command(34, 0, 0, 0)
                if (rail_result != 0 or signal_result != 0 or signal_remove_result != 0 or rail_line_result != 0 or rail_line_remove_result != 0 or road_result != 0 or remove_result != 0 or station_result != 0 or station_remove_result != 0 or
                    depot_result != 0 or buy_train_result != 0 or insert_order_result != 0 or
                    start_stop_result != 0 or reverse_result != 0 or clear_orders_result != 0 or
                    move_order_result != 0 or delete_order_result != 0 or
                    rail_error != NETWORK_COMMAND_NOT_SUPPORTED or road_error != NETWORK_COMMAND_NOT_SUPPORTED or
                    remove_error != NETWORK_COMMAND_NOT_SUPPORTED or rail_line_error != NETWORK_COMMAND_NOT_SUPPORTED or
                    rail_line_remove_error != NETWORK_COMMAND_NOT_SUPPORTED or signal_error != NETWORK_COMMAND_NOT_SUPPORTED or
                    signal_remove_error != NETWORK_COMMAND_NOT_SUPPORTED or station_error != NETWORK_COMMAND_NOT_SUPPORTED or
                    station_remove_error != NETWORK_COMMAND_NOT_SUPPORTED or depot_error != NETWORK_COMMAND_NOT_SUPPORTED or
                    buy_train_error != NETWORK_COMMAND_NOT_SUPPORTED or insert_order_error != NETWORK_COMMAND_NOT_SUPPORTED or
                    start_stop_error != NETWORK_COMMAND_NOT_SUPPORTED or reverse_error != NETWORK_COMMAND_NOT_SUPPORTED or
                    clear_orders_error != NETWORK_COMMAND_NOT_SUPPORTED or move_order_error != NETWORK_COMMAND_NOT_SUPPORTED or delete_order_error != NETWORK_COMMAND_NOT_SUPPORTED or move_rail_result != 0 or move_rail_error != NETWORK_COMMAND_NOT_SUPPORTED or sell_train_result != 0 or sell_train_error != NETWORK_COMMAND_NOT_SUPPORTED or blocked_build_result != 0 or
                    blocked_build_error != NETWORK_COMMAND_NOT_SUPPORTED):
                    raise RuntimeError("Networked commands were not rejected with the expected authority result")
            elif rail_result != 1 or signal_result != 1 or signal_remove_result != 1 or rail_line_result != 1 or rail_line_remove_result != 1 or road_result != 1 or remove_result != 1 or station_result != 1 or station_remove_result != 1:
                raise RuntimeError(
                    f"Singleplayer native builds did not both succeed: rail={rail_result}/{rail_error}, "
                    f"signal={signal_result}/{signal_error}, signal-removal={signal_remove_result}/{signal_remove_error}, "
                    f"rail-line={rail_line_result}/{rail_line_error}, rail-removal={rail_line_remove_result}/{rail_line_remove_error}, "
                    f"road={road_result}/{road_error}, removal={remove_result}/{remove_error}, "
                    f"station={station_result}/{station_error}, station-removal={station_remove_result}/{station_remove_error}"
                )

            if args.mode == "singleplayer":
                # Exercise successful tunnel placement after the other construction
                # fixtures so the test tunnel cannot alter their map candidates.
                request_snapshot(0, 0)
                tunnel_candidates = [
                    tile for tile in state.tiles[:state.tile_count]
                    if tile.tile_type not in (6, 7, 9) and tile.slope in (3, 6, 9, 12)
                    and 8 <= tile.x < min(120, state.map_width - 8)
                    and 8 <= tile.y < min(120, state.map_height - 8)
                ]
                for transport, label in ((0, "rail"), (1, "road")):
                    baseline_tunnel_tiles = {
                        (tile.x, tile.y) for tile in state.tiles[:state.tile_count]
                        if tile.tile_type == 9 and (tile.reserved & 0x10) != 0
                    }
                    tunnel_start = None
                    for candidate in tunnel_candidates:
                        build_result, build_error, _, _ = request_command(57, transport, candidate.x, candidate.y)
                        if build_result == 1:
                            tunnel_start = candidate
                            break
                    if tunnel_start is None:
                        raise RuntimeError(f"OpenTTD did not accept a {label} tunnel on {len(tunnel_candidates)} native inclined-slope candidates")
                    request_snapshot(0, 0)
                    tunnel_portals = [tile for tile in state.tiles[:state.tile_count] if tile.tile_type == 9]
                    if not tunnel_portals:
                        raise RuntimeError(f"Successful native {label} tunnel build did not publish a portal in its map region")
                    tunnel_records = [tile for tile in tunnel_portals
                                      if (tile.reserved & 0x10) != 0 and (tile.x, tile.y) not in baseline_tunnel_tiles]
                    if len(tunnel_records) != 2:
                        raise RuntimeError(f"Successful native {label} tunnel did not publish tunnel-kind metadata for both entrances")
                    for portal in tunnel_records:
                        other_index = portal.entity_id
                        other_x, other_y = other_index % state.map_width, other_index // state.map_width
                        other = next((tile for tile in tunnel_records if (tile.x, tile.y) == (other_x, other_y)), None)
                        expected_transport = 0 if label == "rail" else 1
                        if other is None or other.entity_id != portal.y * state.map_width + portal.x:
                            raise RuntimeError(f"Native {label} tunnel endpoint metadata is not reciprocal at {portal.x},{portal.y}")
                        if ((portal.reserved >> 2) & 0x03) != expected_transport:
                            raise RuntimeError(f"Native {label} tunnel transport metadata is wrong at {portal.x},{portal.y}: {portal.reserved:#x}")
                    clear_tunnel_result, clear_tunnel_error, _, _ = request_command(
                        55, 0, tunnel_start.x, tunnel_start.y, tunnel_start.x, tunnel_start.y
                    )  # Native demolition of one entrance removes its complete tunnel.
                    if clear_tunnel_result != 1:
                        raise RuntimeError(f"Could not clear the test {label} tunnel: {clear_tunnel_result}/{clear_tunnel_error}")
                    request_snapshot(0, 0)
                    start_record = next((tile for tile in state.tiles[:state.tile_count]
                                         if (tile.x, tile.y) == (tunnel_start.x, tunnel_start.y)), None)
                    if start_record is None or start_record.tile_type == 9:
                        raise RuntimeError(f"Native {label} tunnel demolition left its entrance in the map region")
                    print(f"PASS: native {label} tunnel built from {tunnel_start.x},{tunnel_start.y}, published {len(tunnel_portals)} portal tiles in-region, then removed through OpenTTD")

                # Exercise both bridge transports on clear straight spans. The
                # native command chooses the bridge geometry and owns every
                # slope, type-availability, obstruction, cost and ownership rule.
                request_snapshot(0, 0)
                current_tiles = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                baseline_bridge_tiles = {
                    (item.x, item.y) for item in state.tiles[:state.tile_count]
                    if item.tile_type == 9 and (item.reserved & 0x10) == 0
                }
                bridge_candidates = []
                for distance in range(2, 7):
                    for y in range(4, state.map_height - 4):
                        for x in range(4, state.map_width - 4 - distance):
                            line = [(x + step, y) for step in range(distance + 1)]
                            if all((point := current_tiles.get(pos)) is not None and point.tile_type == 0
                                   and point.slope == 0 and (point.reserved & 0x07) in (0, 1)
                                   for pos in line):
                                bridge_candidates.append(((x, y), (x + distance, y)))
                    for y in range(4, state.map_height - 4 - distance):
                        for x in range(4, state.map_width - 4):
                            line = [(x, y + step) for step in range(distance + 1)]
                            if all((point := current_tiles.get(pos)) is not None and point.tile_type == 0
                                   and point.slope == 0 and (point.reserved & 0x07) in (0, 1)
                                   for pos in line):
                                bridge_candidates.append(((x, y), (x, y + distance)))
                built_bridge = None
                for transport, label in ((0, "rail"), (1, "road")):
                    built_bridge = None
                    for start, end in bridge_candidates[:128]:
                        packed = (0 << 1) | transport
                        result, error, _, _ = request_command(58, packed, *start, *end)
                        if result == 1:
                            built_bridge = (start, end)
                            break
                    if built_bridge is None:
                        raise RuntimeError(f"OpenTTD rejected all {min(128, len(bridge_candidates))} clear straight candidates for a {label} bridge")
                    request_snapshot(0, 0)
                    bridge_tiles = [item for item in state.tiles[:state.tile_count]
                                    if item.tile_type == 9 and (item.reserved & 0x10) == 0 and
                                    item.entity_id in (start[1] * state.map_width + start[0], end[1] * state.map_width + end[0])]
                    if not bridge_tiles:
                        raise RuntimeError(f"Successful native {label} bridge did not publish bridge tile records")
                    expected_transport = transport
                    if any(((item.reserved >> 2) & 0x03) != expected_transport for item in bridge_tiles):
                        raise RuntimeError(f"Native {label} bridge transport metadata disagrees with its command")
                    endpoints = {(item.x, item.y): item for item in bridge_tiles}
                    if len(endpoints) != 2 or any(item.parent_id != 0 for item in bridge_tiles):
                        raise RuntimeError(f"Native {label} bridge did not publish both endpoints and the selected bridge type")
                    if endpoints[start].entity_id != end[1] * state.map_width + end[0] or endpoints[end].entity_id != start[1] * state.map_width + start[0]:
                        raise RuntimeError(f"Native {label} bridge endpoint links were not reciprocal")
                    start, end = built_bridge
                    clear_result, clear_error, _, _ = request_command(55, 0, *start, *start)
                    if clear_result != 1:
                        raise RuntimeError(f"Could not clear test {label} bridge: {clear_result}/{clear_error}")
                    request_snapshot(0, 0)
                    remaining_bridge = {
                        (item.x, item.y) for item in state.tiles[:state.tile_count]
                        if item.tile_type == 9 and (item.reserved & 0x10) == 0
                    }
                    if remaining_bridge != baseline_bridge_tiles:
                        unexpected = sorted(remaining_bridge ^ baseline_bridge_tiles)[:8]
                        raise RuntimeError(f"Native demolition changed the baseline bridge set for {label}; unexpected tiles={unexpected}")
                    print(f"PASS: native {label} bridge built across {start} to {end}, published {len(bridge_tiles)} native bridge tiles, then removed through OpenTTD")

            reported_snapshot = (
                16384,
                *first_tile_info,
                single_rail_tile,
                (road_start, road_end),
                rail_pair,
            )

            previous_epoch = state.server_epoch
            process.terminate()
            process.wait(timeout=5)
            process = subprocess.Popen(
                command,
                cwd=runtime,
                stdout=stdout,
                stderr=stderr,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
            restart_deadline = time.monotonic() + 30
            while time.monotonic() < restart_deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"OpenTTD exited during restart with code {process.returncode}")
                if state.magic == EXPECTED_MAGIC and state.version == EXPECTED_VERSION and state.server_epoch != previous_epoch:
                    break
                time.sleep(0.05)
            else:
                raise TimeoutError(f"Bridge server epoch did not change after restart (still {previous_epoch})")

            print(
                f"PASS: bridge v{state.version} epoch={previous_epoch}->{state.server_epoch} returned {reported_snapshot[0]} tiles from a "
                f"{snapshot_dimensions[0]}x{snapshot_dimensions[1]} map; first tile=({reported_snapshot[1]},{reported_snapshot[2]}), "
                f"type={reported_snapshot[3]}, slope={reported_snapshot[4]}; native tree tiles={len(native_tree_tiles)}, "
                f"tram tiles with validated masks={native_tram_tiles}; "
                f"native date={native_date[0]:04d}-{native_date[1]:02d}-{native_date[2]:02d}, "
                f"company={native_company[1]} valid={bool(native_company[0])} cash={native_company[2]} loan={native_company[3]}; "
                f"OpenTTD airports={len(airport_catalog)} (available={airport_available_count}); "
                f"native rail/road commands completed "
                f"at {reported_snapshot[5]} and {reported_snapshot[6]} "
                f"(rail results {rail_result}/{rail_line_result}/{rail_line_remove_result}, signal {signal_result}/{signal_remove_result}, "
                f"road results {road_result}/{remove_result}, station results {station_result}/{station_remove_result} at {station_pair}, "
                f"blocked rail result {blocked_build_result}/{blocked_build_error} at {blocked_tile}, "
                f"native error text={native_blocked_error!r}; "
                f"error IDs {rail_error}/{road_error}/{remove_error})."
            )
            if args.mode == "singleplayer":
                print(
                    f"PASS: native ship catalog engine={ship_engine.id}, depot={ship_depot_tile}, "
                    f"depot result={ship_depot_result}, purchase result={buy_ship_result}, "
                    f"dock={dock_build_tile} type={dock_station_type}, station order={ship_order_result}, "
                    f"conditional fields={conditional_order_fields} with native snapshot convergence, "
                    f"ship refit cargo={refit_cargo.cargo_type} verified, "
                    f"skip-to-order={original_current_order}->{skip_target_order}->{original_current_order}, "
                    f"ship order move/delete={ship_move_order_result}/{ship_delete_order_result}, "
                    f"ship start/stop={ship_start_result}, second purchase={buy_second_ship_result}, "
                    f"depot sale={sell_ship_result}, fleet removal verified."
                )
                print(f"PASS: native company HQ built at {current_hq_anchor} for company {state.local_company}; cost={hq_cost}; four-tile footprint verified.")
                print(f"PASS: native area leveling aligned adjacent clear tiles {level_land_pair}; corner raise/lower round trip verified.")
                print(f"PASS: native dynamite cleared a tree tile, both rail tiles, and both road tiles (results {clear_result}/{clear_rail_result}/{clear_road_result}).")
                print(f"PASS: native airport built at {airport_site}; aircraft engine={aircraft_engine.id} purchase={buy_aircraft_result}, start/stop={aircraft_start_result}/{aircraft_stop_result}, rename/reset={aircraft_rename_result}/{aircraft_reset_name_result}, refit cargo={aircraft_refit_verified}, order refit cargo/auto/clear={aircraft_order_refit_commands}, load/unload={aircraft_load_result}/{aircraft_unload_result}, timetable wait/travel={aircraft_wait_result}/{aircraft_travel_result} verified_mode={timetable_mode_used}, bulk/autofill start/stop={bulk_wait_result}/{bulk_travel_result}/{aircraft_autofill_results}, orders add/move/delete/clear={aircraft_order_result}/{aircraft_move_result}/{aircraft_delete_result}/{aircraft_clear_result}, hangar sale={sell_aircraft_result}, fleet removal verified.")
                print(f"PASS: native refit outcomes train_consist={train_refit_verified}, road_vehicle={road_refit_verified}; masks and cargo choices are OpenTTD-derived.")
        finally:
            if owns_request_mutex and request_mutex:
                kernel32.ReleaseMutex(request_mutex)
            if view:
                kernel32.UnmapViewOfFile(view)
            if mapping:
                kernel32.CloseHandle(mapping)
            if request_mutex:
                kernel32.CloseHandle(request_mutex)
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
            stdout.close()
            stderr.close()
            if args.file_catalogs_only and not file_catalogs_completed:
                stdout_tail = (temp_path / "stdout.log").read_bytes()[-8192:].decode("utf-8", errors="replace")
                stderr_tail = (temp_path / "stderr.log").read_bytes()[-8192:].decode("utf-8", errors="replace")
                print(f"OpenTTD stdout tail on file-catalog failure:\n{stdout_tail}", file=sys.stderr)
                print(f"OpenTTD stderr tail on file-catalog failure:\n{stderr_tail}", file=sys.stderr)
            if args.file_catalogs_only:
                fixture_path.unlink(missing_ok=True)
                nested_fixture_path.unlink(missing_ok=True)
                nested_heightmap_dir.rmdir() if nested_heightmap_dir.exists() else None
                empty_scenario_fixture_path.unlink(missing_ok=True)
                scenario_fixture_path.unlink(missing_ok=True)
                nested_scenario_dir.rmdir() if nested_scenario_dir.exists() else None
    return 0


if __name__ == "__main__" and os.name == "nt":
    raise SystemExit(main())


