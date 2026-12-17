"""Start pinned OpenTTD and verify native snapshots and command authority over shared memory."""

from __future__ import annotations

import argparse
import ctypes
from contextlib import contextmanager
from ctypes import wintypes
import hashlib
import os
import secrets
import socket
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
from pathlib import Path

MAX_REGION_ENTITIES = 8192
MAP_OVERVIEW_SIDE = 256
MAP_OVERVIEW_CELLS = MAP_OVERVIEW_SIDE * MAP_OVERVIEW_SIDE
REQUEST_FLAG_TOWN_AUTHORITY_OVERVIEW = 1 << 31
REQUEST_FLAG_TOWN_CATCHMENT = 1 << 30
TOWN_CATCHMENT_NONE = 0
TOWN_CATCHMENT_OWNED_STATION = 1
TOWN_CATCHMENT_SERVED_HOUSE = 2
TOWN_CATCHMENT_UNSERVED_HOUSE = 3
ROAD_PARENT_HAS_TOWN_FLAG = 1 << 30
ROAD_PARENT_TOWN_OWNED_FLAG = 1 << 31
ROAD_PARENT_TOWN_ID_MASK = 0xFFFF


class _ConsoleChar(ctypes.Union):
    _fields_ = [("UnicodeChar", wintypes.WCHAR), ("AsciiChar", ctypes.c_char)]


class _ConsoleKeyEvent(ctypes.Structure):
    _fields_ = [
        ("bKeyDown", wintypes.BOOL), ("wRepeatCount", wintypes.WORD),
        ("wVirtualKeyCode", wintypes.WORD), ("wVirtualScanCode", wintypes.WORD),
        ("uChar", _ConsoleChar), ("dwControlKeyState", wintypes.DWORD),
    ]


class _ConsoleInputEvent(ctypes.Union):
    _fields_ = [("KeyEvent", _ConsoleKeyEvent)]


class _ConsoleInputRecord(ctypes.Structure):
    _anonymous_ = ("Event",)
    _fields_ = [("EventType", wintypes.WORD), ("Event", _ConsoleInputEvent)]


def send_dedicated_console_command(process: subprocess.Popen, command: str) -> None:
    """Type a command into OpenTTD's separately allocated Windows dedicated console."""
    if os.name != "nt":
        raise RuntimeError("The disposable dedicated-server fixture requires Win32 console input")
    if process.poll() is not None:
        raise RuntimeError(f"Dedicated server exited before console command: {process.returncode}")

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.FreeConsole()
    kernel32.AttachConsole.argtypes = [wintypes.DWORD]
    kernel32.AttachConsole.restype = wintypes.BOOL
    if not kernel32.AttachConsole(process.pid):
        raise ctypes.WinError(ctypes.get_last_error())
    handle = None
    try:
        kernel32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                         wintypes.LPVOID, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
        kernel32.CreateFileW.restype = wintypes.HANDLE
        handle = kernel32.CreateFileW("CONIN$", 0x40000000, 0x00000003, None, 3, 0, None)
        if handle == wintypes.HANDLE(-1).value:
            raise ctypes.WinError(ctypes.get_last_error())
        text = command + "\r"
        records = (_ConsoleInputRecord * (len(text) * 2))()
        for index, character in enumerate(text):
            for key_down in (True, False):
                record = records[index * 2 + (0 if key_down else 1)]
                record.EventType = 1  # KEY_EVENT
                record.KeyEvent.bKeyDown = key_down
                record.KeyEvent.wRepeatCount = 1
                record.KeyEvent.wVirtualKeyCode = 0x0D if character == "\r" else 0
                record.KeyEvent.wVirtualScanCode = 0
                record.KeyEvent.uChar.UnicodeChar = character
                record.KeyEvent.dwControlKeyState = 0
        written = wintypes.DWORD()
        kernel32.WriteConsoleInputW.argtypes = [wintypes.HANDLE, ctypes.POINTER(_ConsoleInputRecord),
                                                 wintypes.DWORD, ctypes.POINTER(wintypes.DWORD)]
        kernel32.WriteConsoleInputW.restype = wintypes.BOOL
        if not kernel32.WriteConsoleInputW(handle, records, len(records), ctypes.byref(written)):
            raise ctypes.WinError(ctypes.get_last_error())
        if written.value != len(records):
            raise RuntimeError(f"Dedicated console accepted only {written.value}/{len(records)} input records")
    finally:
        if handle is not None and handle != wintypes.HANDLE(-1).value:
            kernel32.CloseHandle(handle)
        kernel32.FreeConsole()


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
        ("town_catchment", ctypes.c_uint8), ("rail_catenary_track_bits", ctypes.c_uint8),
        ("road_catenary_bits", ctypes.c_uint8), ("tram_catenary_bits", ctypes.c_uint8),
        ("catenary_flags", ctypes.c_uint8), ("catchment_reserved", ctypes.c_uint8 * 3),
    ]


def tile_record_fields_differ(before: TileRecord, after: TileRecord,
                              excluded: tuple[str, ...] = ("x", "y", "town_catchment")) -> bool:
    """Compare native tile fields by value, including ctypes array fields."""
    for field, _ in TileRecord._fields_:
        if field in excluded:
            continue
        before_value = getattr(before, field)
        after_value = getattr(after, field)
        if isinstance(before_value, ctypes.Array):
            before_value = bytes(before_value)
            after_value = bytes(after_value)
        if before_value != after_value:
            return True
    return False


def validate_native_town_catchment(tiles, town_id: int, local_company: int) -> tuple[int, int, int, int]:
    house_count = 0
    served_count = 0
    unserved_count = 0
    owned_station_count = 0
    for tile in tiles:
        highlight = int(tile.town_catchment)
        if highlight not in (TOWN_CATCHMENT_NONE, TOWN_CATCHMENT_OWNED_STATION,
                             TOWN_CATCHMENT_SERVED_HOUSE, TOWN_CATCHMENT_UNSERVED_HOUSE):
            raise RuntimeError(f"Tile {tile.x},{tile.y} has invalid native town catchment value {highlight}")
        if any(tile.catchment_reserved):
            raise RuntimeError(f"Tile {tile.x},{tile.y} has nonzero town catchment reserved bytes")
        if tile.tile_type == 3 and tile.parent_id == town_id:
            house_count += 1
            if highlight not in (TOWN_CATCHMENT_SERVED_HOUSE, TOWN_CATCHMENT_UNSERVED_HOUSE):
                raise RuntimeError(f"Selected town house {tile.x},{tile.y} has no served/unserved catchment status")
            served_count += highlight == TOWN_CATCHMENT_SERVED_HOUSE
            unserved_count += highlight == TOWN_CATCHMENT_UNSERVED_HOUSE
        elif highlight in (TOWN_CATCHMENT_SERVED_HOUSE, TOWN_CATCHMENT_UNSERVED_HOUSE):
            raise RuntimeError(f"Catchment house highlight escaped selected town at {tile.x},{tile.y}")
        if highlight == TOWN_CATCHMENT_OWNED_STATION:
            if tile.tile_type != 5 or tile.owner != local_company:
                raise RuntimeError(f"Catchment station highlight is not a local-company station tile at {tile.x},{tile.y}")
            owned_station_count += 1
    if house_count == 0:
        raise RuntimeError(f"Town catchment snapshot contains no houses for selected town {town_id}")
    return house_count, served_count, unserved_count, owned_station_count


def _validate_town_catchment_fixtures() -> None:
    house_served = TileRecord()
    house_served.tile_type = 3
    house_served.parent_id = 7
    house_served.town_catchment = TOWN_CATCHMENT_SERVED_HOUSE
    house_unserved = TileRecord()
    house_unserved.tile_type = 3
    house_unserved.parent_id = 7
    house_unserved.town_catchment = TOWN_CATCHMENT_UNSERVED_HOUSE
    station = TileRecord()
    station.tile_type = 5
    station.owner = 2
    station.town_catchment = TOWN_CATCHMENT_OWNED_STATION
    if validate_native_town_catchment((house_served, house_unserved, station), 7, 2) != (2, 1, 1, 1):
        raise RuntimeError("Town catchment fixture did not count served/unserved houses and owned station tiles")
    house_unserved.parent_id = 8
    try:
        validate_native_town_catchment((house_served, house_unserved), 7, 2)
    except RuntimeError:
        pass
    else:
        raise RuntimeError("Town catchment fixture did not detect a highlight outside the selected town")


_validate_town_catchment_fixtures()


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
        ("display_speed_text", ctypes.c_char * 64),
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
        ("unit_number", ctypes.c_uint32), ("age_days", ctypes.c_uint32),
        ("time_to_live_days", ctypes.c_uint32), ("max_speed", ctypes.c_uint16),
        ("total_length", ctypes.c_uint16), ("total_value", ctypes.c_int64),
        ("cargo_capacity_by_type", ctypes.c_uint32 * 64),
        ("display_name", ctypes.c_char * 128),
        ("display_max_speed_text", ctypes.c_char * 64),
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


class SubsidyRecord(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_uint16), ("remaining_months", ctypes.c_uint16),
        ("source_tile", ctypes.c_uint32), ("destination_tile", ctypes.c_uint32),
        ("cargo_type", ctypes.c_uint8), ("source_type", ctypes.c_uint8),
        ("destination_type", ctypes.c_uint8), ("awarded_company", ctypes.c_uint8),
        ("cargo_name", ctypes.c_char * 64), ("source_name", ctypes.c_char * 64),
        ("destination_name", ctypes.c_char * 64), ("company_name", ctypes.c_char * 64),
    ]


if ctypes.sizeof(SubsidyRecord) != 272:
    raise RuntimeError(f"Python SubsidyRecord ABI mismatch: {ctypes.sizeof(SubsidyRecord)} != 272")


class MapOverviewRecord(ctypes.Structure):
    _fields_ = [("feature_flags", ctypes.c_uint16), ("elevation_quarters", ctypes.c_uint16), ("tile_type", ctypes.c_uint8), ("slope", ctypes.c_uint8), ("owner", ctypes.c_uint8), ("reserved", ctypes.c_uint8), ("corner_north_height", ctypes.c_uint8), ("corner_east_height", ctypes.c_uint8), ("corner_south_height", ctypes.c_uint8), ("corner_west_height", ctypes.c_uint8)]


class EngineRecord(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_uint16), ("vehicle_type", ctypes.c_uint8), ("flags", ctypes.c_uint8),
        ("purchase_cost", ctypes.c_int64), ("running_cost", ctypes.c_int64),
        ("max_speed", ctypes.c_uint32), ("power", ctypes.c_uint32), ("capacity", ctypes.c_uint32),
        ("cargo_type", ctypes.c_uint8), ("reserved", ctypes.c_uint8 * 3), ("name", ctypes.c_char * 128),
        ("refit_mask", ctypes.c_uint64),
        ("display_max_speed_text", ctypes.c_char * 64),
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


class ObjectSpecRecord(ctypes.Structure):
    _fields_ = [("type", ctypes.c_uint16), ("width", ctypes.c_uint8), ("height", ctypes.c_uint8),
                ("views", ctypes.c_uint8), ("flags", ctypes.c_uint8), ("name", ctypes.c_char * 128)]


if ctypes.sizeof(ObjectSpecRecord) != 134:
    raise RuntimeError(f"Python ObjectSpecRecord ABI mismatch: {ctypes.sizeof(ObjectSpecRecord)} != 134")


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
                ("maximum", ctypes.c_int32), ("default_value", ctypes.c_int32), ("newgame_value", ctypes.c_int32),
                ("step", ctypes.c_int32),
                ("flags", ctypes.c_uint16), ("choice_count", ctypes.c_uint8), ("category", ctypes.c_uint8),
                ("choice_labels", (ctypes.c_char * 128) * 32)]


if ctypes.sizeof(GameOptionRecord) != 5756:
    raise RuntimeError(f"Python GameOptionRecord ABI mismatch: {ctypes.sizeof(GameOptionRecord)} != 5756")


class GameOptionStringRecord(ctypes.Structure):
    _fields_ = [("name", ctypes.c_char * 96), ("title", ctypes.c_char * 128),
                ("value", ctypes.c_char * 128), ("default_value", ctypes.c_char * 128),
                ("max_length", ctypes.c_uint32), ("flags", ctypes.c_uint16),
                ("reserved", ctypes.c_uint16)]


if ctypes.sizeof(GameOptionStringRecord) != 488:
    raise RuntimeError(f"Python GameOptionStringRecord ABI mismatch: {ctypes.sizeof(GameOptionStringRecord)} != 488")


class NewGRFRecord(ctypes.Structure):
    _fields_ = [("catalog_index", ctypes.c_uint32), ("grfid", ctypes.c_uint32),
                ("version", ctypes.c_uint32), ("flags", ctypes.c_uint32),
                ("parameter_count", ctypes.c_uint16), ("status", ctypes.c_uint8),
                ("reserved", ctypes.c_uint8), ("md5sum", ctypes.c_uint8 * 16),
                ("name", ctypes.c_char * 128), ("description", ctypes.c_char * 256),
                ("filename", ctypes.c_char * 256)]


if ctypes.sizeof(NewGRFRecord) != 676:
    raise RuntimeError(f"Python NewGRFRecord ABI mismatch: {ctypes.sizeof(NewGRFRecord)} != 676")


class NewGRFParameterRecord(ctypes.Structure):
    _fields_ = [("index", ctypes.c_uint32), ("value", ctypes.c_uint32),
                ("default_value", ctypes.c_uint32), ("minimum", ctypes.c_uint32),
                ("maximum", ctypes.c_uint32), ("type", ctypes.c_uint8),
                ("flags", ctypes.c_uint8), ("reserved", ctypes.c_uint16),
                ("name", ctypes.c_char * 128), ("description", ctypes.c_char * 256)]


if ctypes.sizeof(NewGRFParameterRecord) != 408:
    raise RuntimeError(f"Python NewGRFParameterRecord ABI mismatch: {ctypes.sizeof(NewGRFParameterRecord)} != 408")


class NewGRFContentRecord(ctypes.Structure):
    _fields_ = [("content_id", ctypes.c_uint32), ("grfid", ctypes.c_uint32),
                ("file_size", ctypes.c_uint32), ("state", ctypes.c_uint32),
                ("flags", ctypes.c_uint32), ("md5sum", ctypes.c_uint8 * 16),
                ("name", ctypes.c_char * 128), ("version", ctypes.c_char * 64),
                ("description", ctypes.c_char * 256), ("url", ctypes.c_char * 256)]


if ctypes.sizeof(NewGRFContentRecord) != 740:
    raise RuntimeError(f"Python NewGRFContentRecord ABI mismatch: {ctypes.sizeof(NewGRFContentRecord)} != 740")


class TownSuppliedCargoRecord(ctypes.Structure):
    _fields_ = [
        ("cargo_type", ctypes.c_uint8), ("pct_transported_last_month", ctypes.c_uint8),
        ("history_count", ctypes.c_uint8), ("history_quarter_count", ctypes.c_uint8),
        ("history_year_count", ctypes.c_uint8), ("reserved", ctypes.c_uint8),
        ("legend_r", ctypes.c_uint8), ("legend_g", ctypes.c_uint8),
        ("legend_b", ctypes.c_uint8), ("legend_a", ctypes.c_uint8),
        ("history_month_valid_mask", ctypes.c_uint32),
        ("history_quarter_valid_mask", ctypes.c_uint32), ("history_year_valid_mask", ctypes.c_uint32),
        ("production_last_month", ctypes.c_uint32), ("transported_last_month", ctypes.c_uint32),
        ("production_this_month", ctypes.c_uint32), ("transported_this_month", ctypes.c_uint32),
        ("production_last_quarter", ctypes.c_uint32), ("transported_last_quarter", ctypes.c_uint32),
        ("production_last_year", ctypes.c_uint32), ("transported_last_year", ctypes.c_uint32),
        ("production_history", ctypes.c_uint32 * 24),
        ("transported_history", ctypes.c_uint32 * 24),
        ("production_quarter_history", ctypes.c_uint32 * 24),
        ("transported_quarter_history", ctypes.c_uint32 * 24),
        ("production_year_history", ctypes.c_uint32 * 24),
        ("transported_year_history", ctypes.c_uint32 * 24),
        ("cargo_name", ctypes.c_char * 64),
    ]


class TownCargoGoalRecord(ctypes.Structure):
    _fields_ = [
        ("effect", ctypes.c_uint8), ("cargo_type", ctypes.c_uint8),
        ("flags", ctypes.c_uint8), ("reserved", ctypes.c_uint8),
        ("delivered_last_month", ctypes.c_uint32), ("goal", ctypes.c_uint32),
        ("cargo_name", ctypes.c_char * 64),
    ]


class TownCompanyRatingRecord(ctypes.Structure):
    _fields_ = [
        ("company_id", ctypes.c_uint8), ("flags", ctypes.c_uint8),
        ("rating", ctypes.c_int16),
        ("company_name", ctypes.c_char * 64), ("rating_label", ctypes.c_char * 64),
    ]


class TownActionRecord(ctypes.Structure):
    _fields_ = [
        ("action", ctypes.c_uint8), ("flags", ctypes.c_uint8),
        ("reserved", ctypes.c_uint16), ("reserved2", ctypes.c_uint32),
        ("cost", ctypes.c_int64),
        ("name", ctypes.c_char * 96), ("description", ctypes.c_char * 256),
    ]


class VehicleServiceRecord(ctypes.Structure):
    _fields_ = [
        ("valid", ctypes.c_uint32),
        ("vehicle_id", ctypes.c_uint32),
        ("interval", ctypes.c_uint32),
        ("company_default", ctypes.c_uint32),
        ("flags", ctypes.c_uint16),
        ("reserved", ctypes.c_uint16),
        ("min_interval", ctypes.c_uint32),
        ("max_interval", ctypes.c_uint32),
        ("step", ctypes.c_uint32),
        ("ctrl_step", ctypes.c_uint32),
        ("display_label", ctypes.c_char * 160),
        ("mode_labels", (ctypes.c_char * 32) * 3),
    ]


class TownDetailRecord(ctypes.Structure):
    _fields_ = [
        ("valid", ctypes.c_uint32), ("town_id", ctypes.c_uint32),
        ("tile_x", ctypes.c_int32), ("tile_y", ctypes.c_int32),
        ("population", ctypes.c_uint32), ("num_houses", ctypes.c_uint32),
        ("growth_rate", ctypes.c_uint16), ("grow_counter", ctypes.c_uint16),
        ("growth_days", ctypes.c_uint32),
        ("flags", ctypes.c_uint16), ("noise_reached", ctypes.c_uint16), ("max_noise", ctypes.c_uint16),
        ("fund_buildings_months", ctypes.c_uint8), ("road_build_months", ctypes.c_uint8),
        ("exclusive_company", ctypes.c_uint8), ("exclusive_counter", ctypes.c_uint8),
        ("local_unwanted_months", ctypes.c_uint8), ("layout", ctypes.c_uint8),
        ("local_rating", ctypes.c_int16), ("reserved", ctypes.c_uint16),
        ("name", ctypes.c_char * 96), ("local_rating_label", ctypes.c_char * 64),
        ("supplied_count", ctypes.c_uint32), ("supplied", TownSuppliedCargoRecord * 16),
        ("goal_count", ctypes.c_uint32), ("goals", TownCargoGoalRecord * 8),
        ("rating_count", ctypes.c_uint32), ("ratings", TownCompanyRatingRecord * 16),
        ("action_count", ctypes.c_uint32), ("actions", TownActionRecord * 8),
        ("history_capture_calendar_year", ctypes.c_int32),
        ("history_capture_economy_year", ctypes.c_int32),
        ("history_capture_calendar_month", ctypes.c_uint8),
        ("history_capture_economy_month", ctypes.c_uint8),
        ("history_capture_reserved", ctypes.c_uint8 * 2),
    ]


class IndustryProducedCargoRecord(ctypes.Structure):
    _fields_ = [
        ("cargo_type", ctypes.c_uint8), ("rate", ctypes.c_uint8),
        ("pct_transported_last_month", ctypes.c_uint8), ("history_count", ctypes.c_uint8),
        ("history_quarter_count", ctypes.c_uint8), ("history_year_count", ctypes.c_uint8),
        ("legend_r", ctypes.c_uint8), ("legend_g", ctypes.c_uint8),
        ("legend_b", ctypes.c_uint8), ("legend_a", ctypes.c_uint8),
        ("history_month_valid_mask", ctypes.c_uint32),
        ("history_quarter_valid_mask", ctypes.c_uint32), ("history_year_valid_mask", ctypes.c_uint32),
        ("waiting", ctypes.c_uint16),
        ("production_last_month", ctypes.c_uint16), ("transported_last_month", ctypes.c_uint16),
        ("production_this_month", ctypes.c_uint16), ("transported_this_month", ctypes.c_uint16),
        ("production_last_quarter", ctypes.c_uint32), ("transported_last_quarter", ctypes.c_uint32),
        ("production_last_year", ctypes.c_uint32), ("transported_last_year", ctypes.c_uint32),
        ("production_history", ctypes.c_uint32 * 24),
        ("transported_history", ctypes.c_uint32 * 24),
        ("production_quarter_history", ctypes.c_uint32 * 24),
        ("transported_quarter_history", ctypes.c_uint32 * 24),
        ("production_year_history", ctypes.c_uint32 * 24),
        ("transported_year_history", ctypes.c_uint32 * 24),
        ("cargo_name", ctypes.c_char * 64),
    ]


class IndustryAcceptedCargoRecord(ctypes.Structure):
    _fields_ = [
        ("cargo_type", ctypes.c_uint8), ("flags", ctypes.c_uint8),
        ("waiting", ctypes.c_uint16),
        ("accepted_last_month", ctypes.c_uint16), ("accepted_this_month", ctypes.c_uint16),
        ("cargo_name", ctypes.c_char * 64),
    ]


class IndustryDetailRecord(ctypes.Structure):
    _fields_ = [
        ("valid", ctypes.c_uint32), ("industry_id", ctypes.c_uint32), ("town_id", ctypes.c_uint32),
        ("tile_x", ctypes.c_int32), ("tile_y", ctypes.c_int32),
        ("centre_tile_x", ctypes.c_int32), ("centre_tile_y", ctypes.c_int32),
        ("width", ctypes.c_uint16), ("height", ctypes.c_uint16),
        ("industry_type", ctypes.c_uint8), ("prod_level", ctypes.c_uint8),
        ("ctlflags", ctypes.c_uint8), ("owner", ctypes.c_uint8),
        ("founder", ctypes.c_uint8), ("exclusive_supplier", ctypes.c_uint8),
        ("exclusive_consumer", ctypes.c_uint8), ("reserved_byte", ctypes.c_uint8),
        ("flags", ctypes.c_uint16), ("prod_level_pct", ctypes.c_uint16),
        ("name", ctypes.c_char * 96), ("type_name", ctypes.c_char * 128), ("town_name", ctypes.c_char * 96),
        ("produced_count", ctypes.c_uint32), ("produced", IndustryProducedCargoRecord * 16),
        ("accepted_count", ctypes.c_uint32), ("accepted", IndustryAcceptedCargoRecord * 16),
        ("reserved_tail", ctypes.c_uint32),
        ("history_capture_calendar_year", ctypes.c_int32),
        ("history_capture_economy_year", ctypes.c_int32),
        ("history_capture_calendar_month", ctypes.c_uint8),
        ("history_capture_economy_month", ctypes.c_uint8),
        ("history_capture_reserved", ctypes.c_uint8 * 2),
    ]


class MultiplayerStatusRecord(ctypes.Structure):
    _fields_ = [
        ("state", ctypes.c_uint32), ("error", ctypes.c_uint32),
        ("waiting_clients", ctypes.c_uint32), ("bytes_received", ctypes.c_uint32),
        ("bytes_total", ctypes.c_uint32), ("attempt_id", ctypes.c_uint32),
    ]


class MultiplayerServerRecord(ctypes.Structure):
    _fields_ = [
        ("status", ctypes.c_uint32), ("flags", ctypes.c_uint32),
        ("map_width", ctypes.c_uint16), ("map_height", ctypes.c_uint16),
        ("clients_on", ctypes.c_uint8), ("clients_max", ctypes.c_uint8),
        ("companies_on", ctypes.c_uint8), ("companies_max", ctypes.c_uint8),
        ("spectators_on", ctypes.c_uint8), ("landscape", ctypes.c_uint8),
        ("reserved", ctypes.c_uint16),
        ("address", ctypes.c_char * 128), ("server_name", ctypes.c_char * 128),
        ("revision", ctypes.c_char * 48), ("calendar_date", ctypes.c_int32),
        ("ticks_playing", ctypes.c_uint64),
    ]


if ctypes.sizeof(MultiplayerServerRecord) != 336:
    raise RuntimeError(f"Python MultiplayerServerRecord ABI mismatch: {ctypes.sizeof(MultiplayerServerRecord)} != 336")


class MultiplayerCompanyRecord(ctypes.Structure):
    _fields_ = [
        ("flags", ctypes.c_uint32), ("client_count", ctypes.c_uint16),
        ("company_id", ctypes.c_uint8), ("reserved", ctypes.c_uint8),
        ("name", ctypes.c_char * 128), ("president_name", ctypes.c_char * 96),
    ]


class MultiplayerClientRecord(ctypes.Structure):
    _fields_ = [
        ("client_id", ctypes.c_uint32), ("flags", ctypes.c_uint32),
        ("company_id", ctypes.c_uint8), ("reserved", ctypes.c_uint8 * 3),
        ("client_name", ctypes.c_char * 25),
    ]


class MultiplayerChatRecord(ctypes.Structure):
    _fields_ = [
        ("sequence", ctypes.c_uint32), ("colour", ctypes.c_uint32),
        ("duration_seconds", ctypes.c_uint32), ("message", ctypes.c_char * 900),
    ]


class MultiplayerHostConfigRecord(ctypes.Structure):
    _fields_ = [("visibility", ctypes.c_uint32), ("max_clients", ctypes.c_uint32),
                ("max_companies", ctypes.c_uint32), ("server_name", ctypes.c_char * 80)]


class ScriptRecord(ctypes.Structure):
    _fields_ = [
        ("version", ctypes.c_int32), ("selected", ctypes.c_uint8), ("reserved", ctypes.c_uint8 * 3),
        ("name", ctypes.c_char * 128), ("author", ctypes.c_char * 128), ("description", ctypes.c_char * 256),
    ]


class ScriptSettingRecord(ctypes.Structure):
    _fields_ = [
        ("value", ctypes.c_int32), ("default_value", ctypes.c_int32), ("minimum", ctypes.c_int32),
        ("maximum", ctypes.c_int32), ("step", ctypes.c_int32), ("flags", ctypes.c_uint8),
        ("reserved", ctypes.c_uint8 * 3), ("name", ctypes.c_char * 128), ("description", ctypes.c_char * 256),
    ]


assert ctypes.sizeof(MultiplayerCompanyRecord) == 232
assert ctypes.sizeof(MultiplayerClientRecord) == 40
assert ctypes.sizeof(MultiplayerChatRecord) == 912


MULTIPLAYER_DISCONNECTED = 0
MULTIPLAYER_CONNECTING = 1
MULTIPLAYER_CONNECTED = 7
MULTIPLAYER_FAILED = 8
MULTIPLAYER_PASSWORD_REQUIRED = 9
MULTIPLAYER_ERROR_NONE = 0
MULTIPLAYER_SERVER_FLAG_MASK = 0x1F
MULTIPLAYER_SERVER_STATUS_MAX = 4
MULTIPLAYER_SERVER_SEARCH_STATE_MAX = 3


for _cls, _expected in (
    (TownSuppliedCargoRecord, 696),
    (TownCargoGoalRecord, 76),
    (TownCompanyRatingRecord, 132),
    (TownActionRecord, 368),
    (TownDetailRecord, 17040),
    (IndustryProducedCargoRecord, 692),
    (IndustryAcceptedCargoRecord, 72),
    (IndustryDetailRecord, 12612),
):
    if ctypes.sizeof(_cls) != _expected:
        raise RuntimeError(f"Python {_cls.__name__} ABI mismatch: {ctypes.sizeof(_cls)} != {_expected}")

MAX_CARGO_HISTORY_MONTHS = 24


def validate_cargo_history_series(row, label: str, scale: str) -> None:
    count_name = "history_count" if scale == "month" else f"history_{scale}_count"
    mask_name = f"history_{scale}_valid_mask"
    production_name = "production_history" if scale == "month" else f"production_{scale}_history"
    transported_name = "transported_history" if scale == "month" else f"transported_{scale}_history"
    count = getattr(row, count_name)
    mask = getattr(row, mask_name)
    production = getattr(row, production_name)
    transported = getattr(row, transported_name)
    mask_limit = (1 << MAX_CARGO_HISTORY_MONTHS) - 1
    if count > MAX_CARGO_HISTORY_MONTHS or mask & ~mask_limit:
        raise RuntimeError(f"{label} {scale} history has invalid count/mask: {count}/{mask:#x}")
    if count != mask.bit_count():
        raise RuntimeError(f"{label} {scale} history count {count} disagrees with validity mask {mask:#x}")
    for index in range(MAX_CARGO_HISTORY_MONTHS):
        if not (mask & (1 << index)) and (production[index] != 0 or transported[index] != 0):
            raise RuntimeError(f"{label} {scale} history has data in invalid slot {index}")
    newest_bit = 1 << (MAX_CARGO_HISTORY_MONTHS - 1)
    if mask & newest_bit:
        latest_production = getattr(row, f"production_last_{scale}")
        latest_transported = getattr(row, f"transported_last_{scale}")
        if (production[MAX_CARGO_HISTORY_MONTHS - 1] != latest_production or
                transported[MAX_CARGO_HISTORY_MONTHS - 1] != latest_transported):
            raise RuntimeError(f"{label} newest {scale} sample disagrees with native latest-period totals")


def validate_cargo_history_rollups(row, label: str, economy_month: int) -> None:
    monthly_production = row.production_history
    monthly_transported = row.transported_history
    quarter_production = row.production_quarter_history
    quarter_transported = row.transported_quarter_history
    year_production = row.production_year_history
    year_transported = row.transported_year_history
    newest = MAX_CARGO_HISTORY_MONTHS - 1

    # OpenTTD's GetHistory(HISTORY_QUARTER) averages three monthly values,
    # aligned by the native economy month.
    quarter_start_age = economy_month % 3
    quarter_month_indices = [newest - quarter_start_age - i for i in range(3)]
    if row.history_quarter_valid_mask & (1 << newest):
        expected_production = sum(monthly_production[i] for i in quarter_month_indices) // 3
        expected_transported = sum(monthly_transported[i] for i in quarter_month_indices) // 3
        if quarter_production[newest] != expected_production or quarter_transported[newest] != expected_transported:
            raise RuntimeError(f"{label} latest quarter does not match OpenTTD's monthly-history average")

    # OpenTTD's GetHistory(HISTORY_YEAR) averages four quarter values,
    # aligned by the native economy quarter.
    year_start_age = (economy_month // 3) % 4
    year_quarter_indices = [newest - year_start_age - i for i in range(4)]
    if row.history_year_valid_mask & (1 << newest):
        expected_production = sum(quarter_production[i] for i in year_quarter_indices) // 4
        expected_transported = sum(quarter_transported[i] for i in year_quarter_indices) // 4
        if year_production[newest] != expected_production or year_transported[newest] != expected_transported:
            raise RuntimeError(f"{label} latest year does not match OpenTTD's quarterly-history average")


def verify_cargo_history_validator_fixtures() -> None:
    row = IndustryProducedCargoRecord()
    row.history_count = 3
    row.history_month_valid_mask = sum(1 << i for i in (20, 21, 22))
    row.history_quarter_count = 4
    row.history_quarter_valid_mask = sum(1 << i for i in (20, 21, 22, 23))
    row.history_year_count = 1
    row.history_year_valid_mask = 1 << 23
    for index, value in ((20, 30), (21, 40), (22, 50)):
        row.production_history[index] = value
        row.transported_history[index] = value // 2
    for index, value in ((20, 10), (21, 20), (22, 30), (23, 40)):
        row.production_quarter_history[index] = value
        row.transported_quarter_history[index] = value // 2
    row.production_quarter_history[23] = 40
    row.transported_quarter_history[23] = 20
    row.production_last_quarter = 40
    row.transported_last_quarter = 20
    row.production_year_history[23] = 25
    row.transported_year_history[23] = 12
    row.production_last_year = 25
    row.transported_last_year = 12

    validate_cargo_history_series(row, "fixture cargo", "month")
    validate_cargo_history_series(row, "fixture cargo", "quarter")
    validate_cargo_history_series(row, "fixture cargo", "year")
    validate_cargo_history_rollups(row, "fixture cargo", 1)

    row.production_quarter_history[23] += 1
    try:
        validate_cargo_history_rollups(row, "fixture cargo", 1)
    except RuntimeError:
        pass
    else:
        raise RuntimeError("Cargo-history fixture failed to detect an incorrect quarterly aggregate")
    row.production_quarter_history[23] -= 1

    row.production_year_history[23] += 1
    try:
        validate_cargo_history_rollups(row, "fixture cargo", 1)
    except RuntimeError:
        pass
    else:
        raise RuntimeError("Cargo-history fixture failed to detect an incorrect yearly aggregate")
    row.production_year_history[23] -= 1

    row.production_history[19] = 1
    try:
        validate_cargo_history_series(row, "fixture cargo", "month")
    except RuntimeError:
        pass
    else:
        raise RuntimeError("Cargo-history fixture failed to detect data in an invalid history gap")


def validate_history_capture_date(detail, label: str) -> None:
    if (detail.history_capture_calendar_year < 0 or detail.history_capture_economy_year < 0 or
            not 0 <= detail.history_capture_calendar_month < 12 or
            not 0 <= detail.history_capture_economy_month < 12):
        raise RuntimeError(
            f"{label} has invalid history capture calendar/economy date "
            f"{detail.history_capture_calendar_year}/{detail.history_capture_calendar_month}, "
            f"{detail.history_capture_economy_year}/{detail.history_capture_economy_month}"
        )
    if any(detail.history_capture_reserved):
        raise RuntimeError(f"{label} history capture reserved bytes must be zero")


class MapSignRecord(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_uint32), ("x", ctypes.c_int32), ("y", ctypes.c_int32), ("z", ctypes.c_int32),
        ("owner", ctypes.c_uint8), ("colour", ctypes.c_uint8), ("flags", ctypes.c_uint8),
        ("reserved", ctypes.c_uint8), ("name", ctypes.c_char * 128),
    ]


class NativeLabelColourRecord(ctypes.Structure):
    _fields_ = [("frame_rgba", ctypes.c_uint32), ("text_rgba", ctypes.c_uint32)]


class NativeSignPresentationRecord(ctypes.Structure):
    _fields_ = [
        ("display_options", ctypes.c_uint8), ("facility_display_options", ctypes.c_uint8),
        ("reserved", ctypes.c_uint8 * 2), ("company_colours", NativeLabelColourRecord * 15),
        ("neutral_colour", NativeLabelColourRecord),
    ]


class WaypointDetailRecord(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_uint32), ("parent_id", ctypes.c_uint32),
        ("anchor_x", ctypes.c_int32), ("anchor_y", ctypes.c_int32),
        ("center_x", ctypes.c_int32), ("center_y", ctypes.c_int32),
        ("station_type", ctypes.c_uint8), ("vehicle_type", ctypes.c_uint8),
        ("owner", ctypes.c_uint8), ("facilities", ctypes.c_uint8), ("flags", ctypes.c_uint8),
        ("reserved", ctypes.c_uint8 * 3), ("name", ctypes.c_char * 96),
    ]


class BridgeCandidateRecord(ctypes.Structure):
    _fields_ = [
        ("cost", ctypes.c_int64), ("speed", ctypes.c_uint16), ("bridge_type", ctypes.c_uint8),
        ("flags", ctypes.c_uint8), ("reserved", ctypes.c_uint8 * 4),
        ("name", ctypes.c_char * 96), ("display_text", ctypes.c_char * 160),
    ]


class SharedState(ctypes.Structure):
    _fields_ = [
        ("magic", ctypes.c_uint32), ("version", ctypes.c_uint32),
        ("request_sequence", ctypes.c_int32), ("response_sequence", ctypes.c_int32),
        ("status", ctypes.c_uint32), ("request_kind", ctypes.c_uint32),
        ("script_count", ctypes.c_uint32), ("script_offset", ctypes.c_uint32),
        ("script_total_count", ctypes.c_uint32), ("script_settings_count", ctypes.c_uint32),
        ("script_settings_offset", ctypes.c_uint32), ("script_settings_total_count", ctypes.c_uint32),
        ("script_selected_version", ctypes.c_uint32), ("script_kind", ctypes.c_uint8),
        ("script_slot", ctypes.c_uint8), ("script_reserved", ctypes.c_uint16),
        ("scripts", ScriptRecord * 64), ("script_settings", ScriptSettingRecord * 64),
        ("command_result", ctypes.c_uint32), ("command_cost", ctypes.c_int64),
        ("command_error", ctypes.c_uint32), ("command_extra_error", ctypes.c_uint32),
        ("map_width", ctypes.c_uint32), ("map_height", ctypes.c_uint32),
        ("request_x", ctypes.c_int32), ("request_y", ctypes.c_int32),
        ("request_width", ctypes.c_uint32), ("request_height", ctypes.c_uint32),
        ("request_argument", ctypes.c_uint32), ("request_station_id", ctypes.c_uint32),
        ("request_game_option_name", ctypes.c_char * 96),
        ("request_network_client_name", ctypes.c_char * 25), ("tile_count", ctypes.c_uint32),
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
        ("request_filename", ctypes.c_char * 2048), ("request_file_directory", ctypes.c_char * 2048),
        ("load_check_file_type", ctypes.c_uint32), ("load_check_valid", ctypes.c_uint32),
        ("load_check_checkable", ctypes.c_uint32), ("load_check_allowed", ctypes.c_uint32),
        ("load_check_map_width", ctypes.c_uint32), ("load_check_map_height", ctypes.c_uint32),
        ("load_check_starting_year", ctypes.c_int32), ("load_check_landscape", ctypes.c_uint8),
        ("load_check_grf_compatibility", ctypes.c_uint8), ("load_check_grf_count", ctypes.c_uint16),
        ("load_check_name", ctypes.c_char * 2048), ("load_check_directory", ctypes.c_char * 2048),
        ("load_check_error", ctypes.c_char * 512),
        ("savegame_count", ctypes.c_uint32), ("savegame_offset", ctypes.c_uint32),
        ("savegame_total_count", ctypes.c_uint32), ("savegame_directory", ctypes.c_char * 2048),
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
        ("autoreplace_candidate_from_engine", ctypes.c_uint32),
        ("autoreplace_candidate_count", ctypes.c_uint32), ("autoreplace_candidates_truncated", ctypes.c_uint32),
        ("autoreplace_candidates", ctypes.c_uint16 * 4096),
        ("autoreplace_candidate_source_name", ctypes.c_char * 128),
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
        ("native_game_option_string_count", ctypes.c_uint32),
        ("native_game_option_string_total_count", ctypes.c_uint32),
        ("native_game_option_strings_truncated", ctypes.c_uint32),
        ("native_game_option_strings", GameOptionStringRecord * 16),
        ("scenario_preview_valid", ctypes.c_uint32),
        ("scenario_preview_checkable", ctypes.c_uint32),
        ("scenario_preview_map_width", ctypes.c_uint32),
        ("scenario_preview_map_height", ctypes.c_uint32),
        ("scenario_preview_starting_year", ctypes.c_int32),
        ("scenario_preview_landscape", ctypes.c_uint8),
        ("scenario_preview_grf_compatibility", ctypes.c_uint8),
        ("scenario_preview_grf_count", ctypes.c_uint16),
        ("scenario_preview_error", ctypes.c_char * 512),
        ("object_spec_count", ctypes.c_uint32), ("object_spec_total_count", ctypes.c_uint32),
        ("object_specs_truncated", ctypes.c_uint32),
        ("object_specs", ObjectSpecRecord * 1024),
        ("object_spec_offset", ctypes.c_uint32),
        ("object_spec_available_count", ctypes.c_uint32),
        ("newgrf_count", ctypes.c_uint32), ("newgrf_total_count", ctypes.c_uint32),
        ("newgrf_offset", ctypes.c_uint32), ("newgrf_truncated", ctypes.c_uint32),
        ("newgrf_catalog_kind", ctypes.c_uint32), ("newgrfs", NewGRFRecord * 128),
        ("newgrf_parameter_count", ctypes.c_uint32), ("newgrf_parameter_total_count", ctypes.c_uint32),
        ("newgrf_parameter_offset", ctypes.c_uint32), ("newgrf_parameter_truncated", ctypes.c_uint32),
        ("newgrf_parameter_catalog_index", ctypes.c_uint32), ("newgrf_parameter_flags", ctypes.c_uint32),
        ("newgrf_parameters", NewGRFParameterRecord * 128),
        ("newgrf_content_state", ctypes.c_uint32), ("newgrf_content_count", ctypes.c_uint32),
        ("newgrf_content_total_count", ctypes.c_uint32), ("newgrf_content_offset", ctypes.c_uint32),
        ("newgrf_content_truncated", ctypes.c_uint32),
        ("newgrf_content_download_total_files", ctypes.c_uint32),
        ("newgrf_content_download_completed_files", ctypes.c_uint32),
        ("newgrf_content_download_total_bytes", ctypes.c_uint64),
        ("newgrf_content_downloaded_bytes", ctypes.c_uint64),
        ("newgrf_content", NewGRFContentRecord * 128),
        ("subsidy_count", ctypes.c_uint32), ("subsidy_total_count", ctypes.c_uint32),
        ("subsidies_truncated", ctypes.c_uint32), ("subsidies", SubsidyRecord * 256),
        ("native_company_name", ctypes.c_char * 128),
        ("native_president_name", ctypes.c_char * 128),
        ("town_detail", TownDetailRecord),
        ("industry_detail", IndustryDetailRecord),
        ("multiplayer", MultiplayerStatusRecord),
        ("multiplayer_server_state", ctypes.c_uint32),
        ("multiplayer_server_source", ctypes.c_uint32),
        ("multiplayer_server_generation", ctypes.c_uint32),
        ("multiplayer_server_count", ctypes.c_uint32),
        ("multiplayer_server_total_count", ctypes.c_uint32),
        ("multiplayer_server_offset", ctypes.c_uint32),
        ("multiplayer_servers_truncated", ctypes.c_uint32),
        ("multiplayer_servers", MultiplayerServerRecord * 64),
        ("multiplayer_local_client_id", ctypes.c_uint32),
        ("multiplayer_company_count", ctypes.c_uint32),
        ("multiplayer_client_count", ctypes.c_uint32),
        ("multiplayer_chat_count", ctypes.c_uint32),
        ("multiplayer_chat_next_sequence", ctypes.c_uint32),
        ("multiplayer_can_create_company", ctypes.c_uint8),
        ("multiplayer_reserved", ctypes.c_uint8 * 3),
        ("multiplayer_companies", MultiplayerCompanyRecord * 15),
        ("multiplayer_clients", MultiplayerClientRecord * 256),
        ("multiplayer_chat", MultiplayerChatRecord * 64),
        ("request_multiplayer_chat", ctypes.c_char * 900),
        ("multiplayer_is_server", ctypes.c_uint8), ("multiplayer_host_state", ctypes.c_uint8),
        ("multiplayer_host_code_state", ctypes.c_uint8), ("multiplayer_host_visibility", ctypes.c_uint8),
        ("multiplayer_host_invite_code", ctypes.c_char * 64), ("multiplayer_host_error", ctypes.c_char * 128),
        ("request_host_config", MultiplayerHostConfigRecord),
        ("request_host_password", ctypes.c_char * 33),
        ("request_expected_map_generation", ctypes.c_uint32),
        ("sign_revision", ctypes.c_uint32), ("sign_count", ctypes.c_uint32),
        ("sign_next_cursor", ctypes.c_uint32), ("command_sign_id", ctypes.c_uint32),
        ("signs", MapSignRecord * 512),
        ("native_sign_presentation", NativeSignPresentationRecord),
        ("waypoint_detail", WaypointDetailRecord),
        ("waypoint_vehicle_total_count", ctypes.c_uint32),
        ("waypoint_vehicle_count", ctypes.c_uint32),
        ("waypoint_vehicle_offset", ctypes.c_uint32),
        ("waypoint_vehicles", VehicleRecord * 256),
        ("waypoint_vehicle_revision", ctypes.c_uint32),
        ("bridge_candidate_count", ctypes.c_uint32), ("bridge_candidate_reserved", ctypes.c_uint32),
        ("bridge_candidates", BridgeCandidateRecord * 13),
        ("vehicle_service", VehicleServiceRecord),
    ]


if ctypes.sizeof(SharedState) != 31679904:
    raise RuntimeError(f"Python SharedState ABI mismatch: {ctypes.sizeof(SharedState)} != {31679904}")
if (ctypes.sizeof(BridgeCandidateRecord), SharedState.bridge_candidate_count.offset,
    SharedState.bridge_candidates.offset) != (272, 31676064, 31676072):
    raise RuntimeError("Python bridge chooser layout differs from the native ABI")
if (ctypes.sizeof(VehicleServiceRecord), SharedState.vehicle_service.offset,
    VehicleServiceRecord.display_label.offset, VehicleServiceRecord.mode_labels.offset
) != (292, 31679608, 36, 196):
    raise RuntimeError("Python vehicle service layout differs from the native ABI")
if ctypes.sizeof(MapSignRecord) != 148 or SharedState.signs.offset != 31573388:
    raise RuntimeError("Python map sign directory differs from the native ABI")
if (ctypes.sizeof(NativeSignPresentationRecord), ctypes.sizeof(WaypointDetailRecord),
    SharedState.native_sign_presentation.offset, SharedState.waypoint_detail.offset,
    SharedState.waypoint_vehicles.offset, SharedState.waypoint_vehicle_revision.offset
) != (132, 128, 31649164, 31649296, 31649436, 31676060):
    raise RuntimeError("Python viewport sign presentation or waypoint offsets differ from the native ABI")
if SharedState.request_expected_map_generation.offset != 31573368:
    raise RuntimeError(
        f"Python expected-map-generation request offset is {SharedState.request_expected_map_generation.offset}, "
        "expected 31573368"
    )


def validate_multiplayer_lobby_snapshot(state: SharedState) -> None:
    if (state.multiplayer_host_state > 3 or state.multiplayer_host_code_state > 3 or
            state.multiplayer_host_visibility > 2 or state.multiplayer_company_count > 15 or state.multiplayer_client_count > 256 or
            state.multiplayer_chat_count > 64 or state.multiplayer_can_create_company not in (0, 1) or
            state.multiplayer_is_server not in (0, 1)):
        raise RuntimeError(
            "OpenTTD published invalid multiplayer roster bounds: "
            f"companies={state.multiplayer_company_count}, clients={state.multiplayer_client_count}, "
            f"chat={state.multiplayer_chat_count}, can_create={state.multiplayer_can_create_company}"
        )
    seen_client_ids: set[int] = set()
    for index in range(state.multiplayer_company_count):
        row = state.multiplayer_companies[index]
        if row.company_id >= 15 or row.flags & ~0x3:
            raise RuntimeError(f"OpenTTD published invalid multiplayer company row {index}")
        for field_name, width in (("name", 128), ("president_name", 96)):
            offset = getattr(MultiplayerCompanyRecord, field_name).offset
            if b"\0" not in ctypes.string_at(ctypes.addressof(row) + offset, width):
                raise RuntimeError(f"Multiplayer company row {index} {field_name} is not terminated")
    for index in range(state.multiplayer_client_count):
        row = state.multiplayer_clients[index]
        if row.client_id == 0 or row.client_id in seen_client_ids or row.flags & ~0xF:
            raise RuntimeError(f"OpenTTD published invalid multiplayer client row {index}")
        if row.company_id != 0xFF and row.company_id >= 15:
            raise RuntimeError(f"Multiplayer client row {index} has invalid company id {row.company_id}")
        seen_client_ids.add(row.client_id)
        offset = MultiplayerClientRecord.client_name.offset
        if b"\0" not in ctypes.string_at(ctypes.addressof(row) + offset, 25):
            raise RuntimeError(f"Multiplayer client row {index} name is not terminated")
    previous_sequence = 0
    for index in range(state.multiplayer_chat_count):
        row = state.multiplayer_chat[index]
        if row.sequence == 0 or (previous_sequence and row.sequence != previous_sequence + 1):
            raise RuntimeError(f"OpenTTD published invalid multiplayer chat sequence at row {index}")
        offset = MultiplayerChatRecord.message.offset
        if b"\0" not in ctypes.string_at(ctypes.addressof(row) + offset, 900):
            raise RuntimeError(f"Multiplayer chat row {index} message is not terminated")
        previous_sequence = row.sequence


MAPPING_NAME = "Local\\TTD3D.OpenTTD.16.0-RC2.v170.CommandParity1"
REQUEST_MUTEX_NAME = "Local\\TTD3D.OpenTTD.16.0-RC2.v170.CommandParity1.RequestMutex"
SERVER_MUTEX_NAME = "Local\\TTD3D.OpenTTD.16.0-RC2.v170.CommandParity1.ServerMutex"
FILE_MAP_ALL_ACCESS = 0xF001F
EXPECTED_MAGIC = 0x33445454
EXPECTED_VERSION = 170
QUERY_VEHICLE_SERVICE = 143
CHANGE_VEHICLE_SERVICE = 144
VEHICLE_SERVICE_READY = 27
VEHICLE_SERVICE_CONTEXT_CHANGED = 0xFFFFFFF8
SERVICE_CUSTOM = 1 << 0
SERVICE_PERCENT = 1 << 1
SERVICE_CAN_SELECT_MODE = 1 << 2
SERVICE_WALLCLOCK = 1 << 3
SERVICE_PRIMARY = 1 << 4
SERVICE_CAN_ADJUST = 1 << 5
SERVICE_COMPANY_PERCENT = 1 << 6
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
RAIL_STATION_MAP_CHANGED = 0xFFFFFFFA
BRIDGE_MAP_CHANGED = 0xFFFFFFF9


def main() -> int:
    verify_cargo_history_validator_fixtures()
    print("PASS: cargo-history validator fixtures cover invalid gaps and quarterly/yearly rollup failures")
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
    parser.add_argument("--station-waypoint-labels-only", action="store_true",
                        help="Verify native station and waypoint labels, viewport options, waypoint details, rename and ghosts.")
    parser.add_argument("--bridge-chooser-only", action="store_true",
                        help="Verify native bridge candidates, selected builds and map generation fences.")
    parser.add_argument("--bridge-road-autoconnect-only", action="store_true",
                        help="Verify native bridge approach road/tram selection and separate construction costs.")
    parser.add_argument("--bridge-road-autoconnect-network-only", action="store_true",
                        help="Verify hosted bridge completion and rejection of a competitor's tram approach.")
    parser.add_argument("--waypoint-fixture-save", type=Path,
                        help="Write a temporary waypoint fixture save in singleplayer or load it in dedicated mode.")
    parser.add_argument("--map-signs-only", action="store_true",
                        help="Verify native map sign readback, commands, and map and list fences.")
    parser.add_argument("--catenary-only", action="store_true",
                        help="Verify native electrified rail and tram wire routes and the electrification setting.")
    parser.add_argument("--town-industry-only", action="store_true", help="Run only native town/industry detail, Local Authority quote/action round trip, and state-restoration checks.")
    parser.add_argument("--skip-town-industry-management", action="store_true", help="Skip the town/industry management fixture while running the rest of the single-player smoke (use only when the generated map has no town-owned road fixture).")
    parser.add_argument("--intro-startup", action="store_true", help="Test native intro/menu startup and transitions; requires --new-game-only.")
    parser.add_argument("--script-setup-only", action="store_true", help="Run only the focused AI/GameScript catalog, selection, setting and validation fixture; requires --new-game-only --intro-startup.")
    parser.add_argument("--multiplayer-join", metavar="ADDRESS", help="Join an already-running OpenTTD server from intro mode and verify native network/map state.")
    parser.add_argument("--multiplayer-password", default="", help="Optional password for --multiplayer-join.")
    parser.add_argument("--multiplayer-client-name", default="TTD3D conformance", help="Native client name for --multiplayer-join.")
    parser.add_argument("--multiplayer-spectator", action="store_true", help="Join the --multiplayer-join server as a spectator.")
    parser.add_argument("--multiplayer-expect-failure", action="store_true", help="Verify an unsuccessful password/server join never reaches networked map state.")
    parser.add_argument("--multiplayer-lobby-actions", action="store_true", help="On a disposable server, test roster publication, native company creation/spectating, and broadcast chat after joining as spectator.")
    parser.add_argument("--multiplayer-host-fixture", action="store_true", help="Verify generated-world host start/stop and client/admin listener-failure cleanup through the bridge.")
    parser.add_argument("--vehicle-service-only", choices=("calendar", "wallclock", "hosted"),
                        help="Verify native vehicle servicing in a focused local, saved dedicated, or hosted fixture.")
    parser.add_argument("--vehicle-service-fixture-save", type=Path,
                        help="Write a service fixture world in single player or load it in dedicated mode.")
    parser.add_argument("--native-command-errors-only", action="store_true",
                        help="Check localized native ownership and ordinary command errors on a disposable LAN host.")
    parser.add_argument("--multiplayer-dedicated-host-check", action="store_true", help="Verify dedicated OpenTTD authority rejects a local host request without advertising a hosted client server.")
    parser.add_argument("--multiplayer-wagon-fixture", action="store_true", help="Test wagon purchase and coupling on a disposable real multiplayer server.")
    parser.add_argument("--multiplayer-lobby-fixture", action="store_true", help="Start a temporary local dedicated OpenTTD server after the bridge-owning client starts, then exercise lobby actions. Requires --new-game-only and --intro-startup.")
    parser.add_argument("--multiplayer-reconnect-fixture", action="store_true", help="Restart a temporary local dedicated server and verify native automatic reconnect preserves one attempt, then verify server shutdown stays Failed.")
    parser.add_argument("--multiplayer-reconnect-cancel-fixture", action="store_true", help="Cancel a scheduled server-reboot reconnect while the bridge reports Connecting; verify it stays Disconnected.")
    parser.add_argument("--multiplayer-password-fixture", action="store_true", help="Run the disposable lobby fixture with a password-protected server; verify wrong-password failure, retry, and correct in-place challenge response.")
    discovery = parser.add_mutually_exclusive_group()
    discovery.add_argument("--multiplayer-discovery-only", action="store_true", help="Exercise native LAN server discovery and bounded server-list paging; requires --intro-startup.")
    discovery.add_argument("--multiplayer-internet-discovery-only", action="store_true", help="Exercise native Internet server discovery and bounded server-list paging through the public OpenTTD coordinator; requires --intro-startup.")
    parser.add_argument("--online-content-only", action="store_true", help="Exercise native BaNaNaS NewGRF listing, selection, and temporary download; requires --intro-startup.")
    parser.add_argument("--online-catalog-only", action="store_true", help="Exercise native BaNaNaS listing and selection without downloading; requires --intro-startup.")
    parser.add_argument("--online-download-timeout", type=float, default=180.0, help="Maximum seconds to wait for BaNaNaS download completion in --online-content-only mode.")
    parser.add_argument("--file-catalogs-only", action="store_true", help="Inspect the native savegame, scenario and heightmap file catalogs.")
    parser.add_argument("--scenario-editor-only", action="store_true", help="Verify native scenario catalogs and loading the empty fixture into Scenario Editor without attempting Play Scenario.")
    parser.add_argument(
        "--scenario-order", choices=("editor-to-play", "play-to-editor"), default="editor-to-play",
        help="Choose which native scenario transition order the fixture smoke exercises.",
    )
    parser.add_argument("--level-land-quote-only", action="store_true")
    parser.add_argument("--level-land-legacy-reject", action="store_true")
    args = parser.parse_args()
    if args.vehicle_service_only and any((
        args.intro_startup, args.new_game_only, args.multiplayer_join, args.multiplayer_host_fixture,
        args.multiplayer_lobby_fixture, args.bridge_chooser_only, args.bridge_road_autoconnect_only,
        args.bridge_road_autoconnect_network_only, args.native_command_errors_only, args.map_signs_only,
        args.station_waypoint_labels_only, args.catenary_only, args.file_catalogs_only,
        args.town_industry_only, args.canal_only, args.lock_only, args.timetable_mode,
        args.multiplayer_dedicated_host_check, args.multiplayer_discovery_only,
        args.multiplayer_internet_discovery_only, args.online_content_only, args.online_catalog_only,
        args.scenario_editor_only
    )):
        parser.error("--vehicle-service-only must be the only focused fixture")
    if args.vehicle_service_only == "hosted":
        if args.mode != "singleplayer" or args.vehicle_service_fixture_save is not None:
            parser.error("The hosted service fixture requires single-player launcher mode and no fixture save")
        args.multiplayer_host_fixture = True
        args.intro_startup = True
        args.new_game_only = True

    if args.bridge_road_autoconnect_network_only or args.native_command_errors_only:
        if args.mode != "singleplayer" or all((args.bridge_road_autoconnect_network_only, args.native_command_errors_only)) or any((
            args.multiplayer_join, args.multiplayer_lobby_fixture, args.multiplayer_host_fixture,
            args.bridge_chooser_only, args.bridge_road_autoconnect_only, args.file_catalogs_only,
            args.map_signs_only, args.station_waypoint_labels_only, args.catenary_only,
            args.town_industry_only, args.canal_only, args.lock_only
        )):
            parser.error("Select one focused disposable hosted fixture")
        args.multiplayer_host_fixture = True
        args.intro_startup = True
        args.new_game_only = True
    if args.multiplayer_host_fixture and (not args.new_game_only or not args.intro_startup or args.mode != "singleplayer" or args.multiplayer_join):
        parser.error("--multiplayer-host-fixture requires --new-game-only --intro-startup, singleplayer mode, and no --multiplayer-join")
    if args.multiplayer_dedicated_host_check and (args.mode != "dedicated" or args.intro_startup or args.multiplayer_join):
        parser.error("--multiplayer-dedicated-host-check requires dedicated mode without intro startup or multiplayer join")
    if args.multiplayer_password_fixture:
        if args.multiplayer_password:
            parser.error("--multiplayer-password-fixture must start with an empty client password to exercise the challenge")
        args.multiplayer_lobby_fixture = True
    if args.multiplayer_reconnect_fixture:
        if args.multiplayer_password_fixture or args.multiplayer_reconnect_cancel_fixture:
            parser.error("--multiplayer-reconnect-fixture cannot be combined with password or reconnect-cancel fixtures")
        args.multiplayer_lobby_fixture = True
        args.multiplayer_spectator = True
    if args.multiplayer_reconnect_cancel_fixture:
        if args.multiplayer_password_fixture:
            parser.error("--multiplayer-reconnect-cancel-fixture cannot be combined with --multiplayer-password-fixture")
        args.multiplayer_lobby_fixture = True
        args.multiplayer_spectator = True
    if args.multiplayer_wagon_fixture:
        if args.multiplayer_lobby_fixture or args.multiplayer_join or args.multiplayer_spectator or args.multiplayer_lobby_actions:
            parser.error("--multiplayer-wagon-fixture manages its own private server and company")
        args.multiplayer_lobby_fixture = True
    if args.multiplayer_lobby_fixture:
        if not args.new_game_only or not args.intro_startup or args.mode != "singleplayer" or args.multiplayer_join:
            parser.error("--multiplayer-lobby-fixture requires --new-game-only --intro-startup, singleplayer mode, and no --multiplayer-join")
        args.multiplayer_lobby_actions = not args.multiplayer_wagon_fixture
        args.multiplayer_spectator = not args.multiplayer_wagon_fixture
    if args.intro_startup and (not args.new_game_only or args.mode != "singleplayer"):
        parser.error("--intro-startup requires --new-game-only and --mode singleplayer")
    if args.script_setup_only and not args.intro_startup:
        parser.error("--script-setup-only requires --new-game-only --intro-startup and --mode singleplayer")
    if args.multiplayer_join and not args.intro_startup:
        parser.error("--multiplayer-join requires --intro-startup")
    if args.multiplayer_expect_failure and not args.multiplayer_join:
        parser.error("--multiplayer-expect-failure requires --multiplayer-join")
    if args.multiplayer_lobby_actions and not args.multiplayer_lobby_fixture and (not args.multiplayer_join or not args.multiplayer_spectator):
        parser.error("--multiplayer-lobby-actions requires --multiplayer-join and --multiplayer-spectator")
    if (args.multiplayer_discovery_only or args.multiplayer_internet_discovery_only) and not args.intro_startup:
        parser.error("Multiplayer discovery checks require --intro-startup")
    if (args.online_content_only or args.online_catalog_only) and not args.intro_startup:
        parser.error("online content checks require --intro-startup")
    if args.online_download_timeout <= 0:
        parser.error("--online-download-timeout must be positive")
    if args.scenario_editor_only and (not args.file_catalogs_only or args.mode != "singleplayer"):
        parser.error("--scenario-editor-only requires --file-catalogs-only and --mode singleplayer")
    if args.canal_only and args.mode != "singleplayer":
        parser.error("--canal-only requires --mode singleplayer")
    if args.lock_only and args.mode != "singleplayer":
        parser.error("--lock-only requires --mode singleplayer")
    if args.catenary_only and (args.mode != "singleplayer" or args.intro_startup or
                              args.new_game_only or args.file_catalogs_only or args.lock_only or args.canal_only or
                              args.town_industry_only):
        parser.error("--catenary-only requires an ordinary singleplayer fixture")
    if args.map_signs_only and (args.intro_startup or args.catenary_only or args.new_game_only or
                                args.file_catalogs_only or args.lock_only or args.canal_only or args.town_industry_only):
        parser.error("--map-signs-only requires an ordinary gameplay or dedicated fixture")
    if args.station_waypoint_labels_only and (
        args.intro_startup or args.new_game_only or args.file_catalogs_only or args.lock_only or args.canal_only or
        args.town_industry_only or args.catenary_only or args.map_signs_only or
        (args.mode == "dedicated" and args.waypoint_fixture_save is None)
    ):
        parser.error("--station-waypoint-labels-only requires a gameplay fixture, with a saved fixture in dedicated mode")
    if args.bridge_chooser_only and (
        args.intro_startup or args.new_game_only or args.file_catalogs_only or args.lock_only or
        args.canal_only or args.town_industry_only or args.catenary_only or args.map_signs_only or args.station_waypoint_labels_only
    ):
        parser.error("--bridge-chooser-only requires an ordinary gameplay or dedicated fixture")
    if args.bridge_road_autoconnect_only:
        if args.mode != "singleplayer" or args.bridge_chooser_only or any((
            args.intro_startup, args.new_game_only, args.file_catalogs_only, args.lock_only,
            args.canal_only, args.town_industry_only, args.catenary_only, args.map_signs_only,
            args.station_waypoint_labels_only
        )):
            parser.error("--bridge-road-autoconnect-only requires an ordinary singleplayer fixture")
        args.bridge_chooser_only = True
    service_fixture_save = args.vehicle_service_fixture_save
    if service_fixture_save is not None:
        service_fixture_save = service_fixture_save.resolve()
        if args.vehicle_service_only not in ("calendar", "wallclock") or service_fixture_save.suffix.lower() != ".sav":
            parser.error("--vehicle-service-fixture-save requires a calendar or wallclock service fixture and a .sav path")
        if args.mode == "singleplayer" and (service_fixture_save.exists() or not service_fixture_save.parent.is_dir()):
            parser.error("Service fixture save output must be a new file in an existing directory")
        if args.mode == "dedicated" and not service_fixture_save.is_file():
            parser.error("Dedicated service fixture requires the save produced by the single-player run")
    if args.mode == "dedicated" and args.vehicle_service_only and service_fixture_save is None:
        parser.error("Dedicated service fixture requires --vehicle-service-fixture-save")

    waypoint_fixture_save = args.waypoint_fixture_save
    if waypoint_fixture_save is not None:
        waypoint_fixture_save = waypoint_fixture_save.resolve()
        if not args.station_waypoint_labels_only or waypoint_fixture_save.suffix.lower() != ".sav":
            parser.error("--waypoint-fixture-save requires --station-waypoint-labels-only and a .sav path")
        if args.mode == "singleplayer" and (waypoint_fixture_save.exists() or not waypoint_fixture_save.parent.is_dir()):
            parser.error("Waypoint fixture save output must be a new file in an existing directory")
        if args.mode == "dedicated" and not waypoint_fixture_save.is_file():
            parser.error("Dedicated waypoint fixture requires the save produced by the singleplayer run")
    exe = args.openttd_exe.resolve(strict=True)
    runtime = exe.parent
    if args.multiplayer_wagon_fixture and os.path.normcase(str(exe)) != os.path.normcase(r"D:\Projects\ttd3d\dist\Windows\OpenTTD\openttd.exe"):
        parser.error("--multiplayer-wagon-fixture requires the fixed installed OpenTTD executable")
    instance_token = secrets.token_hex(16) if args.multiplayer_wagon_fixture else None
    mapping_name = MAPPING_NAME + (".Test." + instance_token if instance_token else "")
    request_mutex_name = REQUEST_MUTEX_NAME + (".Test." + instance_token if instance_token else "")
    server_mutex_name = SERVER_MUTEX_NAME + (".Test." + instance_token if instance_token else "")
    child_env = os.environ.copy()
    if instance_token:
        child_env["TTD3D_BRIDGE_INSTANCE"] = instance_token
    for folder in ("lang", "baseset"):
        if not (runtime / folder).is_dir():
            parser.error(f"{runtime} is missing {folder}; stage matching OpenTTD data beside the executable")

    if ctypes.sizeof(TileRecord) != 56 or ctypes.sizeof(VehicleRecord) != 104 or ctypes.sizeof(GroupRecord) != 136 or ctypes.sizeof(AutoReplaceRuleRecord) != 264 or ctypes.sizeof(NativeEntityRecord) != 152 or ctypes.sizeof(StationCargoRecord) != 12 or ctypes.sizeof(VehicleDetailRecord) != 664 or ctypes.sizeof(VehicleOrderRecord) != 32 or ctypes.sizeof(CompanyFinanceYearRecord) != 112 or ctypes.sizeof(MapOverviewRecord) != 12 or ctypes.sizeof(EngineRecord) != 240 or ctypes.sizeof(CargoRecord) != 132 or ctypes.sizeof(AirportRecord) != 136 or ctypes.sizeof(RailTypeRecord) != 132 or ctypes.sizeof(RefitOptionRecord) != 160:
        raise RuntimeError("Python ABI layout does not match the bridge record sizes")
    if TileRecord.rail_catenary_track_bits.offset != 49 or TileRecord.catenary_flags.offset != 52:
        raise RuntimeError("Python TileRecord catenary ABI offsets do not match the native protocol")
    if SharedState.tiles.offset != 59648:
        raise RuntimeError(f"Python SharedState tile offset is {SharedState.tiles.offset}, expected 59648")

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
    server_mutex_probe = kernel32.CreateMutexW(None, False, server_mutex_name)
    if not server_mutex_probe:
        raise ctypes.WinError(ctypes.get_last_error())
    server_already_running = ctypes.get_last_error() == 183  # ERROR_ALREADY_EXISTS
    kernel32.CloseHandle(server_mutex_probe)
    if server_already_running:
        raise RuntimeError("Another TTD3D-enabled OpenTTD instance owns the bridge; close it before running this isolated smoke test")

    with tempfile.TemporaryDirectory(prefix="ttd3d-bridge-smoke-") as temp:
        temp_path = Path(temp)
        config = temp_path / (f"ttd3d-{instance_token}.cfg" if instance_token else "openttd.cfg")
        if args.intro_startup:
            # Put deterministic NewGRF fixtures under the private working
            # directory selected by -c. This never touches the user's GRF
            # installation and lets the native scanner discover real files.
            fixture_source = Path(__file__).parent / "fixtures" / "newgrf"
            fixture_dir = temp_path / "newgrf"
            fixture_dir.mkdir(parents=True, exist_ok=True)
            for filename in ("ttd3d_parameter_fixture.grf", "ttd3d_legacy_fixture.grf"):
                source = fixture_source / filename
                if not source.is_file():
                    parser.error(f"Missing NewGRF parameter conformance fixture: {source}")
                (fixture_dir / filename).write_bytes(source.read_bytes())
            ai_fixture_dir = temp_path / "ai" / "ttd3d_smoke_ai"
            gs_fixture_dir = temp_path / "game" / "ttd3d_smoke_gamescript"
            ai_fixture_dir.mkdir(parents=True, exist_ok=True)
            gs_fixture_dir.mkdir(parents=True, exist_ok=True)
            (ai_fixture_dir / "info.nut").write_text('''class Ttd3dSmokeAI extends AIInfo {
    function GetAuthor() { return "TTD3D smoke"; }
    function GetName() { return "TTD3D Smoke AI"; }
    function GetDescription() { return "Temporary native AI setup fixture"; }
    function GetVersion() { return 1; }
    function GetDate() { return "2026-12-09"; }
    function GetShortName() { return "T3DA"; }
    function CreateInstance() { return "Ttd3dSmokeAI"; }
    function GetAPIVersion() { return "16"; }
    function UseAsRandomAI() { return false; }
    function GetSettings() {
        AddSetting({name = "smoke_value", description = "Smoke setting", min_value = 0,
            max_value = 4, default_value = 2, step_size = 2, flags = 0});
    }
}
RegisterAI(Ttd3dSmokeAI());
''', encoding="ascii")
            (gs_fixture_dir / "info.nut").write_text('''class Ttd3dSmokeGS extends GSInfo {
    function GetAuthor() { return "TTD3D smoke"; }
    function GetName() { return "TTD3D Smoke GameScript"; }
    function GetDescription() { return "Temporary native GameScript setup fixture"; }
    function GetVersion() { return 1; }
    function GetDate() { return "2026-12-09"; }
    function GetShortName() { return "T3DG"; }
    function CreateInstance() { return "Ttd3dSmokeGS"; }
    function GetAPIVersion() { return "16"; }
    function UseAsRandomAI() { return false; }
    function GetSettings() {
        AddSetting({name = "smoke_value", description = "Smoke setting", min_value = 0,
            max_value = 4, default_value = 2, step_size = 2, flags = 0});
    }
}
RegisterGS(Ttd3dSmokeGS());
''', encoding="ascii")
            # OpenTTD registers scripts only when both info.nut and main.nut exist.
            (ai_fixture_dir / "main.nut").write_text("function Start() {}\n", encoding="ascii")
            (gs_fixture_dir / "main.nut").write_text("function Start() {}\n", encoding="ascii")
        mode_index = {"days": 0, "seconds": 1, "ticks": 2}.get(args.timetable_mode)
        # A private config must select base media explicitly. Otherwise
        # OpenTTD can stop in first-run setup before the game loop publishes
        # the bridge mapping.
        config_text = (
            "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
            "\n[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n"
        )
        if args.native_command_errors_only or args.vehicle_service_only:
            config_text += "language = english.lng\n"
        if args.vehicle_service_only:
            wallclock = args.vehicle_service_only == "wallclock"
            config_text += (
                "\n[game_creation]\nstarting_year = 1980\n"
                "\n[difficulty]\nmax_loan = 1000000\nmax_no_competitors = 0\n"
                f"\n[economy]\ntimekeeping_units = {int(wallclock)}\ninflation = false\n"
                "\n[construction]\ncommand_pause_level = 0\n"
                "\n[station]\nnever_expire_airports = true\n"
                "\n[vehicle]\nnever_expire_vehicles = true\nservint_ispercent = false\nservint_trains = 0\n"
                f"servint_roadveh = {12 if wallclock else 150}\n"
                f"servint_ships = {15 if wallclock else 180}\n"
                f"servint_aircraft = {18 if wallclock else 120}\n"
            )
        if args.station_waypoint_labels_only:
            config_text += 'language = english.lng\n\n[game_scripts]\n"TTD3D Waypoint Fixture" =\n'
            buoy_script_dir = temp_path / "game" / "ttd3d_waypoint_fixture"
            buoy_script_dir.mkdir(parents=True)
            (buoy_script_dir / "info.nut").write_text('''class WaypointFixtureInfo extends GSInfo {
    function GetAuthor() { return "TTD3D smoke"; }
    function GetName() { return "TTD3D Waypoint Fixture"; }
    function GetDescription() { return "Temporary stock buoy and train order fixture"; }
    function GetVersion() { return 1; }
    function GetDate() { return "2026-12-11"; }
    function GetShortName() { return "T3DW"; }
    function CreateInstance() { return "WaypointFixture"; }
    function GetAPIVersion() { return "16"; }
}
RegisterGS(WaypointFixtureInfo());
''', encoding="ascii")
            (buoy_script_dir / "main.nut").write_text('''class WaypointFixture extends GSController {
    function BuildFixtureBuoy() {
        for (local y = 1; y < 129; y++) {
            for (local x = 1; x < 129; x++) {
                local tile = GSMap.GetTileIndex(x, y);
                if (GSTile.IsWaterTile(tile) && !GSTile.IsCoastTile(tile) && GSMarine.BuildBuoy(tile)) return;
            }
        }
        GSLog.Warning("No water tile supported the temporary buoy fixture");
    }

    function FindRailWaypoint() {
        for (local y = 1; y < 129; y++) {
            for (local x = 1; x < 129; x++) {
                local tile = GSMap.GetTileIndex(x, y);
                if (GSRail.IsRailWaypointTile(tile)) return tile;
            }
        }
        return null;
    }

    function Start() {
        while (GSCompany.ResolveCompanyID(0) == GSCompany.COMPANY_INVALID) this.Sleep(5);
        local company = GSCompanyMode(0);
        this.BuildFixtureBuoy();
        local waypoint = null;
        while (true) {
            local vehicles = GSVehicleList();
            foreach (vehicle, value in vehicles) {
                if (GSVehicle.GetVehicleType(vehicle) != GSVehicle.VT_RAIL) continue;
                local label = GSVehicle.GetName(vehicle);
                if (label != "TTD3D waypoint train A" && label != "TTD3D waypoint train B") continue;
                if (GSOrder.GetOrderCount(vehicle) != 0) continue;
                if (waypoint == null) waypoint = this.FindRailWaypoint();
                if (waypoint != null) GSOrder.AppendOrder(vehicle, waypoint, GSOrder.OF_NONE);
            }
            this.Sleep(10);
        }
    }
}
''', encoding="ascii")
        if mode_index is not None:
            config_text += f"\n[gui]\ntimetable_mode = {mode_index}\n"
        if (args.catenary_only or args.bridge_road_autoconnect_only or
            args.bridge_road_autoconnect_network_only or args.native_command_errors_only):
            # Stock OpenTTD defines the powered ELRL tram type but has no
            # stock tram vehicle or introduction date to unlock it. This
            # private fixture adds only a date to the existing type. It
            # contains pseudo sprites only, with no replacement graphics.
            catenary_fixture = temp_path / "newgrf" / "ttd3d_smoke_tram_intro.grf"
            catenary_fixture.parent.mkdir(parents=True, exist_ok=True)
            grf_info = b"\x08\x08T3CWTTD3D catenary smoke\0Metadata-only stock tram introduction\0"
            date_property = b"\x00\x13\x02\x01\x00\x08ELRL\x17" + struct.pack("<I", 0)
            data = struct.pack("<IBI", 4, 0xFF, 2)
            for payload in (grf_info, date_property):
                data += struct.pack("<IB", len(payload), 0xFF) + payload
            data += struct.pack("<I", 0)
            catenary_fixture.write_bytes(b"\0\0GRF\x82\r\n\x1a\n" + struct.pack("<IB", len(data) + 1, 0)
                                         + data + struct.pack("<I", 0))
            config_text += (
                "\n[game_creation]\nstarting_year = 2050\n"
                "\n[vehicle]\ndisable_elrails = false\n"
                "\n[station]\nnever_expire_airports = true\n"
                f"\n[newgrf]\n{catenary_fixture.name} =\n"
            )
        if args.bridge_road_autoconnect_only:
            # Construction remains authorized while the clock is paused for exact cash comparisons.
            config_text += "\n[construction]\ncommand_pause_level = 3\n"
        host_fixture_port = None
        host_fixture_occupier = None
        host_fixture_occupier_v6 = None
        host_fixture_admin_port = None
        host_fixture_admin_occupier = None
        host_fixture_admin_occupier_v6 = None
        if args.multiplayer_host_fixture:
            host_fixture_occupier = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            host_fixture_occupier.bind(("0.0.0.0", 0))
            host_fixture_occupier.listen(8)
            host_fixture_port = host_fixture_occupier.getsockname()[1]
            host_fixture_occupier_v6 = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
            host_fixture_occupier_v6.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
            host_fixture_occupier_v6.bind(("::", host_fixture_port))
            host_fixture_occupier_v6.listen(8)
            host_fixture_admin_occupier = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            host_fixture_admin_occupier.bind(("0.0.0.0", 0))
            host_fixture_admin_occupier.listen(8)
            host_fixture_admin_port = host_fixture_admin_occupier.getsockname()[1]
            host_fixture_admin_occupier_v6 = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
            host_fixture_admin_occupier_v6.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
            host_fixture_admin_occupier_v6.bind(("::", host_fixture_admin_port))
            host_fixture_admin_occupier_v6.listen(8)
            config_text += (
                f"\n[network]\nserver_port = {host_fixture_port}\n"
                f"server_admin_port = {host_fixture_admin_port}\n"
                "admin_password = TTD3Dadmin123\n"
            )
        config.write_text(config_text, encoding="ascii")
        fixture_name = f"ttd3d_bridge_{temp_path.name[-10:]}.bmp"
        fixture_path = temp_path / "scenario" / "heightmap" / fixture_name
        nested_heightmap_dir = fixture_path.parent / f"ttd3d_nested_{temp_path.name[-8:]}"
        nested_fixture_path = nested_heightmap_dir / fixture_name
        heightmap_export_path: Path | None = None
        heightmap_export_name = f"ttd3d_export_{temp_path.name[-8:]}"
        paged_heightmap_names = [f"ttd3d_page_{temp_path.name[-8:]}_{index:03}.bmp" for index in range(136)]
        empty_scenario_fixture_name = f"ttd3d_empty_{temp_path.name[-10:]}.scn"
        empty_scenario_fixture_path = temp_path / "scenario" / empty_scenario_fixture_name
        corrupt_scenario_fixture_name = f"ttd3d_corrupt_{temp_path.name[-10:]}.scn"
        corrupt_scenario_fixture_path = temp_path / "scenario" / corrupt_scenario_fixture_name
        legacy_tto_save_name = f"ttd3d_legacy_tto_{temp_path.name[-8:]}.sv1"
        legacy_ttd_save_name = f"ttd3d_legacy_ttd_{temp_path.name[-8:]}.ss1"
        legacy_ttdp_save_name = f"ttd3d_legacy_ttdp_{temp_path.name[-8:]}.sv2"
        legacy_tto_scenario_name = f"ttd3d_legacy_tto_{temp_path.name[-8:]}.sv0"
        legacy_ttdp_scenario_name = f"ttd3d_legacy_ttdp_{temp_path.name[-8:]}.ss0"
        legacy_save_dir = temp_path / "save"
        legacy_save_paths = {
            legacy_tto_save_name: legacy_save_dir / legacy_tto_save_name,
            legacy_ttd_save_name: legacy_save_dir / legacy_ttd_save_name,
            legacy_ttdp_save_name: legacy_save_dir / legacy_ttdp_save_name,
        }
        legacy_scenario_paths = {
            legacy_tto_scenario_name: temp_path / "scenario" / legacy_tto_scenario_name,
            legacy_ttdp_scenario_name: temp_path / "scenario" / legacy_ttdp_scenario_name,
        }
        scenario_fixture_name = f"ttd3d_conformance_{temp_path.name[-10:]}.scn"
        nested_scenario_dir = temp_path / "scenario" / f"ttd3d_nested_{temp_path.name[-8:]}"
        scenario_fixture_path = nested_scenario_dir / scenario_fixture_name
        if args.file_catalogs_only:
            fixture_path.parent.mkdir(parents=True, exist_ok=True)
            empty_scenario_fixture_path.parent.mkdir(parents=True, exist_ok=True)
            legacy_save_dir.mkdir(parents=True, exist_ok=True)
            nested_scenario_dir.mkdir(parents=True, exist_ok=True)
            scenario_fixture_source = Path(__file__).parent / "fixtures" / "openttd16rc2_empty.scn"
            if not scenario_fixture_source.is_file():
                parser.error(f"Missing OpenTTD-generated scenario fixture: {scenario_fixture_source}")
            empty_scenario_fixture_path.write_bytes(scenario_fixture_source.read_bytes())
            corrupt_scenario_fixture_path.write_bytes(b"TTD3D corrupt scenario fixture\0not an OpenTTD save")

            def make_legacy_header(format_name: str, title: str) -> bytes:
                header_size = 41 if format_name == "TTO" else 49
                header = bytearray(b" " * header_size)
                title_bytes = title.encode("ascii")[:header_size - 2]
                header[:len(title_bytes)] = title_bytes
                checksum = 0
                for value in header[:-2]:
                    checksum = (checksum + value) & 0xFFFF
                    checksum = ((checksum << 1) | (checksum >> 15)) & 0xFFFF
                checksum ^= 0xAAAA
                header[-2:] = checksum.to_bytes(2, "little")
                # The source loader reads 49 bytes while classifying a TTO header.
                # Payload bytes are deliberately malformed so the test can verify
                # that native loading, rather than modern LoadCheck, handles errors.
                return bytes(header) + bytes(max(0, 49 - header_size)) + b"\x00" * 8

            legacy_fixtures = (
                ("TTO", legacy_save_paths[legacy_tto_save_name], "TTD3D TTO save fixture"),
                ("TTD", legacy_save_paths[legacy_ttd_save_name], "TTD3D TTD save fixture"),
                ("TTD", legacy_save_paths[legacy_ttdp_save_name], "TTD3D TTDPatch save fixture"),
                ("TTO", legacy_scenario_paths[legacy_tto_scenario_name], "TTD3D TTO scenario fixture"),
                ("TTD", legacy_scenario_paths[legacy_ttdp_scenario_name], "TTD3D TTDPatch scenario fixture"),
            )
            for legacy_format, legacy_path, legacy_title in legacy_fixtures:
                legacy_path.write_bytes(make_legacy_header(legacy_format, legacy_title))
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
        # The -c config is inside temp_path. OpenTTD uses the config folder as
        # its private user/content root, so the AI and GameScript fixtures above
        # are discovered there without a non-existent -u command-line switch.
        if not args.intro_startup:
            command.insert(3, "-g")
            if args.mode == "dedicated":
                fixture_world = waypoint_fixture_save or service_fixture_save
                if fixture_world is not None:
                    command.insert(4, str(fixture_world))
        if args.mode == "dedicated":
            command.insert(1, "-D")
        process = subprocess.Popen(
            command,
            cwd=runtime,
            stdout=stdout,
            stderr=stderr,
            env=child_env,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        multiplayer_server_process = None
        multiplayer_server_stdout = None
        multiplayer_server_stderr = None
        mapping = None
        view = None
        request_mutex = None
        owns_request_mutex = False
        file_catalogs_completed = False
        online_content_completed = False
        try:
            deadline = time.monotonic() + 30
            while mapping is None and time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"OpenTTD exited during startup with code {process.returncode}")
                mapping = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, mapping_name)
                if not mapping:
                    mapping = None
                    time.sleep(0.1)
            if mapping is None:
                stdout.flush(); stderr.flush()
                log_path = temp_path / "openttd.log"
                runtime_log = log_path.read_text(encoding="utf-8", errors="replace")[-8000:] if log_path.exists() else "<not created>"
                raise TimeoutError(
                    f"OpenTTD did not create {mapping_name!r} within 30 seconds; "
                    f"command={command!r}; "
                    f"stdout={Path(stdout.name).read_text(encoding='utf-8', errors='replace')[-4000:]!r}; "
                    f"stderr={Path(stderr.name).read_text(encoding='utf-8', errors='replace')[-4000:]!r}; "
                    f"openttd.log={runtime_log!r}"
                )

            request_mutex = kernel32.CreateMutexW(None, False, request_mutex_name)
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
                                  options: dict[str, int] | None = None, argument: int = 0,
                                  request_width: int = 0, request_height: int = 0,
                                  filename: str | None = None, setting_name: str | None = None,
                                  file_directory: str | None = None,
                                  client_name: str | None = None, chat_message: str | None = None,
                                  host_config: tuple[int, int, int, str] | None = None, host_password: str | None = None,
                                  timeout_seconds: float = 5.0,
                                  expect_failure: bool = False, expected_map_generation: int = 0) -> None:
                    nonlocal sequence
                    lock_result = kernel32.WaitForSingleObject(request_mutex, 0)
                    if lock_result not in (0, 0x80):
                        raise TimeoutError("Another bridge client owns the shared request slot")
                    sequence += 1
                    state.request_x = x
                    state.request_y = y
                    state.request_width = 0
                    state.request_height = request_height
                    state.request_argument = argument
                    state.request_station_id = 0xFFFFFFFF
                    state.request_expected_map_generation = expected_map_generation
                    state.request_width = request_width
                    state.request_filename = filename.encode("utf-8") if filename else b""
                    state.request_file_directory = file_directory.encode("utf-8") if file_directory else b""
                    state.request_game_option_name = setting_name.encode("utf-8") if setting_name else b""
                    state.request_network_client_name = client_name.encode("utf-8") if client_name else b""
                    encoded_chat = chat_message.encode("utf-8") if chat_message else b""
                    if len(encoded_chat) >= 900:
                        raise ValueError("Multiplayer test chat message exceeds the native bridge limit")
                    state.request_multiplayer_chat = encoded_chat
                    state.request_host_password = b""
                    if host_config is not None:
                        visibility, max_clients, max_companies, host_name = host_config
                        encoded_name = host_name.encode("utf-8")
                        if len(encoded_name) >= 80:
                            raise ValueError("Host fixture server name exceeds the native bridge limit")
                        state.request_host_config.visibility = visibility
                        state.request_host_config.max_clients = max_clients
                        state.request_host_config.max_companies = max_companies
                        state.request_host_config.server_name = encoded_name
                    if host_password:
                        encoded_password = host_password.encode("utf-8")
                        if len(encoded_password) >= 33:
                            raise ValueError("Host fixture password exceeds the native bridge limit")
                        state.request_host_password = encoded_password
                    for name, value in (options or {}).items():
                        setattr(state.new_game_settings, name, value)
                    state.request_kind = kind
                    kernel32.FlushProcessWriteBuffers()
                    state.request_sequence = sequence
                    deadline = time.monotonic() + timeout_seconds
                    while state.response_sequence != sequence and time.monotonic() < deadline:
                        time.sleep(0.02)
                    if state.response_sequence != sequence:
                        raise TimeoutError(f"OpenTTD did not complete intro request kind {kind}; response={state.response_sequence}, status={state.status}, command_result={state.command_result}, error={state.command_error:#x}, mode={state.native_game_mode}, paused={state.native_paused}, game_speed={state.native_game_speed}, company_valid={state.company_valid}")
                    if kind in (56, 61, 63, 105, 106, 117, 118, 119, 120, 121, 122, 123, 124, 125, 128, 130):
                        if expect_failure:
                            if state.status != 4 or state.command_result != 0 or state.command_error != INVALID_REQUEST:
                                raise RuntimeError(
                                    f"OpenTTD did not reject invalid intro request kind {kind}: "
                                    f"status={state.status}, result={state.command_result}, error={state.command_error:#x}"
                                )
                        elif state.status != 4 or state.command_result != 1:
                            raise RuntimeError(
                                f"OpenTTD rejected intro request kind {kind}: "
                                f"status={state.status}, result={state.command_result}, error={state.command_error:#x}"
                            )
                    if kind == 126 and state.status != 20:
                        raise RuntimeError(f"OpenTTD returned invalid native load-check status {state.status}")
                    if kind == 127 and state.status != 21:
                        raise RuntimeError(f"OpenTTD returned invalid AI/GameScript catalog status {state.status}")
                    if kind == 129 and state.status != 22:
                        raise RuntimeError(f"OpenTTD returned invalid AI/GameScript settings status {state.status}")
                    if kind == 67 and (state.status != 4 or state.command_result != 1):
                        raise RuntimeError(f"OpenTTD rejected intro setting request: result={state.command_result}, error={state.command_error:#x}")
                    if kind == 1 and state.status != 1:
                        raise RuntimeError(f"OpenTTD returned invalid region-snapshot status {state.status}")
                    if kind == 39 and state.status != 7:
                        raise RuntimeError(f"OpenTTD returned invalid multiplayer map-overview status {state.status}")
                    if kind in (2, 3) and state.status != 4:
                        raise RuntimeError(f"OpenTTD returned invalid multiplayer gameplay-command status {state.status}")
                    if kind == 64 and state.status != 10:
                        raise RuntimeError(f"OpenTTD returned invalid runtime-state status {state.status}")
                    if kind == 64:
                        validate_multiplayer_lobby_snapshot(state)
                    if kind == 97 and state.status != 14:
                        raise RuntimeError(f"OpenTTD returned invalid NewGRF catalog status {state.status}")
                    if kind == 99 and state.status != 15:
                        raise RuntimeError(f"OpenTTD returned invalid NewGRF parameter status {state.status}")
                    if kind == 101 and state.status != 16:
                        raise RuntimeError(f"OpenTTD returned invalid online NewGRF content status {state.status}")
                    if kind == 98 and (state.status != 4 or state.command_result != 1):
                        raise RuntimeError(f"OpenTTD rejected NewGRF staging operation: result={state.command_result}, error={state.command_error:#x}")
                    kernel32.ReleaseMutex(request_mutex)

                def script_setup_smoke() -> None:
                    for script_kind, company_slot, script_name in (
                        (0, 1, "TTD3D Smoke AI"), (1, 0, "TTD3D Smoke GameScript"),
                    ):
                        intro_request(127, x=company_slot, argument=script_kind, request_width=0,
                                      request_height=64)
                        if state.script_kind != script_kind or state.script_slot != company_slot or state.script_total_count < 1 or state.script_count < 1:
                            raise RuntimeError(f"OpenTTD did not find the temporary script fixture (kind={script_kind}, count={state.script_count}, total={state.script_total_count})")
                        matching = [state.scripts[index] for index in range(state.script_count)
                                    if bytes(state.scripts[index].name).split(b"\0", 1)[0].decode("utf-8") == script_name]
                        if len(matching) != 1 or matching[0].selected:
                            names = [(bytes(state.scripts[index].name).split(b"\0", 1)[0].decode("utf-8", errors="replace"), state.scripts[index].selected) for index in range(state.script_count)]
                            runtime_log_path = temp_path / "openttd.log"
                            runtime_log = runtime_log_path.read_text(encoding="utf-8", errors="replace")[-6000:] if runtime_log_path.exists() else "<not created>"
                            raise RuntimeError(f"OpenTTD script catalog did not expose one unselected {script_name}: count={state.script_count}, total={state.script_total_count}, rows={names!r}; log={runtime_log!r}")
                        intro_request(128, x=company_slot, y=1, argument=script_kind, filename=script_name)
                        if state.status != 4 or state.command_result != 1:
                            raise RuntimeError(f"OpenTTD rejected the installed script selection {script_name}")
                        intro_request(127, x=company_slot, argument=script_kind, request_width=0,
                                      request_height=64)
                        if not any(state.scripts[index].selected for index in range(state.script_count)
                                   if bytes(state.scripts[index].name).split(b"\0", 1)[0].decode("utf-8") == script_name):
                            raise RuntimeError(f"OpenTTD did not retain the selected script {script_name}")
                        intro_request(129, x=company_slot, argument=script_kind, request_width=0,
                                      request_height=64)
                        if state.script_settings_count != 1 or state.script_settings_total_count != 1:
                            raise RuntimeError(f"OpenTTD did not publish the fixture settings for {script_name}")
                        setting = state.script_settings[0]
                        if (setting.value, setting.default_value, setting.minimum, setting.maximum, setting.step) != (2, 2, 0, 4, 2):
                            raise RuntimeError(f"OpenTTD published incorrect native fixture setting bounds for {script_name}")
                        intro_request(130, x=company_slot, y=4, argument=script_kind, filename="smoke_value")
                        if state.status != 4 or state.command_result != 1:
                            raise RuntimeError(f"OpenTTD rejected a valid setup setting for {script_name}")
                        intro_request(129, x=company_slot, argument=script_kind, request_width=0,
                                      request_height=64)
                        if state.script_settings_count != 1 or state.script_settings[0].value != 4:
                            raise RuntimeError(f"OpenTTD did not retain the configured setting for {script_name}")
                        intro_request(130, x=company_slot, y=5, argument=script_kind,
                                      filename="smoke_value", expect_failure=True)
                        intro_request(128, x=company_slot, y=1, argument=script_kind,
                                      filename="TTD3D Uninstalled Script", expect_failure=True)
                    print("PASS: native installed AI and GameScript selection, settings, bounds and rejection")

                script_setup_smoke()
                if args.script_setup_only:
                    print("PASS: focused native AI/GameScript setup smoke completed")
                    return 0

                def wait_for_mode(mode: int, timeout: float = 90.0) -> None:
                    deadline = time.monotonic() + timeout
                    while time.monotonic() < deadline:
                        intro_request(64)
                        if (state.native_game_mode & 0xFF) == mode:
                            return
                        time.sleep(0.2)
                    raise TimeoutError(f"OpenTTD did not enter game mode {mode}; last mode={state.native_game_mode}")

                def read_newgrf_parameters(grf_index: int) -> tuple[list[NewGRFParameterRecord], int]:
                    rows: list[NewGRFParameterRecord] = []
                    total: int | None = None
                    flags: int | None = None
                    while total is None or len(rows) < total:
                        offset = len(rows)
                        intro_request(99, grf_index, offset, argument=1)
                        if state.newgrf_parameter_catalog_index != grf_index or state.newgrf_parameter_offset != offset or state.newgrf_parameter_count > 1:
                            raise RuntimeError("OpenTTD returned inconsistent NewGRF parameter catalog metadata")
                        if total is None:
                            total = state.newgrf_parameter_total_count
                            flags = state.newgrf_parameter_flags
                        elif total != state.newgrf_parameter_total_count:
                            raise RuntimeError("NewGRF parameter count changed during paging")
                        page = [NewGRFParameterRecord.from_buffer_copy(state.newgrf_parameters[i])
                                for i in range(state.newgrf_parameter_count)]
                        if total > offset and not page:
                            raise RuntimeError("OpenTTD NewGRF parameter paging stopped early")
                        rows.extend(page)
                    return rows, flags or 0

                intro_request(64)
                if (state.native_game_mode & 0xFF) != 0:
                    raise RuntimeError(f"OpenTTD did not start at its native intro menu: mode={state.native_game_mode}")
                if args.multiplayer_host_fixture:
                    if host_fixture_port is None:
                        raise RuntimeError("Host fixture did not reserve a test port")
                    host_options = {"custom_town_number": 15, "custom_industry_number": 25,
                                    "custom_terrain_type": 30, "custom_sea_level": 1,
                                    "water_border_preset": 1, "water_borders": 5, "freeform_edges": 1}
                    if args.bridge_road_autoconnect_network_only or args.native_command_errors_only:
                        host_options.update(starting_year=2050, generation_seed=0x1234ABCD)
                    if args.vehicle_service_only == "hosted":
                        host_options.update(starting_year=1980, generation_seed=0x1234ABCD)
                    for native_visibility in (0, 1, 2):
                        intro_request(123, x=8, y=8, options=host_options,
                                      host_config=(native_visibility, 8, 4, "TTD3D occupied-port fixture"),
                                      host_password="TTD3Dfixture123")
                        wait_for_mode(1, timeout=120)
                        failed_deadline = time.monotonic() + 30
                        while time.monotonic() < failed_deadline:
                            intro_request(64)
                            if state.multiplayer_host_state == 3:
                                break
                            time.sleep(0.2)
                        if state.multiplayer_host_state != 3 or state.multiplayer_is_server or state.native_game_mode & 0x100:
                            raise RuntimeError(f"OpenTTD reported a false hosted state for occupied port, visibility={native_visibility}")
                        if state.multiplayer_host_visibility != native_visibility:
                            raise RuntimeError(f"OpenTTD visibility enum did not round-trip {native_visibility}")
                        if not bytes(state.multiplayer_host_error).split(b"\0", 1)[0]:
                            raise RuntimeError("OpenTTD failed to publish an occupied-port diagnostic")
                        intro_request(63)
                        wait_for_mode(0, timeout=30)
                    host_fixture_occupier.close()
                    host_fixture_occupier = None
                    host_fixture_occupier_v6.close()
                    host_fixture_occupier_v6 = None
                    # Let the game listener bind, then force admin-listener startup
                    # to fail. NetworkServerStart must release that partial bind.
                    intro_request(123, x=8, y=8, options=host_options,
                                  host_config=(0, 8, 4, "TTD3D occupied-admin-port fixture"),
                                  host_password="TTD3Dfixture123")
                    wait_for_mode(1, timeout=120)
                    admin_failed_deadline = time.monotonic() + 30
                    while time.monotonic() < admin_failed_deadline:
                        intro_request(64)
                        if state.multiplayer_host_state == 3:
                            break
                        time.sleep(0.2)
                    if state.multiplayer_host_state != 3 or state.multiplayer_is_server or state.native_game_mode & 0x100:
                        raise RuntimeError("OpenTTD reported a false hosted state after the occupied admin port")
                    if not bytes(state.multiplayer_host_error).split(b"\0", 1)[0]:
                        raise RuntimeError("OpenTTD did not publish an admin-listener startup diagnostic")
                    for family, address, label in (
                        (socket.AF_INET, ("127.0.0.1", host_fixture_port), "IPv4"),
                        (socket.AF_INET6, ("::1", host_fixture_port, 0, 0), "IPv6"),
                    ):
                        probe = socket.socket(family, socket.SOCK_STREAM)
                        try:
                            probe.settimeout(0.3)
                            try:
                                probe.connect(address)
                            except OSError:
                                pass
                            else:
                                raise RuntimeError(
                                    f"Partial host startup left the game listener bound on {label} after admin bind failed")
                        finally:
                            probe.close()
                    intro_request(63)
                    wait_for_mode(0, timeout=30)
                    host_fixture_admin_occupier.close()
                    host_fixture_admin_occupier = None
                    host_fixture_admin_occupier_v6.close()
                    host_fixture_admin_occupier_v6 = None
                    intro_request(123, x=8, y=8, options=host_options,
                                  host_config=(0, 8, 4, "TTD3D host lifecycle fixture"),
                                  host_password="TTD3Dfixture123")
                    wait_for_mode(1, timeout=120)
                    host_deadline = time.monotonic() + 30
                    while time.monotonic() < host_deadline:
                        intro_request(64)
                        if state.multiplayer_is_server and state.native_game_mode & 0x100:
                            break
                        time.sleep(0.2)
                    if not state.multiplayer_is_server or not (state.native_game_mode & 0x100) or state.multiplayer_host_state != 2:
                        raise RuntimeError("Generated-world host did not publish native server state")
                    if bytes(state.request_host_password).split(b"\0", 1)[0]:
                        raise RuntimeError("OpenTTD did not clear the shared host password after accepting it")
                    if not state.multiplayer_client_count:
                        raise RuntimeError("Generated-world host did not publish its local client roster")

                    def wait_for_host_company(expected_company: int, action: str) -> None:
                        deadline = time.monotonic() + 10
                        while time.monotonic() < deadline:
                            intro_request(64)
                            local_rows = [row for row in state.multiplayer_clients[:state.multiplayer_client_count]
                                          if row.flags & 1]
                            if len(local_rows) != 1:
                                raise RuntimeError(f"OpenTTD host roster exposed {len(local_rows)} local clients after {action}")
                            if local_rows[0].company_id == expected_company:
                                return
                            time.sleep(0.1)
                        raise TimeoutError(
                            f"OpenTTD host did not apply {action}: expected company {expected_company:#x}, "
                            f"actual={local_rows[0].company_id:#x}")

                    local_rows = [row for row in state.multiplayer_clients[:state.multiplayer_client_count]
                                  if row.flags & 1]
                    if len(local_rows) != 1:
                        raise RuntimeError(f"Generated-world host roster exposed {len(local_rows)} local clients")
                    if local_rows[0].company_id == 0xFF:
                        if not state.multiplayer_can_create_company:
                            raise RuntimeError("Hosted spectator could not create a company for the local move fixture")
                        intro_request(121)
                        if state.command_result != 1:
                            raise RuntimeError("OpenTTD rejected initial hosted local company creation")
                        initial_company_deadline = time.monotonic() + 15
                        while time.monotonic() < initial_company_deadline:
                            intro_request(64)
                            local_rows = [row for row in state.multiplayer_clients[:state.multiplayer_client_count]
                                          if row.flags & 1]
                            if len(local_rows) == 1 and local_rows[0].company_id != 0xFF:
                                break
                            time.sleep(0.1)
                        else:
                            raise TimeoutError("OpenTTD did not authoritatively assign its hosted player to a starting company")
                    original_host_company = local_rows[0].company_id
                    host_sign_generation = int(state.map_generation)
                    intro_request(137, x=12, y=12, expected_map_generation=host_sign_generation)
                    hosted_sign_id = int(state.command_sign_id)
                    if state.status != 4 or state.command_result != 1 or not 0 <= hosted_sign_id < 64000:
                        raise RuntimeError(f"Hosted sign placement lost its owned native callback result: {state.command_result}/{state.command_error:#x}, id={hosted_sign_id}")

                    intro_request(120, argument=0xFF)
                    if state.command_result != 1:
                        raise RuntimeError("OpenTTD rejected the hosted local player's spectate request")
                    wait_for_host_company(0xFF, "spectate")
                    if not state.multiplayer_can_create_company:
                        raise RuntimeError("Hosted spectator could not create a company for the local move fixture")
                    intro_request(121)
                    if state.command_result != 1:
                        raise RuntimeError("OpenTTD rejected hosted local company creation")
                    company_deadline = time.monotonic() + 15
                    created_host_company = None
                    while time.monotonic() < company_deadline:
                        intro_request(64)
                        local_rows = [row for row in state.multiplayer_clients[:state.multiplayer_client_count]
                                      if row.flags & 1]
                        if len(local_rows) == 1 and local_rows[0].company_id != 0xFF:
                            created_host_company = local_rows[0].company_id
                            break
                        time.sleep(0.1)
                    if created_host_company is None or created_host_company == original_host_company:
                        raise TimeoutError("OpenTTD did not authoritatively assign the hosted player to its new company")
                    if args.bridge_road_autoconnect_network_only:
                        intro_request(1, x=1, y=1, request_width=128, request_height=128)
                        if not any(row.type == 1 and (row.flags & 0x06) == 0x06
                                   for row in state.road_types[:state.road_type_count]):
                            raise RuntimeError("Hosted fixture did not introduce stock tram track")
                        ground = {(row.x, row.y): row.corner_north_height for row in state.tiles[:state.tile_count]
                                  if row.tile_type == 0 and row.slope == 0 and row.owner == 16}
                        for x, y in sorted(ground):
                            if x < 4 or y < 4:
                                continue
                            if all(ground.get((i, y)) == ground[x, y] for i in range(x - 1, x + 7)):
                                start, end = (x, y), (x + 5, y)
                                own, foreign = (x - 1, y), (x + 6, y)
                                break
                        else:
                            raise RuntimeError("No clear eight-tile span for hosted bridge approaches")

                        def hosted_tiles() -> dict[tuple[int, int], TileRecord]:
                            intro_request(1, x=own[0], y=y, request_width=8, request_height=1)
                            return {(row.x, row.y): TileRecord.from_buffer_copy(row)
                                    for row in state.tiles[:state.tile_count]}

                        def build_half_tram(point: tuple[int, int]) -> None:
                            intro_request(4, *point, argument=0x101,
                                          request_width=point[0], request_height=point[1])
                            if (state.status, state.command_result, state.command_error) != (4, 1, 0xFFFF):
                                raise RuntimeError(f"Hosted half-tram failed at {point}: {state.command_error:#x}")

                        def hosted_cash(company: int) -> int:
                            # Region snapshots update native money and calendar fields. Runtime
                            # status alone keeps the last published region's financial values.
                            hosted_tiles()
                            if not state.company_valid or state.local_company != company:
                                raise RuntimeError(f"Expected company {company}'s balance, received {state.local_company}")
                            return int(state.company_money)

                        build_half_tram(foreign)
                        foreign_cash = hosted_cash(created_host_company)
                        foreign_date = (state.calendar_year, state.calendar_month, state.calendar_day)
                        intro_request(120, argument=original_host_company)
                        wait_for_host_company(original_host_company, "building company join")
                        build_half_tram(own)
                        before = hosted_tiles()
                        for point, owner in ((own, original_host_company), (foreign, created_host_company)):
                            row = before[point]
                            if (row.owner, row.road_type, row.road_bits, row.signal_reserved & 0x0F) != (owner, 63, 1, 1):
                                raise RuntimeError(
                                    f"Approach {point} must be one NW tram bit owned by {owner}: "
                                    f"owner={row.owner}, road type={row.road_type}, bits={row.road_bits:#x}"
                                )

                        intro_request(4, *foreign, argument=0x10100,
                                      request_width=foreign[0], request_height=foreign[1])
                        if state.command_result or state.command_error in (0, 0xFFFF):
                            raise RuntimeError("Native tram command permitted extending a competitor's reversing bit")
                        owner_error = int(state.command_error)
                        owner_text = bytes(state.command_error_text).decode("utf-8")
                        if not owner_text or "(invalid parameter)" in owner_text:
                            raise RuntimeError(f"Hosted road quote lost native ownership text: {owner_text!r}")
                        intro_request(4, *own, argument=0x10100, request_width=own[0], request_height=own[1])
                        if state.command_result != 1 or state.command_cost <= 0:
                            raise RuntimeError("Could not quote one allowed flat tram bit under the building company")
                        piece_cost = int(state.command_cost)

                        intro_request(142, *start, argument=0x101, request_width=end[0], request_height=end[1],
                                      expected_map_generation=host_sign_generation)
                        if (state.status, state.command_result) != (26, 1) or not 0 < state.bridge_candidate_count <= 13:
                            raise RuntimeError("Hosted chooser could not produce a native tram bridge selection")
                        selected = BridgeCandidateRecord.from_buffer_copy(state.bridge_candidates[0])
                        cash_before = hosted_cash(original_host_company)
                        intro_request(58, *start, argument=0x101 | (selected.bridge_type << 1),
                                      request_width=end[0], request_height=end[1],
                                      expected_map_generation=host_sign_generation)
                        if (state.status, state.command_result, state.command_error, state.command_cost) != (4, 1, 0xFFFF, selected.cost):
                            raise RuntimeError(
                                f"Hosted bridge completion lost the native result: "
                                f"{state.status}/{state.command_result}/{state.command_error:#x}/{state.command_cost}"
                            )

                        # The approach road commands are separate network posts, so the
                        # bridge completes before the network reaches their execution frame.
                        deadline = time.monotonic() + 10
                        while time.monotonic() < deadline:
                            after = hosted_tiles()
                            if after[own].signal_reserved & 0x0F == 3:
                                break
                            time.sleep(0.05)
                        else:
                            raise TimeoutError("Hosted bridge callback did not connect its own tram approach")
                        if tile_record_fields_differ(before[foreign], after[foreign]):
                            raise RuntimeError("Hosted callback modified the other company's tram approach")
                        if any(after[point].tile_type != 9 or after[point].owner != original_host_company or
                               after[point].parent_id != selected.bridge_type for point in (start, end)):
                            raise RuntimeError("Hosted bridge heads lost the selected type or original company")
                        if after[own].owner != original_host_company:
                            raise RuntimeError("Hosted callback constructed the approach under the wrong company")
                        debit = cash_before - hosted_cash(original_host_company)
                        if debit != selected.cost + piece_cost:
                            raise RuntimeError(f"Hosted bridge debited {debit}; expected {selected.cost} + {piece_cost}")
                        intro_request(120, argument=created_host_company)
                        wait_for_host_company(created_host_company, "competitor balance check")
                        foreign_cash_after = hosted_cash(created_host_company)
                        if foreign_cash_after != foreign_cash:
                            end_date = (state.calendar_year, state.calendar_month, state.calendar_day)
                            raise RuntimeError(
                                f"Adjacent tram owner's balance changed: {foreign_cash} on {foreign_date} "
                                f"to {foreign_cash_after} on {end_date}; bridge={selected.cost}, "
                                f"piece={piece_cost}, owner refusal={owner_error:#x} ({owner_text})"
                            )
                        print(f"PASS: hosted bridge under company {original_host_company} cost {selected.cost} plus "
                              f"one approach bit costing {piece_cost}; company {created_host_company}'s approach and cash "
                              f"were unchanged after native ownership error {owner_error:#x} ({owner_text})")
                        intro_request(124)
                        wait_for_mode(0)
                        return 0

                    if args.vehicle_service_only == "hosted":
                        owner_name = "São Tomé Service"
                        epoch = int(state.server_epoch)
                        generation = int(state.map_generation)
                        intro_request(112, filename=owner_name)
                        if state.command_result != 1:
                            raise RuntimeError("Could not name the hosted vehicle's owner")
                        intro_request(1, x=1, y=1, request_width=128, request_height=128)
                        ground = sorted((row.x, row.y) for row in state.tiles[:state.tile_count]
                                        if row.slope == 0 and row.tile_type in (0, 4) and row.x > 3 and row.y > 3)
                        # Fleet snapshots publish the buildable engine catalog; retain
                        # the region's ground candidates before requesting one.
                        intro_request(32)
                        if state.status != 6 or state.engines_truncated:
                            raise RuntimeError("Hosted service fixture could not read the complete native engine catalog")
                        engines = sorted((EngineRecord.from_buffer_copy(row) for row in state.engines[:state.engine_count]
                                          if row.vehicle_type == 1 and row.reserved[1] == 0),
                                         key=lambda row: (row.purchase_cost, row.id))
                        for x, y in ground[:128]:
                            intro_request(28, x, y, argument=1)
                            if state.command_result == 1:
                                break
                        else:
                            raise RuntimeError("Could not build the hosted service fixture road depot")
                        for engine in engines:
                            intro_request(29, x, y, argument=engine.id)
                            if state.command_result == 1:
                                break
                        else:
                            raise RuntimeError("Could not buy a stock road vehicle on the hosted company")
                        intro_request(32)
                        vehicles = [int(row.id) for row in state.vehicles[:state.vehicle_count]
                                    if row.vehicle_type == 1 and row.owner == created_host_company and row.role_flags & 1]
                        if state.status != 6 or len(vehicles) != 1:
                            raise RuntimeError(f"Hosted service fixture did not identify exactly one road vehicle: {vehicles}")
                        vehicle = vehicles[0]

                        def hosted_service_query() -> VehicleServiceRecord:
                            intro_request(QUERY_VEHICLE_SERVICE, argument=vehicle, request_height=epoch,
                                          expected_map_generation=generation)
                            row = VehicleServiceRecord.from_buffer_copy(state.vehicle_service)
                            if (state.status, state.command_result, row.valid, row.vehicle_id) != (VEHICLE_SERVICE_READY, 1, 1, vehicle):
                                raise RuntimeError(f"Hosted native service query lost its target {vehicle}")
                            return row

                        def hosted_service_write(interval: int) -> tuple[int, int, int]:
                            intro_request(CHANGE_VEHICLE_SERVICE, x=interval, y=3, argument=vehicle,
                                          request_height=epoch, expected_map_generation=generation)
                            if state.status != 4 or state.vehicle_service.valid:
                                raise RuntimeError("Hosted write returned the wrong status or a stale read record")
                            return state.command_result, state.command_error, state.command_cost

                        writable = SERVICE_CAN_SELECT_MODE | SERVICE_CAN_ADJUST
                        if hosted_service_query().flags & writable != writable:
                            raise RuntimeError("Hosted owner did not receive both service controls")
                        if hosted_service_write(45) != (1, 0xFFFF, 0):
                            raise RuntimeError("Owned network service command did not complete via its native callback")
                        owned = hosted_service_query()
                        if owned.interval != 45 or owned.flags & (SERVICE_CUSTOM | SERVICE_PERCENT) != (
                            SERVICE_CUSTOM | SERVICE_PERCENT
                        ):
                            raise RuntimeError("Hosted native command did not apply the selected percent mode")

                        intro_request(120, argument=original_host_company)
                        wait_for_host_company(original_host_company, "foreign vehicle service view")
                        foreign = hosted_service_query()
                        if foreign.flags & writable or foreign.interval != owned.interval:
                            raise RuntimeError("Foreign service view had write controls or stale policy data")
                        result, error, cost = hosted_service_write(50)
                        message = bytes(state.command_error_text).decode("utf-8")
                        if (result, error, cost) != (0, 0xFAC, 0) or owner_name not in message or "(invalid parameter)" in message:
                            raise RuntimeError(f"Foreign service edit lost its native ownership error: {result}/{error:#x}/{message!r}")
                        if bytes(hosted_service_query()) != bytes(foreign):
                            raise RuntimeError("Hosted foreign ownership refusal changed the service policy")

                        intro_request(120, argument=created_host_company)
                        wait_for_host_company(created_host_company, "restore owning service company")
                        if hosted_service_write(50) != (1, 0xFFFF, 0) or hosted_service_query().interval != 50:
                            raise RuntimeError("A denied request stranded the hosted owning callback or its selected vehicle")
                        print("PASS: hosted native service writes completed for the original company; foreign read-only "
                              f"view and formatted UTF-8 ownership denial retained the vehicle policy ({owner_name})")
                        intro_request(124)
                        wait_for_mode(0)
                        return 0

                    if args.native_command_errors_only:
                        owner_name = "São Tomé Électrique"
                        intro_request(112, filename=owner_name)
                        if (state.status, state.command_result, state.command_error) != (4, 1, 0xFFFF):
                            raise RuntimeError("Could not give the other company its UTF-8 fixture name")
                        intro_request(1, x=1, y=1, request_width=128, request_height=128)
                        if not any(row.type == 1 and (row.flags & 0x06) == 0x06
                                   for row in state.road_types[:state.road_type_count]):
                            raise RuntimeError("Hosted error fixture did not introduce stock tram track")
                        ground = {(row.x, row.y) for row in state.tiles[:state.tile_count]
                                  if row.tile_type == 0 and row.slope == 0 and row.owner == 16
                                  and row.reserved & 7 in (0, 1) and 3 < row.x < 124 and 3 < row.y < 124}
                        site = next(((x, y) for x, y in sorted(ground)
                                     if (x + 1, y) in ground and (x + 2, y) in ground), None)
                        if site is None:
                            raise RuntimeError("No clear three-tile site for the native command error fixture")
                        x, y = site
                        intro_request(4, x, y, argument=0x101, request_width=x, request_height=y)
                        if (state.status, state.command_result, state.command_error) != (4, 1, 0xFFFF):
                            raise RuntimeError(f"Could not build the other company's single tram bit: {state.command_error:#x}")

                        intro_request(120, argument=original_host_company)
                        wait_for_host_company(original_host_company, "native error fixture company join")
                        intro_request(1, x=1, y=1, request_width=128, request_height=128)
                        network_before_cash = int(state.company_money)
                        network_before_tiles = [(t.x, t.y, t.corner_north_height, t.corner_east_height, t.corner_south_height, t.corner_west_height) for t in state.tiles[:state.tile_count]]
                        candidates = {(t.x, t.y): t.corner_north_height for t in state.tiles[:state.tile_count] if t.tile_type == 0 and t.owner == 16}
                        pair = next((((a, b), (a + 1, b)) for (a, b), height in candidates.items() if (a + 1, b) in candidates and candidates[(a + 1, b)] != height), None)
                        if pair is None:
                            raise RuntimeError("No uneven clear pair for hosted LevelLand estimate")
                        intro_request(158, *pair[0], argument=0, request_width=pair[1][0], request_height=pair[1][1])
                        if state.status != 4:
                            raise RuntimeError("Hosted LevelLand estimate did not complete")
                        intro_request(1, x=1, y=1, request_width=128, request_height=128)
                        network_after_tiles = [(t.x, t.y, t.corner_north_height, t.corner_east_height, t.corner_south_height, t.corner_west_height) for t in state.tiles[:state.tile_count]]
                        if network_before_cash != state.company_money or network_before_tiles != network_after_tiles:
                            raise RuntimeError("Hosted LevelLand estimate changed terrain or local company cash")
                        print("PASS: hosted LevelLand estimate preserved local-company cash and terrain")
                        intro_request(1, x, y, request_width=3, request_height=1)
                        before = TileRecord.from_buffer_copy(state.tiles[0])
                        money_before = int(state.company_money)
                        if (before.x, before.y, before.owner, before.signal_reserved & 0x0F) != (
                                x, y, created_host_company, 1):
                            raise RuntimeError("Fixture location does not have the other company's reversing bit")
                        for argument in (0x10100, 0x100):  # fee estimate and actual construction request
                            intro_request(4, x, y, argument=argument, request_width=x, request_height=y)
                            error_text = bytes(state.command_error_text).decode("utf-8")
                            if (state.status, state.command_result, state.command_error, state.command_cost) != (4, 0, 0xFAC, 0):
                                raise RuntimeError(f"Native ownership refusal changed its result, ID or cost: {error_text!r}")
                            if owner_name not in error_text or "(invalid parameter)" in error_text or state.command_extra_error_text:
                                raise RuntimeError(f"Native ownership refusal read {error_text!r}; expected owner {owner_name!r}")
                        intro_request(1, x, y, request_width=3, request_height=1)
                        if tile_record_fields_differ(before, state.tiles[0]) or state.company_money != money_before:
                            raise RuntimeError("Native ownership refusal changed the tram tile or local company balance")

                        # Success clears both message buffers. Repeating a stock rail piece
                        # then returns a parameter-free native error in both command modes.
                        intro_request(2, x + 1, y, argument=0)
                        if (state.status, state.command_result, state.command_error) != (4, 1, 0xFFFF) or (
                            state.command_error_text or state.command_extra_error_text
                        ):
                            raise RuntimeError("A successful rail command kept the previous ownership text")
                        for argument in (1 << 16, 0):
                            intro_request(2, x + 1, y, argument=argument)
                            if (state.status, state.command_result) != (4, 0) or (
                                b"already built" not in state.command_error_text or state.command_extra_error_text
                            ):
                                raise RuntimeError(f"Unparameterized rail error changed: {state.command_error_text!r}")
                        intro_request(2, x + 2, y, argument=1 << 16)
                        if (state.status, state.command_result, state.command_error) != (4, 1, 0xFFFF) or (
                            state.command_error_text or state.command_extra_error_text
                        ):
                            raise RuntimeError("A successful quote kept the previous rail error text")
                        print(f"PASS: hosted quote and mutation kept owner {owner_name!r}, native error ID and cost; "
                              "ordinary errors and success clearing round-tripped")
                        intro_request(124)
                        wait_for_mode(0)
                        return 0

                    intro_request(138, x=hosted_sign_id, y=255, filename="Hosted sign", argument=state.sign_revision,
                                  expected_map_generation=host_sign_generation)
                    if state.status != 4 or state.command_result != 1:
                        raise RuntimeError(f"Native host denied an editable ordinary sign from another company: {state.command_error:#x}")

                    intro_request(120, argument=original_host_company)
                    if state.command_result != 1:
                        raise RuntimeError("OpenTTD rejected the hosted local player's join request")
                    wait_for_host_company(original_host_company, "join")
                    intro_request(136, y=512, expected_map_generation=host_sign_generation)
                    joined_sign = next((row for row in state.signs[:state.sign_count] if row.id == hosted_sign_id), None)
                    joined_sign_revision = int(state.sign_revision)
                    if state.status != 24 or joined_sign is None or not joined_sign.flags & 1:
                        raise RuntimeError("Hosted company did not receive the existing sign with its edit permission")
                    intro_request(120, argument=0xFF)
                    if state.command_result != 1:
                        raise RuntimeError("OpenTTD rejected the hosted local player's return to spectators")
                    wait_for_host_company(0xFF, "return to spectators")
                    intro_request(136, y=512, expected_map_generation=host_sign_generation)
                    sign = next((row for row in state.signs[:state.sign_count] if row.id == hosted_sign_id), None)
                    if (state.status != 24 or state.sign_revision == joined_sign_revision or sign is None or sign.flags & 1 or
                            sign.owner != created_host_company or sign.name != b"Hosted sign"):
                        raise RuntimeError("Hosted spectator did not invalidate the editable sign listing after a role change")
                    intro_request(138, x=hosted_sign_id, y=255, filename="Spectator", argument=state.sign_revision,
                                  expected_map_generation=host_sign_generation)
                    if state.status != 4 or state.command_result != 0 or state.command_error != INVALID_REQUEST:
                        raise RuntimeError("Native host accepted a sign edit from a spectator")
                    print("PASS: hosted native sign used stock network completion, allowed ordinary company edit, and rejected spectator edit")
                    print("PASS: hosted local player moved between company and spectators through native server authority")
                    with socket.create_connection(("127.0.0.1", host_fixture_port), timeout=2):
                        pass
                    intro_request(124)
                    menu_deadline = time.monotonic() + 30
                    while time.monotonic() < menu_deadline:
                        intro_request(64)
                        if (state.native_game_mode & 0xFF) == 0 and not state.multiplayer_is_server:
                            break
                        time.sleep(0.2)
                    if (state.native_game_mode & 0xFF) != 0 or state.native_game_mode & 0x100 or state.multiplayer_is_server:
                        raise RuntimeError("Stop hosted game did not return OpenTTD to menu and clear server state")
                    try:
                        with socket.create_connection(("127.0.0.1", host_fixture_port), timeout=0.3):
                            raise RuntimeError("Hosted server listener remained open after returning to menu")
                    except OSError:
                        pass
                    print("PASS: client-port and admin-port failures surfaced without false hosting; partial game listener was released; local host start/stop released listener")
                    return 0
                if args.multiplayer_discovery_only or args.multiplayer_internet_discovery_only:
                    source = 1 if args.multiplayer_discovery_only else 0
                    label = "LAN" if args.multiplayer_discovery_only else "Internet"
                    intro_request(118, argument=source)
                    generation = state.multiplayer_server_generation
                    if (state.multiplayer_server_source != source or
                            state.multiplayer_server_state not in (1, 2) or generation == 0):
                        raise RuntimeError(
                            f"OpenTTD returned invalid {label} discovery state: "
                            f"state={state.multiplayer_server_state}, source={state.multiplayer_server_source}, "
                            f"generation={generation}"
                        )
                    # The native page request's Y field fences requests to the search that produced the rows.
                    intro_request(119, x=0, y=generation - 1, request_width=64, expect_failure=True)
                    discovery_deadline = time.monotonic() + (15.0 if source == 1 else 25.0)
                    while time.monotonic() < discovery_deadline:
                        intro_request(119, x=0, y=generation, request_width=64)
                        if state.multiplayer_server_state == 2:
                            break
                        if state.multiplayer_server_state == 3:
                            raise RuntimeError(f"OpenTTD reported {label} server discovery failure")
                        if state.multiplayer_server_state != 1:
                            raise RuntimeError(f"OpenTTD returned invalid LAN discovery state {state.multiplayer_server_state}")
                        time.sleep(0.25)
                    if state.multiplayer_server_state != 2:
                        raise TimeoutError(f"OpenTTD {label} server discovery did not reach Ready")
                    count = state.multiplayer_server_count
                    total = state.multiplayer_server_total_count
                    if (state.multiplayer_server_source != source or state.multiplayer_server_generation != generation or
                            state.multiplayer_server_offset != 0 or
                            count != min(64, total) or state.multiplayer_servers_truncated not in (0, 1)):
                        raise RuntimeError(
                            f"OpenTTD returned inconsistent multiplayer server page: "
                            f"count={count}, total={total}, offset={state.multiplayer_server_offset}, "
                            f"truncated={state.multiplayer_servers_truncated}"
                        )
                    for index in range(count):
                        row = MultiplayerServerRecord.from_buffer_copy(state.multiplayer_servers[index])
                        if row.status > MULTIPLAYER_SERVER_STATUS_MAX or row.flags & ~MULTIPLAYER_SERVER_FLAG_MASK:
                            raise RuntimeError(f"OpenTTD returned invalid server status/flags at row {index}")
                        for field_name, capacity in (("address", 128), ("server_name", 128), ("revision", 48)):
                            field_offset = getattr(MultiplayerServerRecord, field_name).offset
                            field_bytes = ctypes.string_at(ctypes.addressof(row) + field_offset, capacity)
                            if b"\0" not in field_bytes:
                                raise RuntimeError(f"OpenTTD returned an unterminated {field_name} at row {index}")
                    if state.multiplayer_servers_truncated != int(count < total):
                        raise RuntimeError("OpenTTD multiplayer server truncated flag disagrees with page totals")
                    next_page_result = ""
                    if count < total:
                        first_addresses = {bytes(row.address) for row in state.multiplayer_servers[:count]}
                        intro_request(119, x=count, y=generation, request_width=64)
                        next_count = state.multiplayer_server_count
                        next_total = state.multiplayer_server_total_count
                        next_addresses = {bytes(row.address) for row in state.multiplayer_servers[:next_count]}
                        if (state.multiplayer_server_generation != generation or state.multiplayer_server_offset != count or
                                state.multiplayer_server_source != source or next_total != total or
                                next_count != min(64, next_total - count) or first_addresses & next_addresses or
                                state.multiplayer_servers_truncated != int(count + next_count < next_total)):
                            raise RuntimeError(
                                f"OpenTTD returned an inconsistent second {label} server page: "
                                f"offset={state.multiplayer_server_offset}, count={next_count}/{next_total}, "
                                f"generation={state.multiplayer_server_generation}"
                            )
                        next_page_result = f" and {next_count} on the second"
                    if total < 0x7FFFFFFF:
                        intro_request(119, x=total + 1, y=generation, request_width=64, expect_failure=True)
                    print(
                        f"PASS: native {label} discovery reached Ready in generation {generation} and "
                        f"published {count}/{total} server records on the first page{next_page_result}; "
                        "stale and out-of-range pages were rejected"
                    )
                    return 0
                company_default = next((state.native_game_options[i] for i in range(state.native_game_option_count)
                    if bytes(state.native_game_options[i].name).split(b"\0", 1)[0].decode("utf-8") == "company.engine_renew"), None)
                if company_default is None or not company_default.flags & (1 << 9) or not company_default.flags & 1:
                    raise RuntimeError("OpenTTD intro menu did not expose editable company settings defaults")
                original_company_default = company_default.value
                selected_company_default = 0 if original_company_default else 1
                intro_request(67, selected_company_default, argument=4, setting_name="company.engine_renew")
                if state.highscore_count != 20:
                    raise RuntimeError(f"OpenTTD intro highscore query returned {state.highscore_count} records, expected 20")
                if any(record.profile > 3 for record in state.highscores[:state.highscore_count]):
                    raise RuntimeError("OpenTTD returned an invalid highscore profile")
                intro_request(97, 0, 0, argument=128)
                original_newgame_set = [(state.newgrfs[i].grfid, bytes(state.newgrfs[i].md5sum))
                                         for i in range(state.newgrf_count)]
                intro_request(97, 0, 1, argument=128)
                installed_rows = [NewGRFRecord.from_buffer_copy(state.newgrfs[i]) for i in range(state.newgrf_count)]
                valid_rows = []
                seen_newgrf_ids = {grfid for grfid, _ in original_newgame_set}
                for record in installed_rows:
                    if record.flags & ((1 << 0) | (1 << 1)) or record.grfid in seen_newgrf_ids:
                        continue
                    valid_rows.append(record)
                    seen_newgrf_ids.add(record.grfid)
                if args.intro_startup:
                    def fixture_name(record: NewGRFRecord) -> str:
                        return bytes(record.filename).split(b"\0", 1)[0].decode("utf-8", errors="replace").lower()

                    fixture_names = ("ttd3d_parameter_fixture.grf", "ttd3d_legacy_fixture.grf")
                    found_fixture_names = {fixture_name(record) for record in valid_rows}
                    if any(name not in found_fixture_names for name in fixture_names):
                        raise RuntimeError(f"OpenTTD did not discover both isolated NewGRF parameter fixtures: {sorted(found_fixture_names)}")
                    valid_rows.sort(key=lambda record: fixture_names.index(fixture_name(record))
                                    if fixture_name(record) in fixture_names else len(fixture_names))
                if len(valid_rows) >= 2:
                    intro_request(98, 0, valid_rows[0].catalog_index)
                    intro_request(98, 0, valid_rows[1].catalog_index)
                    intro_request(97, 0, 0, argument=128)
                    staged = [(state.newgrfs[i].grfid, bytes(state.newgrfs[i].md5sum))
                              for i in range(state.newgrf_count)]
                    expected = original_newgame_set + [
                        (valid_rows[0].grfid, bytes(valid_rows[0].md5sum)),
                        (valid_rows[1].grfid, bytes(valid_rows[1].md5sum))]
                    if staged != expected:
                        raise RuntimeError("Adding installed NewGRFs did not append the selected configurations in order")
                    first_added = len(original_newgame_set)
                    parameters_verified = 0
                    for active_index, installed_record in ((first_added, valid_rows[0]), (first_added + 1, valid_rows[1])):
                        parameters, parameter_flags = read_newgrf_parameters(active_index)
                        if len(parameters) != installed_record.parameter_count:
                            raise RuntimeError("Installed and active NewGRF parameter counts disagree")
                        if args.intro_startup and "ttd3d_parameter_fixture.grf" in bytes(installed_record.filename).split(b"\0", 1)[0].decode("utf-8", errors="replace").lower():
                            if len(parameters) != 2 or not (parameter_flags & 1):
                                raise RuntimeError("Action 14 fixture did not publish both parameter rows")
                            integer_parameter, boolean_parameter = parameters
                            integer_name = bytes(integer_parameter.name).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                            integer_description = bytes(integer_parameter.description).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                            boolean_name = bytes(boolean_parameter.name).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                            boolean_description = bytes(boolean_parameter.description).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                            if (integer_parameter.value, integer_parameter.default_value, integer_parameter.minimum,
                                    integer_parameter.maximum, integer_parameter.type) != (4, 4, 2, 9, 0):
                                raise RuntimeError("Action 14 integer current/default value, range, or type did not match the fixture")
                            if (boolean_parameter.value, boolean_parameter.default_value, boolean_parameter.minimum,
                                    boolean_parameter.maximum, boolean_parameter.type) != (1, 1, 0, 0xFFFFFFFF, 1):
                                actual_boolean_metadata = (boolean_parameter.value, boolean_parameter.default_value,
                                                           boolean_parameter.minimum, boolean_parameter.maximum,
                                                           boolean_parameter.type)
                                raise RuntimeError(f"Action 14 boolean metadata did not match the fixture: {actual_boolean_metadata}")
                            if "Integer Fixture Value" not in integer_name or "round trips" not in integer_description:
                                raise RuntimeError("Action 14 integer name or description did not resolve from NewGRF text")
                            if "Boolean Fixture Toggle" not in boolean_name or "toggle round trips" not in boolean_description:
                                raise RuntimeError("Action 14 boolean name or description did not resolve from NewGRF text")
                            for parameter, low_request, low_result, high_request, high_result in (
                                    (integer_parameter, 0, 2, 100, 9),):
                                for requested, expected_value in ((low_request, low_result), (high_request, high_result)):
                                    intro_request(98, 6, active_index, argument=requested, request_width=parameter.index)
                                    clamped, _ = read_newgrf_parameters(active_index)
                                    if clamped[parameter.index].value != expected_value:
                                        raise RuntimeError("OpenTTD did not clamp the Action 14 integer value to its native range")
                                intro_request(98, 6, active_index, argument=parameter.value, request_width=parameter.index)
                        if parameters:
                            parameter = parameters[0]
                            candidate = (0 if parameter.value else 1) if parameter.type == 1 else (
                                parameter.value + 1 if parameter.value < parameter.maximum else
                                parameter.value - 1 if parameter.value > parameter.minimum else parameter.value)
                            if candidate != parameter.value:
                                intro_request(98, 6, active_index, argument=candidate, request_width=parameter.index)
                                changed, _ = read_newgrf_parameters(active_index)
                                if changed[0].value != candidate:
                                    raise RuntimeError("OpenTTD did not retain the staged NewGRF parameter update")
                                intro_request(98, 6, active_index, argument=parameter.value, request_width=parameter.index)
                                restored_parameters, _ = read_newgrf_parameters(active_index)
                                if restored_parameters[0].value != parameter.value:
                                    raise RuntimeError("OpenTTD did not restore the original staged NewGRF parameter value")
                            parameters_verified += len(parameters)
                        elif not (parameter_flags & 1):
                            intro_request(98, 7, active_index)
                            legacy_parameters, _ = read_newgrf_parameters(active_index)
                            if len(legacy_parameters) != 1:
                                raise RuntimeError("Adding a legacy NewGRF parameter did not create one editable row")
                            intro_request(98, 6, active_index, argument=42, request_width=0)
                            changed, _ = read_newgrf_parameters(active_index)
                            if changed[0].value != 42:
                                raise RuntimeError("OpenTTD did not retain an edited legacy NewGRF parameter")
                            intro_request(98, 6, active_index, argument=0, request_width=0)
                            intro_request(98, 8, active_index)
                            legacy_parameters, _ = read_newgrf_parameters(active_index)
                            if legacy_parameters:
                                raise RuntimeError("Removing the final legacy NewGRF parameter left a row behind")
                            parameters_verified += 1
                    intro_request(98, 3, first_added)
                    intro_request(97, 0, 0, argument=128)
                    reordered = [(state.newgrfs[i].grfid, bytes(state.newgrfs[i].md5sum))
                                 for i in range(state.newgrf_count)]
                    if reordered != original_newgame_set + expected[-2:][::-1]:
                        raise RuntimeError("NewGRF move-down did not reorder the staged configuration")
                    intro_request(98, 2, first_added + 1)
                    intro_request(98, 1, first_added)
                    intro_request(97, 0, 0, argument=128)
                    after_remove = [(state.newgrfs[i].grfid, bytes(state.newgrfs[i].md5sum))
                                    for i in range(state.newgrf_count)]
                    if after_remove != original_newgame_set + expected[-1:]:
                        raise RuntimeError("Removing a staged NewGRF did not preserve the remaining set")
                    intro_request(98, 5)
                    intro_request(97, 0, 0, argument=128)
                    restored = [(state.newgrfs[i].grfid, bytes(state.newgrfs[i].md5sum))
                                for i in range(state.newgrf_count)]
                    if restored != original_newgame_set:
                        raise RuntimeError("Discarding staged NewGRFs changed the committed active New Game set")
                    print(f"PASS: NewGRF staging add, reorder, remove, discard, and parameter validation preserved the committed set ({parameters_verified} parameter rows inspected)")
                elif valid_rows:
                    intro_request(98, 0, valid_rows[0].catalog_index)
                    intro_request(98, 5)
                    intro_request(97, 0, 0, argument=128)
                    restored = [(state.newgrfs[i].grfid, bytes(state.newgrfs[i].md5sum))
                                for i in range(state.newgrf_count)]
                    if restored != original_newgame_set:
                        raise RuntimeError("Discarding staged NewGRFs changed the committed active New Game set")
                    print("PASS: NewGRF staging add and discard preserved the committed New Game set")
                else:
                    print("PASS: NewGRF catalog is readable; no valid installed GRF fixture was available to exercise staging")

                if args.online_content_only or args.online_catalog_only:
                    intro_request(100)
                    if state.status != 4 or state.command_result != 1:
                        raise RuntimeError(f"OpenTTD rejected the BaNaNaS content refresh: status={state.status}, result={state.command_result}")

                    def read_content_page(offset: int) -> tuple[int, int, list[NewGRFContentRecord]]:
                        intro_request(101, offset, argument=128)
                        if state.status != 16 or state.newgrf_content_offset != offset or state.newgrf_content_count > 128:
                            raise RuntimeError("OpenTTD returned inconsistent online NewGRF catalog paging")
                        page = [NewGRFContentRecord.from_buffer_copy(state.newgrf_content[i])
                                for i in range(state.newgrf_content_count)]
                        if state.newgrf_content_count > state.newgrf_content_total_count - min(offset, state.newgrf_content_total_count):
                            raise RuntimeError("OpenTTD online NewGRF page exceeds its reported total")
                        return state.newgrf_content_state, state.newgrf_content_total_count, page

                    content_deadline = time.monotonic() + 90
                    content_state = 1
                    content_total = 0
                    content_first_page: list[NewGRFContentRecord] = []
                    while time.monotonic() < content_deadline:
                        content_state, content_total, content_first_page = read_content_page(0)
                        if content_state in (2, 3):
                            break
                        time.sleep(0.25)
                    if content_state == 3:
                        raise RuntimeError("OpenTTD could not connect to the BaNaNaS NewGRF content service")
                    if content_state != 2:
                        raise TimeoutError(f"BaNaNaS NewGRF catalog did not settle within 90 seconds: state={content_state}, total={content_total}")

                    online_content = list(content_first_page)
                    while len(online_content) < content_total:
                        page_state, next_total, page = read_content_page(len(online_content))
                        if page_state != 2 or next_total != content_total or not page:
                            raise RuntimeError("OpenTTD online NewGRF catalog changed or stopped during paging")
                        online_content.extend(page)
                    content_ids = [record.content_id for record in online_content]
                    if len(set(content_ids)) != len(content_ids):
                        raise RuntimeError("OpenTTD online NewGRF catalog contained duplicate server IDs")
                    downloadable = [(index, record) for index, record in enumerate(online_content)
                                    if record.state == 0 and record.file_size > 0]
                    if not downloadable:
                        raise RuntimeError("BaNaNaS catalog contained no downloadable NewGRF for isolated verification")
                    selected_index, selected_record = min(downloadable, key=lambda item: item[1].file_size)
                    selected_offset = (selected_index // 128) * 128
                    intro_request(102, argument=selected_record.content_id, request_width=1)
                    if state.status != 4 or state.command_result != 1:
                        raise RuntimeError("OpenTTD rejected selecting a downloadable NewGRF")
                    _, _, selected_page = read_content_page(selected_offset)
                    selected_matches = [row for row in selected_page if row.content_id == selected_record.content_id]
                    if not selected_matches or selected_matches[0].state != 1:
                        raise RuntimeError("OpenTTD did not reflect the selected online NewGRF in its native state")
                    if args.online_catalog_only:
                        print(f"PASS: BaNaNaS listed {content_total} NewGRFs and selected content ID "
                              f"{selected_record.content_id} ({selected_record.file_size} bytes), GRFID "
                              f"{selected_record.grfid:08X}", flush=True)
                        online_content_completed = True
                        return 0

                    intro_request(103)
                    if state.status != 4 or state.command_result != 1:
                        raise RuntimeError("OpenTTD did not start downloading the selected NewGRF and dependency set")
                    if state.newgrf_content_download_total_files == 0 or state.newgrf_content_state != 4:
                        raise RuntimeError("OpenTTD did not publish the native NewGRF download state and file count")
                    download_deadline = time.monotonic() + args.online_download_timeout
                    while time.monotonic() < download_deadline:
                        content_state = state.newgrf_content_state
                        if content_state in (5, 6):
                            break
                        time.sleep(0.25)
                    if content_state != 5:
                        raise TimeoutError(
                            f"OpenTTD NewGRF download did not complete: state={content_state}, "
                            f"files={state.newgrf_content_download_completed_files}/"
                            f"{state.newgrf_content_download_total_files}, bytes="
                            f"{state.newgrf_content_downloaded_bytes}/"
                            f"{state.newgrf_content_download_total_bytes}"
                        )
                    if state.newgrf_content_download_completed_files != state.newgrf_content_download_total_files:
                        raise RuntimeError("OpenTTD marked the download complete before all selected dependencies finished")
                    completed_download_files = state.newgrf_content_download_completed_files
                    downloaded_archives = list((temp_path / "content_download" / "newgrf").glob("*.tar"))
                    if len(downloaded_archives) < completed_download_files:
                        raise RuntimeError("OpenTTD reported completion but did not retain each downloaded NewGRF archive")
                    expected_grfid = f"{selected_record.grfid:08x}"
                    selected_archive_found = False
                    for archive_path in downloaded_archives:
                        if not archive_path.name.lower().startswith(expected_grfid):
                            continue
                        try:
                            with tarfile.open(archive_path, mode="r:") as archive:
                                selected_archive_found |= any(
                                    member.isfile()
                                    and Path(member.name).suffix.lower() == ".grf"
                                    for member in archive.getmembers()
                                )
                        except (tarfile.TarError, OSError) as exc:
                            raise RuntimeError(f"OpenTTD retained an invalid NewGRF tar archive: {archive_path}") from exc
                    if not selected_archive_found:
                        raise RuntimeError(f"OpenTTD did not retain a valid tar member for selected GRFID {selected_record.grfid:08X}")
                    intro_request(100)
                    if state.status != 4 or state.command_result != 1:
                        raise RuntimeError("OpenTTD rejected the post-download BaNaNaS refresh")
                    refreshed_state = 1
                    refreshed_total = 0
                    refreshed_first_page: list[NewGRFContentRecord] = []
                    refresh_deadline = time.monotonic() + 60
                    while time.monotonic() < refresh_deadline:
                        refreshed_state, refreshed_total, refreshed_first_page = read_content_page(0)
                        if refreshed_state in (2, 3):
                            break
                        time.sleep(0.25)
                    if refreshed_state != 2:
                        raise TimeoutError(f"BaNaNaS post-download refresh did not settle: state={refreshed_state}")
                    refreshed_content = list(refreshed_first_page)
                    while len(refreshed_content) < refreshed_total:
                        page_state, next_total, page = read_content_page(len(refreshed_content))
                        if page_state != 2 or next_total != refreshed_total or not page:
                            raise RuntimeError("OpenTTD post-download content refresh changed while paging")
                        refreshed_content.extend(page)
                    installed_matches = [row for row in refreshed_content if row.content_id == selected_record.content_id]
                    if len(installed_matches) != 1 or installed_matches[0].state != 3:
                        raise RuntimeError("OpenTTD's deferred NewGRF scan did not mark the downloaded archive as already installed")
                    print(f"PASS: BaNaNaS listed {content_total} NewGRFs, selected {selected_record.grfid:08X}, and downloaded {completed_download_files} valid NewGRF archive(s); post-refresh state is already installed")
                    online_content_completed = True
                    return 0
                if args.multiplayer_join or args.multiplayer_lobby_fixture:
                    if args.multiplayer_lobby_fixture:
                        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
                            probe.bind(("127.0.0.1", 0))
                            server_port = probe.getsockname()[1]
                        args.multiplayer_join = f"127.0.0.1:{server_port}"
                        multiplayer_server_stdout = (temp_path / "multiplayer-server.stdout.log").open("wb")
                        multiplayer_server_stderr = (temp_path / "multiplayer-server.stderr.log").open("wb")
                        server_token = secrets.token_hex(16) if instance_token else None
                        server_config = temp_path / (f"ttd3d-{server_token}.cfg" if server_token else "multiplayer-server.cfg")
                        server_config_settings = ['server_name = "TTD3D TCP metadata fixture"']
                        if args.multiplayer_password_fixture:
                            server_config_settings.append('server_password = "TTD3D-local-fixture-secret"')
                        server_config.write_text("[network]\n" + "\n".join(server_config_settings) + "\n", encoding="utf-8")
                        server_command = [str(exe), "-D", args.multiplayer_join, "-c", str(server_config), "-G", str(0x5A17)]
                        server_env = child_env.copy()
                        if instance_token:
                            server_env["TTD3D_BRIDGE_INSTANCE"] = server_token
                        multiplayer_server_process = subprocess.Popen(
                            server_command, cwd=runtime, stdout=multiplayer_server_stdout,
                            stderr=multiplayer_server_stderr, env=server_env,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                        )
                        server_ready_deadline = time.monotonic() + 30
                        while time.monotonic() < server_ready_deadline:
                            if multiplayer_server_process.poll() is not None:
                                raise RuntimeError(f"Temporary OpenTTD server exited early with code {multiplayer_server_process.returncode}")
                            try:
                                with socket.create_connection(("127.0.0.1", server_port), timeout=0.25):
                                    break
                            except OSError:
                                time.sleep(0.1)
                        else:
                            raise TimeoutError(f"Temporary OpenTTD server did not listen on {args.multiplayer_join}")
                    intro_request(64)
                    intro_request(125, request_width=64, expect_failure=True)
                    intro_request(125, x=0, request_width=64, filename=args.multiplayer_join)

                    def read_server_page() -> list[MultiplayerServerRecord]:
                        intro_request(119, x=0, request_width=64)
                        return [MultiplayerServerRecord.from_buffer_copy(state.multiplayer_servers[index])
                                for index in range(state.multiplayer_server_count)]

                    metadata_deadline = time.monotonic() + 20
                    metadata_row = None
                    expected_server_name = "TTD3D TCP metadata fixture"
                    while time.monotonic() < metadata_deadline:
                        rows = read_server_page()
                        metadata_row = next((row for row in rows if row.address.decode("utf-8", errors="replace") == args.multiplayer_join), None)
                        if metadata_row is not None and not metadata_row.flags & 1:
                            break
                        time.sleep(0.1)
                    if metadata_row is None or metadata_row.flags & 1:
                        raise TimeoutError(f"OpenTTD TCP metadata refresh did not settle for {args.multiplayer_join}")
                    if metadata_row.status != 1:
                        raise RuntimeError(f"OpenTTD TCP metadata refresh returned status={metadata_row.status} for live server")
                    if metadata_row.server_name.decode("utf-8", errors="replace") != expected_server_name:
                        raise RuntimeError(f"OpenTTD TCP metadata refresh returned server name {metadata_row.server_name!r}, expected {expected_server_name!r}")
                    if not metadata_row.revision.startswith(b"16.0") or not (0 < metadata_row.map_width <= 2048 and 0 < metadata_row.map_height <= 2048):
                        raise RuntimeError(
                            f"OpenTTD TCP metadata refresh returned invalid revision/map metadata: "
                            f"revision={metadata_row.revision!r}, map={metadata_row.map_width}x{metadata_row.map_height}")
                    if (metadata_row.calendar_date <= 0 or metadata_row.clients_max < 2 or
                            metadata_row.companies_max < 1 or metadata_row.clients_on > metadata_row.clients_max or
                            metadata_row.companies_on > metadata_row.companies_max or
                            metadata_row.spectators_on > metadata_row.clients_on):
                        raise RuntimeError(
                            f"OpenTTD TCP metadata refresh returned invalid calendar/client/company fields: "
                            f"date={metadata_row.calendar_date}, clients={metadata_row.clients_on}/{metadata_row.clients_max}, "
                            f"companies={metadata_row.companies_on}/{metadata_row.companies_max}, "
                            f"spectators={metadata_row.spectators_on}")

                    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as offline_probe:
                        offline_probe.bind(("127.0.0.1", 0))
                        offline_port = offline_probe.getsockname()[1]
                    offline_address = f"127.0.0.1:{offline_port}"
                    intro_request(125, x=0, request_width=64, filename=offline_address)
                    offline_deadline = time.monotonic() + 20
                    offline_row = None
                    while time.monotonic() < offline_deadline:
                        rows = read_server_page()
                        offline_row = next((row for row in rows if row.address.decode("utf-8", errors="replace") == offline_address), None)
                        if offline_row is not None and offline_row.status == 0 and not offline_row.flags & 1:
                            break
                        time.sleep(0.1)
                    if offline_row is None or offline_row.status != 0 or offline_row.flags & 1:
                        raise RuntimeError(f"OpenTTD TCP metadata refresh did not mark the closed server {offline_address} Offline")
                    print(
                        f"PASS: native TCP server metadata refresh returned {metadata_row.server_name.decode('utf-8')!r}, "
                        f"revision={metadata_row.revision.decode('utf-8')}, map={metadata_row.map_width}x{metadata_row.map_height}; "
                        f"closed address transitioned to Offline")
                    previous_attempt_id = state.multiplayer.attempt_id
                    expected_attempt_id = (previous_attempt_id + 1) & 0xFFFFFFFF
                    if expected_attempt_id == 0:
                        expected_attempt_id = 1
                    intro_request(105, argument=1 if args.multiplayer_spectator else 0,
                                  filename=args.multiplayer_join, setting_name=args.multiplayer_password,
                                  client_name=args.multiplayer_client_name)
                    if state.multiplayer.attempt_id != expected_attempt_id:
                        raise RuntimeError(
                            f"Multiplayer connect did not increment attempt_id: {previous_attempt_id} -> "
                            f"{state.multiplayer.attempt_id}, expected {expected_attempt_id}")
                    if args.multiplayer_password_fixture:
                        def wait_for_password_challenge(attempt_id: int, timeout: float = 15.0) -> None:
                            challenge_deadline = time.monotonic() + timeout
                            while time.monotonic() < challenge_deadline:
                                intro_request(64)
                                if state.multiplayer.attempt_id != attempt_id:
                                    raise RuntimeError("Password challenge unexpectedly changed the native connection attempt ID")
                                if state.multiplayer.state == MULTIPLAYER_PASSWORD_REQUIRED:
                                    return
                                if state.multiplayer.state == MULTIPLAYER_FAILED:
                                    raise RuntimeError(f"Password-protected fixture failed before asking for a password: error={state.multiplayer.error}")
                                time.sleep(0.1)
                            raise TimeoutError("Password-protected fixture did not publish PasswordRequired")

                        wait_for_password_challenge(expected_attempt_id)
                        intro_request(117, setting_name="TTD3D-wrong-fixture-password")
                        wrong_password_deadline = time.monotonic() + 20
                        while time.monotonic() < wrong_password_deadline:
                            intro_request(64)
                            if state.multiplayer.attempt_id != expected_attempt_id:
                                raise RuntimeError("Wrong-password handling changed the connection attempt ID")
                            failed_and_disconnected = state.multiplayer.state == MULTIPLAYER_FAILED and not (state.native_game_mode & 0x100)
                            if failed_and_disconnected:
                                break
                            time.sleep(0.1)
                        else:
                            raise TimeoutError("Wrong challenge password did not fail and fully disconnect the native client")
                        previous_attempt_id = state.multiplayer.attempt_id
                        expected_attempt_id = (previous_attempt_id + 1) & 0xFFFFFFFF or 1
                        intro_request(105, argument=1, filename=args.multiplayer_join,
                                      client_name=args.multiplayer_client_name)
                        if state.multiplayer.attempt_id != expected_attempt_id:
                            raise RuntimeError("Retry after wrong challenge password did not begin a fresh native attempt")
                        wait_for_password_challenge(expected_attempt_id)
                        intro_request(117, setting_name="TTD3D-local-fixture-secret")
                        if state.multiplayer.attempt_id != expected_attempt_id:
                            raise RuntimeError("Correct in-place challenge response changed the native connection attempt ID")
                        print("PASS: wrong server-password challenge failed disconnected; a fresh attempt accepted the correct in-place challenge response")
                    join_deadline = time.monotonic() + (20 if args.multiplayer_expect_failure else 60)
                    while time.monotonic() < join_deadline:
                        intro_request(64)
                        networked = bool(state.native_game_mode & 0x100)
                        synchronized = state.map_width >= 16 and state.map_height >= 16 and (
                            args.multiplayer_spectator or state.company_valid != 0)
                        if state.multiplayer.attempt_id != expected_attempt_id:
                            raise RuntimeError(f"OpenTTD multiplayer status lost attempt_id {expected_attempt_id}; got {state.multiplayer.attempt_id}")
                        if state.multiplayer.state == MULTIPLAYER_FAILED:
                            if state.multiplayer.error == MULTIPLAYER_ERROR_NONE:
                                raise RuntimeError("OpenTTD reported a failed multiplayer join without an error code")
                            if not args.multiplayer_expect_failure:
                                raise RuntimeError(f"OpenTTD rejected the multiplayer join: bridge error={state.multiplayer.error}")
                            if networked:
                                raise RuntimeError(f"Failed multiplayer join left OpenTTD in network state: mode={state.native_game_mode}, map={state.map_width}x{state.map_height}")
                            print(f"PASS: OpenTTD rejected multiplayer join with native bridge error {state.multiplayer.error} and stayed disconnected from {args.multiplayer_join!r}")
                            return 0
                        if (state.multiplayer.state == MULTIPLAYER_CONNECTED and networked and synchronized):
                            if args.multiplayer_expect_failure:
                                raise RuntimeError("OpenTTD joined a server although the smoke expected join rejection")
                            intro_request(120, argument=0xFFFFFFFF, expect_failure=True)
                            intro_request(122, argument=3, expect_failure=True)
                            intro_request(64)
                            local_rows = [row for row in state.multiplayer_clients[:state.multiplayer_client_count]
                                          if row.client_id == state.multiplayer_local_client_id and row.flags & 1]
                            if state.multiplayer_local_client_id == 0 or len(local_rows) != 1:
                                raise RuntimeError("Connected multiplayer snapshot did not publish exactly one local client row")
                            local_row = local_rows[0]
                            if args.multiplayer_spectator and (local_row.company_id != 0xFF or not (local_row.flags & 2)):
                                raise RuntimeError("Spectator join did not publish the local client as spectating")
                            if args.multiplayer_reconnect_fixture:
                                if multiplayer_server_process is None:
                                    raise RuntimeError("Reconnect fixture did not retain the dedicated server process")
                                reconnect_attempt_id = state.multiplayer.attempt_id
                                send_dedicated_console_command(multiplayer_server_process, "restart current")
                                reconnect_deadline = time.monotonic() + 120
                                saw_reconnect_progress = False
                                rejoined = False
                                while time.monotonic() < reconnect_deadline:
                                    intro_request(64)
                                    if state.multiplayer.attempt_id != reconnect_attempt_id:
                                        raise RuntimeError(
                                            f"Automatic reconnect changed the bridge attempt ID: {reconnect_attempt_id} -> "
                                            f"{state.multiplayer.attempt_id}")
                                    reconnect_state = state.multiplayer.state
                                    if reconnect_state == MULTIPLAYER_CONNECTING:
                                        saw_reconnect_progress = True
                                    elif reconnect_state == MULTIPLAYER_FAILED:
                                        raise RuntimeError(
                                            f"Server reboot was published as terminal failure: error={state.multiplayer.error}")
                                    elif (saw_reconnect_progress and reconnect_state == MULTIPLAYER_CONNECTED and
                                          state.native_game_mode & 0x100 and state.multiplayer_local_client_id != 0):
                                        rejoined = True
                                        break
                                    time.sleep(0.1)
                                if not saw_reconnect_progress or not rejoined:
                                    raise TimeoutError(
                                        f"OpenTTD did not publish reconnect progress and rejoin; "
                                        f"progress={saw_reconnect_progress}, state={state.multiplayer.state}, "
                                        f"mode={state.native_game_mode}, attempt={state.multiplayer.attempt_id}")
                                rejoined_rows = [row for row in state.multiplayer_clients[:state.multiplayer_client_count]
                                                 if row.client_id == state.multiplayer_local_client_id and row.flags & 1]
                                if len(rejoined_rows) != 1 or rejoined_rows[0].company_id != 0xFF or not (rejoined_rows[0].flags & 2):
                                    raise RuntimeError("Automatic reconnect did not restore the client as a spectator")

                                send_dedicated_console_command(multiplayer_server_process, "quit")
                                shutdown_deadline = time.monotonic() + 20
                                while time.monotonic() < shutdown_deadline:
                                    intro_request(64)
                                    if state.multiplayer.attempt_id != reconnect_attempt_id:
                                        raise RuntimeError("Deliberate server shutdown changed the active bridge attempt ID")
                                    if state.multiplayer.state == MULTIPLAYER_FAILED and not (state.native_game_mode & 0x100):
                                        break
                                    time.sleep(0.1)
                                else:
                                    raise TimeoutError("Deliberate server shutdown did not become a terminal disconnected failure")
                                terminal_error = state.multiplayer.error
                                terminal_deadline = time.monotonic() + 3
                                while time.monotonic() < terminal_deadline:
                                    intro_request(64)
                                    if state.multiplayer.state != MULTIPLAYER_FAILED or state.multiplayer.error != terminal_error:
                                        raise RuntimeError("Deliberate server shutdown did not remain terminally Failed")
                                    time.sleep(0.1)
                                print(
                                    f"PASS: server reboot reconnected attempt {reconnect_attempt_id} without a terminal failure; "
                                    f"deliberate shutdown remained Failed (error={terminal_error})")
                                return 0
                            if args.multiplayer_reconnect_cancel_fixture:
                                if multiplayer_server_process is None:
                                    raise RuntimeError("Reconnect-cancel fixture did not retain the dedicated server process")
                                cancel_attempt_id = state.multiplayer.attempt_id
                                send_dedicated_console_command(multiplayer_server_process, "restart current")
                                cancel_deadline = time.monotonic() + 15
                                observed_reconnect_connecting = False
                                while time.monotonic() < cancel_deadline:
                                    if state.multiplayer.attempt_id != cancel_attempt_id:
                                        raise RuntimeError("Server reboot changed the bridge attempt ID before cancellation")
                                    if state.multiplayer.state == MULTIPLAYER_CONNECTING:
                                        observed_reconnect_connecting = True
                                        break
                                    if state.multiplayer.state == MULTIPLAYER_FAILED:
                                        raise RuntimeError(
                                            f"Server reboot failed before reconnect cancellation: error={state.multiplayer.error}")
                                    time.sleep(0.0005)
                                if not observed_reconnect_connecting:
                                    raise TimeoutError(
                                        "Could not observe the scheduled reconnect's Connecting state "
                                        f"before cancellation; state={state.multiplayer.state}, mode={state.native_game_mode}")

                                # ProcessRequest runs before OpenTTD decrements _network_reconnect,
                                # so issuing the bridge disconnect in this state cancels that native timer.
                                intro_request(106)
                                if state.multiplayer.attempt_id != cancel_attempt_id:
                                    raise RuntimeError("Disconnect during reconnect changed the active attempt ID")
                                if state.command_result != 1:
                                    raise RuntimeError(
                                        f"Disconnect during scheduled reconnect was not accepted: result={state.command_result}")
                                teardown_deadline = time.monotonic() + 5
                                while time.monotonic() < teardown_deadline:
                                    intro_request(64)
                                    if (state.multiplayer.state == MULTIPLAYER_DISCONNECTED and
                                            not (state.native_game_mode & 0x100)):
                                        break
                                    time.sleep(0.05)
                                else:
                                    raise TimeoutError(
                                        "Accepted reconnect cancellation did not settle to native Disconnected: "
                                        f"state={state.multiplayer.state}, mode={state.native_game_mode}")
                                cancel_stability_deadline = time.monotonic() + 3
                                while time.monotonic() < cancel_stability_deadline:
                                    intro_request(64)
                                    if state.multiplayer.attempt_id != cancel_attempt_id:
                                        raise RuntimeError("Cancelled reconnect changed the active attempt ID")
                                    if state.multiplayer.state != MULTIPLAYER_DISCONNECTED or state.native_game_mode & 0x100:
                                        raise RuntimeError(
                                            "Cancelled native reboot retry reconnected unexpectedly: "
                                            f"state={state.multiplayer.state}, mode={state.native_game_mode}")
                                    time.sleep(0.05)
                                print(
                                    f"PASS: disconnect cancelled the native reboot retry while Connecting; "
                                    f"attempt {cancel_attempt_id} stayed Disconnected")
                                return 0
                            if args.multiplayer_lobby_actions:
                                if not state.multiplayer_can_create_company:
                                    raise RuntimeError("Disposable lobby fixture did not allow spectator company creation")
                                intro_request(121)
                                company_deadline = time.monotonic() + 15
                                created_company_id = None
                                while time.monotonic() < company_deadline:
                                    intro_request(64)
                                    local_rows = [row for row in state.multiplayer_clients[:state.multiplayer_client_count]
                                                  if row.client_id == state.multiplayer_local_client_id and row.flags & 1]
                                    if len(local_rows) == 1 and local_rows[0].company_id != 0xFF:
                                        created_company_id = local_rows[0].company_id
                                        break
                                    time.sleep(0.1)
                                if created_company_id is None or not any(
                                        company.company_id == created_company_id
                                        for company in state.multiplayer_companies[:state.multiplayer_company_count]):
                                    raise TimeoutError("OpenTTD did not authoritatively add the spectator to its newly created company")

                                def check_chat_destination(destination_type: int, destination_id: int, marker: str) -> None:
                                    intro_request(122, argument=destination_type, request_width=destination_id,
                                                  chat_message=marker)
                                    chat_deadline = time.monotonic() + 10
                                    while time.monotonic() < chat_deadline:
                                        intro_request(64)
                                        if any(marker in bytes(row.message).decode("utf-8", errors="replace")
                                               for row in state.multiplayer_chat[:state.multiplayer_chat_count]):
                                            return
                                        time.sleep(0.1)
                                    raise TimeoutError(
                                        f"Native chat destination {destination_type} did not return through OpenTTD's formatted feed"
                                    )

                                check_chat_destination(0, 0, f"TTD3D lobby broadcast {expected_attempt_id}")
                                check_chat_destination(1, created_company_id, f"TTD3D lobby team {expected_attempt_id}")
                                check_chat_destination(2, state.multiplayer_local_client_id,
                                                       f"TTD3D lobby direct {expected_attempt_id}")
                                intro_request(120, argument=0xFF)
                                spectator_deadline = time.monotonic() + 10
                                while time.monotonic() < spectator_deadline:
                                    intro_request(64)
                                    local_rows = [row for row in state.multiplayer_clients[:state.multiplayer_client_count]
                                                  if row.client_id == state.multiplayer_local_client_id and row.flags & 1]
                                    if len(local_rows) == 1 and local_rows[0].company_id == 0xFF and local_rows[0].flags & 2:
                                        break
                                    time.sleep(0.1)
                                else:
                                    raise TimeoutError("OpenTTD did not move the client back to spectator state")
                                company_rows = [company for company in state.multiplayer_companies[:state.multiplayer_company_count]
                                                if company.company_id == created_company_id]
                                if len(company_rows) != 1 or not (company_rows[0].flags & 2):
                                    raise RuntimeError("OpenTTD did not mark the newly created non-AI company joinable to its spectator")
                                intro_request(120, argument=created_company_id)
                                company_deadline = time.monotonic() + 10
                                while time.monotonic() < company_deadline:
                                    intro_request(64)
                                    local_rows = [row for row in state.multiplayer_clients[:state.multiplayer_client_count]
                                                  if row.client_id == state.multiplayer_local_client_id and row.flags & 1]
                                    if len(local_rows) == 1 and local_rows[0].company_id == created_company_id:
                                        break
                                    time.sleep(0.1)
                                else:
                                    raise TimeoutError("OpenTTD did not move the spectator back into the joinable company")
                                intro_request(120, argument=0xFF)
                                spectator_deadline = time.monotonic() + 10
                                while time.monotonic() < spectator_deadline:
                                    intro_request(64)
                                    local_rows = [row for row in state.multiplayer_clients[:state.multiplayer_client_count]
                                                  if row.client_id == state.multiplayer_local_client_id and row.flags & 1]
                                    if len(local_rows) == 1 and local_rows[0].company_id == 0xFF:
                                        break
                                    time.sleep(0.1)
                                else:
                                    raise TimeoutError("OpenTTD did not return the joined client to spectator state")
                                print(f"PASS: native lobby roster, create/join/spectate for company {created_company_id}, and broadcast/team/direct chat round trips")
                                return 0
                            if args.multiplayer_spectator:
                                print(f"PASS: native multiplayer spectator join reached mode={state.native_game_mode & 0xFF}, map={state.map_width}x{state.map_height}, company_valid={bool(state.company_valid)}")
                                return 0
                            intro_request(39, timeout_seconds=30)
                            if state.map_overview_count != 256 * 256:
                                raise RuntimeError(f"OpenTTD multiplayer overview returned {state.map_overview_count} records, expected 65536")
                            overview_candidates = [index for index, overview in enumerate(state.map_overview[:state.map_overview_count])
                                                   if overview.feature_flags & 1]
                            overview_candidates.sort(key=lambda index: abs(index % 256 - 128) + abs(index // 256 - 128))
                            if not overview_candidates:
                                raise RuntimeError("OpenTTD multiplayer overview found no clear tile candidates")
                            build_tile = None
                            for overview_index in overview_candidates[:128]:
                                overview_x = overview_index % 256
                                overview_y = overview_index // 256
                                tile_x = (overview_x * state.map_width) // 256
                                tile_y = (overview_y * state.map_height) // 256
                                tile_end_x = ((overview_x + 1) * state.map_width) // 256
                                tile_end_y = ((overview_y + 1) * state.map_height) // 256
                                cell_width = max(1, tile_end_x - tile_x)
                                cell_height = max(1, tile_end_y - tile_y)
                                intro_request(1, x=tile_x, y=tile_y, request_width=cell_width,
                                              request_height=cell_height, timeout_seconds=15)
                                candidates = [tile for tile in state.tiles[:state.tile_count]
                                              if tile.tile_type == 0 and tile.slope == 0]
                                for tile in candidates:
                                    intro_request(2, x=tile.x, y=tile.y, argument=0, timeout_seconds=30)
                                    if state.command_result == 1:
                                        build_tile = (tile.x, tile.y)
                                        break
                                if build_tile is not None:
                                    break
                            if build_tile is None:
                                raise RuntimeError(f"OpenTTD rejected network rail construction in all {min(len(overview_candidates), 128)} clear overview cells")
                            # Map-overview and tile-region queries do not refresh company
                            # finance fields. Read the authoritative runtime snapshot
                            # immediately before measuring the network command delta.
                            intro_request(64)
                            initial_money = state.company_money
                            intro_request(1, x=build_tile[0], y=build_tile[1], request_width=1, request_height=1, timeout_seconds=15)
                            if state.tile_count != 1 or state.tiles[0].tile_type != 1 or state.tiles[0].rail_track_bits == 0:
                                raise RuntimeError(f"Network rail command did not converge to the authoritative OpenTTD tile at {build_tile}")
                            built_money = state.company_money
                            if built_money >= initial_money:
                                raise RuntimeError(f"Network rail command did not debit company funds: before={initial_money}, after={built_money}")
                            intro_request(3, x=build_tile[0], y=build_tile[1], argument=0, timeout_seconds=30)
                            if state.command_result != 1:
                                raise RuntimeError(f"OpenTTD rejected network rail removal at {build_tile}: error={state.command_error:#x}")
                            intro_request(1, x=build_tile[0], y=build_tile[1], request_width=1, request_height=1, timeout_seconds=15)
                            if state.tile_count != 1 or state.tiles[0].tile_type != 0:
                                raise RuntimeError(f"Network rail removal did not converge to native clear state at {build_tile}")
                            if args.multiplayer_wagon_fixture:
                                for direction in range(4):
                                    intro_request(22, x=build_tile[0], y=build_tile[1], argument=direction, timeout_seconds=30)
                                    if state.status == 4 and state.command_result == 1:
                                        break
                                else:
                                    raise RuntimeError(f"Could not build network rail depot at {build_tile}")
                                from ttd3d_wagon_network_fixture import verify_network_wagon_purchases
                                verify_network_wagon_purchases(state, intro_request, build_tile)
                            print(f"PASS: native multiplayer company joined mode={state.native_game_mode & 0xFF}, map={state.map_width}x{state.map_height}; network rail build/remove converged at {build_tile}, cash {initial_money}->{built_money}")
                            return 0
                        time.sleep(0.25)
                    if args.multiplayer_expect_failure and state.multiplayer.state == MULTIPLAYER_PASSWORD_REQUIRED:
                        raise TimeoutError("OpenTTD is waiting for a server password; supply --multiplayer-password to test rejection")
                    if args.multiplayer_expect_failure:
                        if state.native_game_mode & 0x100:
                            raise TimeoutError(f"Failed multiplayer join left OpenTTD in network state: mode={state.native_game_mode}, map={state.map_width}x{state.map_height}")
                    raise TimeoutError(f"OpenTTD did not join and synchronize with {args.multiplayer_join!r}: mode={state.native_game_mode}, map={state.map_width}x{state.map_height}, company_valid={state.company_valid}")

                options = {"custom_town_number": 15, "custom_industry_number": 25, "land_generator": 1,
                    "tgen_smoothness": 1, "variety": 2, "landscape": 1, "number_towns": 2,
                    "industry_density": 4, "average_height": 0, "amount_of_rivers": 2, "terrain_type": 1,
                    "sea_lakes": 2, "custom_terrain_type": 30, "custom_sea_level": 1,
                    "generation_seed": 0x1234ABCD, "starting_year": 1955,
                    "snow_coverage": 70, "desert_coverage": 30, "water_borders": 5,
                    "water_border_preset": 1, "freeform_edges": 1}
                intro_request(56, 7, 7, options)
                wait_for_mode(1)
                company_value = next((state.native_game_options[i].value for i in range(state.native_game_option_count)
                    if bytes(state.native_game_options[i].name).split(b"\0", 1)[0].decode("utf-8") == "company.engine_renew"), None)
                if company_value != selected_company_default:
                    raise RuntimeError(f"New company did not inherit OpenTTD company defaults: {company_value} != {selected_company_default}")
                print("PASS: company setting default changed in the intro menu, inherited by the new company, and restored")
                if state.native_generation_seed != options["generation_seed"]:
                    raise RuntimeError("OpenTTD did not apply the menu-started custom generation seed")
                if state.native_starting_year != options["starting_year"]:
                    raise RuntimeError("OpenTTD did not apply the menu-started starting year")
                if (state.native_snow_coverage, state.native_desert_coverage, state.native_water_borders,
                    state.native_water_border_preset, state.native_freeform_edges) != (70, 30, 5, 1, 1):
                    raise RuntimeError("OpenTTD did not apply the menu-started climate and water-border settings")
                if (state.native_newgame_map_x, state.native_newgame_map_y) != (7, 7):
                    raise RuntimeError("OpenTTD intro state did not report the selected map size")
                intro_request(
                    61, state.native_newgame_map_x, state.native_newgame_map_y,
                    {"landscape": options["landscape"], "starting_year": options["starting_year"]},
                    argument=0, request_width=0,
                )
                wait_for_mode(2)
                intro_request(63)
                wait_for_mode(0)
                intro_request(67, original_company_default, argument=4, setting_name="company.engine_renew")
                print("PASS: OpenTTD started at its native intro menu, generated a seeded game, entered Scenario Editor, and returned to menu")
                return 0

            deadline = time.monotonic() + 30
            sequence = 0
            initial_transport_catalogs = None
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
                    transport_catalogs = (
                        tuple(record.type for record in state.rail_types[:state.rail_type_count]),
                        tuple(record.type for record in state.road_types[:state.road_type_count]),
                    )
                    if initial_transport_catalogs is not None:
                        if transport_catalogs != initial_transport_catalogs:
                            raise RuntimeError(
                                "Consecutive region snapshots changed the rail/road type catalogs: "
                                f"{initial_transport_catalogs} -> {transport_catalogs}"
                            )
                        print("PASS: consecutive native region snapshots preserve unique rail and road type catalogs")
                        break
                    initial_transport_catalogs = transport_catalogs
                time.sleep(0.1)
            else:
                raise TimeoutError(
                    f"Snapshot timed out: response={state.response_sequence}, sequence={sequence}, "
                    f"status={state.status}, tiles={state.tile_count}"
                )

            expected_start_mode = 0 if args.intro_startup else 1
            if (state.native_game_mode & 0xFF) != expected_start_mode:
                raise RuntimeError(
                    f"OpenTTD startup mode mismatch: expected {expected_start_mode} "
                    f"(intro/menu=0, game=1), received {state.native_game_mode}"
                )
            native_networking = bool(state.native_game_mode & 0x100)
            if native_networking != (args.mode == "dedicated"):
                raise RuntimeError(f"OpenTTD network-state bit mismatch for {args.mode}: native_game_mode={state.native_game_mode}")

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
            if (state.subsidy_count > 256 or state.subsidy_total_count < state.subsidy_count or
                    state.subsidies_truncated not in (0, 1)):
                raise RuntimeError("OpenTTD published invalid subsidy count or truncation metadata")
            subsidies = list(state.subsidies[:state.subsidy_count])
            subsidy_ids = [record.id for record in subsidies]
            map_tile_count = state.map_width * state.map_height
            if len(subsidy_ids) != len(set(subsidy_ids)) or any(
                record.cargo_type == 0xFF or record.source_type not in (0, 1) or record.destination_type not in (0, 1) or
                record.source_tile >= map_tile_count or record.destination_tile >= map_tile_count or
                not bytes(record.cargo_name).split(b"\0", 1)[0] or
                not bytes(record.source_name).split(b"\0", 1)[0] or
                not bytes(record.destination_name).split(b"\0", 1)[0] or
                (record.awarded_company != 0xFF and
                    (record.awarded_company >= 15 or not bytes(record.company_name).split(b"\0", 1)[0]))
                for record in subsidies
            ):
                raise RuntimeError("OpenTTD subsidy list contains duplicate or malformed native records")
            print(f"PASS: native subsidy list contains {state.subsidy_count}/{state.subsidy_total_count} unique localized records")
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
            for detail in state.vehicle_details[:state.vehicle_detail_count]:
                if detail.unit_number == 0 or not detail.display_name:
                    raise RuntimeError("Native vehicle sort metadata is missing its unit number or localized name")
                if detail.name and detail.name not in detail.display_name:
                    raise RuntimeError("Native localized vehicle-list name does not preserve the custom vehicle name")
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
                if tile.tile_type == 5:
                    kind = 4 if tile.station_type in (6, 7, 8) else 1
                    if (kind, tile.entity_id) not in entity_keys:
                        raise RuntimeError(f"Native station/waypoint tile {tile.x},{tile.y} is missing kind {kind} entity")
                if tile.tile_type == 8 and (2, tile.entity_id) not in entity_keys:
                    raise RuntimeError(f"Native industry tile {tile.x},{tile.y} is missing its industry entity record")
                if tile.tile_type == 8 and industry_entities[tile.entity_id].metric_d != tile.reserved:
                    raise RuntimeError(f"Native industry type disagrees between tile and directory records at {tile.x},{tile.y}")
                if tile.tile_type == 8:
                    industry_type_rows += 1
                if tile.tile_type == 2 and tile.feature_flags & 0x02:
                    native_tram_tiles += 1
                    if tile.signal_reserved & 0x00F0 or (tile.signal_reserved & 0x000F) == 0:
                        raise RuntimeError(f"Native tram tile {tile.x},{tile.y} has invalid tram RoadBits {tile.signal_reserved & 0xFF:#x}")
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
                 and (x + 2, y) in clear_tiles
                 and (x, y) != (build_tile.x, build_tile.y)
                 and (x + 1, y) != (build_tile.x, build_tile.y)
                 and (x + 2, y) != (build_tile.x, build_tile.y)
                 and (x, y) not in road_pair
                 and (x + 1, y) not in road_pair
                 and (x + 2, y) not in road_pair),
                None,
            )
            if rail_pair is None:
                raise RuntimeError("Snapshot did not contain a clear two-tile rail route with an adjacent depot site")
            reservation_depot_tile = (rail_pair[1][0] + 1, rail_pair[1][1])
            station_pair = next(
                (((x, y), (x + 1, y)) for x, y in clear_tiles
                 if (x + 1, y) in clear_tiles
                 and (x, y) not in road_pair and (x + 1, y) not in road_pair
                 and (x, y) not in rail_pair and (x + 1, y) not in rail_pair
                 and (x, y) != reservation_depot_tile and (x + 1, y) != reservation_depot_tile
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
                         and (x + dx, y + dy) != reservation_depot_tile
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
                 and (x, y) != reservation_depot_tile and (x, y + 1) != reservation_depot_tile
                 and (x, y) not in station_rectangle and (x, y + 1) not in station_rectangle
                 and abs(x - station_pair[0][0]) + abs(y - station_pair[0][1]) > 20),
                None,
            )
            if second_station_pair is None:
                raise RuntimeError("Snapshot did not contain a separate clear pair for a second native rail station")
            used_tiles = set(road_pair) | set(rail_pair) | {reservation_depot_tile} | set(station_rectangle) | set(second_station_pair) | {(build_tile.x, build_tile.y)}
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
            tree_to_clear_position = (int(tree_to_clear.x), int(tree_to_clear.y))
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
            depot_tile = reservation_depot_tile
            road_depot_tile = next((point for point in clear_tiles if point not in used_tiles and point != depot_tile), None)
            if road_depot_tile is None:
                raise RuntimeError("Snapshot did not contain a separate clear tile for a native road depot")
            terraform_tile = terraform_tiles[0]
            road_start = road_pair[0]
            road_end = road_pair[1]
            first_tile_info = (tile.x, tile.y, tile.tile_type, tile.slope)
            single_rail_tile = (build_tile.x, build_tile.y)

            def request_command(kind: int, argument: int, x: int, y: int, end_x: int | None = None, end_y: int | None = None, filename: str | None = None, command_width: int | None = None, command_height: int | None = None, command_new_game_options: dict[str, int] | None = None, setting_name: str | None = None, setting_string_value: str | None = None, directory: str | None = None, timeout_seconds: float = 5.0, station_id: int = 0xFFFFFFFF, expected_status: int = 4, expected_map_generation: int | None = None) -> tuple[int, int, int, int]:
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
                state.request_station_id = station_id
                state.request_expected_map_generation = (
                    expected_map_generation if expected_map_generation is not None else
                    (state.map_generation if kind == 58 else 0)
                )
                state.request_filename = filename.encode("utf-8") if filename else b""
                state.request_file_directory = directory.encode("utf-8") if directory else b""
                state.request_game_option_name = setting_name.encode("utf-8") if setting_name else b""
                state.request_network_client_name = setting_string_value.encode("utf-8") if setting_string_value is not None else b""
                for name, value in (command_new_game_options or {}).items():
                    setattr(state.new_game_settings, name, value)
                state.request_kind = kind
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                command_deadline = time.monotonic() + timeout_seconds
                while state.response_sequence != sequence and time.monotonic() < command_deadline:
                    time.sleep(0.02)
                response_ready = state.response_sequence == sequence
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not response_ready or state.status != expected_status:
                    raise TimeoutError(
                        f"Command request kind {kind} did not complete "
                        f"(response={state.response_sequence}, sequence={sequence}, status={state.status}, expected={expected_status}, "
                        f"kind={state.request_kind}, process_exit={process.poll()})"
                    )
                return state.command_result, state.command_error, state.command_cost, state.command_extra_error

            if args.multiplayer_dedicated_host_check:
                state.request_host_config.visibility = 2
                state.request_host_config.max_clients = 8
                state.request_host_config.max_companies = 4
                state.request_host_config.server_name = b"TTD3D dedicated rejection fixture"
                state.request_host_password = b"TTD3Dfixture123"
                result, error, _, _ = request_command(123, 0, 8, 8)
                if result != 0 or error != 0xFFFFFFFE or state.multiplayer_is_server or state.multiplayer_host_state == 2:
                    raise RuntimeError(
                        f"Dedicated authority accepted a local host request or reported hosting: "
                        f"result={result}, error=0x{error:08X}, server={state.multiplayer_is_server}, "
                        f"host_state={state.multiplayer_host_state}"
                    )
                if bytes(state.request_host_password).split(b"\0", 1)[0]:
                    raise RuntimeError("OpenTTD did not clear the rejected dedicated host password")
                print("PASS: dedicated OpenTTD authority rejected bridge-host request without exposing a hosted client server")
                return 0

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

            def request_autoreplace_candidates(from_engine: int) -> tuple[list[int], bool, bytes]:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x = from_engine
                state.request_y = 0
                state.request_argument = 0
                state.request_kind = 107
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = (state.response_sequence == sequence and state.status == 17 and
                         state.autoreplace_candidate_count <= 4096)
                candidates = list(state.autoreplace_candidates[:state.autoreplace_candidate_count]) if ready else []
                truncated = bool(state.autoreplace_candidates_truncated) if ready else False
                source_name = bytes(state.autoreplace_candidate_source_name).split(b"\0", 1)[0] if ready else b""
                actual_from = state.autoreplace_candidate_from_engine if ready else -1
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready or actual_from != from_engine:
                    raise TimeoutError("Native autoreplace candidate query did not complete for the requested engine")
                return candidates, truncated, source_name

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
                rows = [NativeEntityRecord.from_buffer_copy(state.entities[idx]) for idx in range(state.entity_count)] if ready else []
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready or state.entity_directory_offset != offset:
                    raise TimeoutError("Native entity directory request did not complete at the requested offset")
                return total, rows

            def request_town_detail(town_id: int) -> TownDetailRecord:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x = town_id
                state.request_y = 0
                state.request_argument = 0
                state.request_kind = 114  # QueryTownDetail
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = (state.response_sequence == sequence and state.status == 18 and
                         state.town_detail.supplied_count <= 16 and state.town_detail.goal_count <= 8 and
                         state.town_detail.rating_count <= 16 and state.town_detail.action_count <= 8 and
                         all(state.town_detail.supplied[i].history_count <= MAX_CARGO_HISTORY_MONTHS
                             and state.town_detail.supplied[i].history_quarter_count <= MAX_CARGO_HISTORY_MONTHS
                             and state.town_detail.supplied[i].history_year_count <= MAX_CARGO_HISTORY_MONTHS
                             for i in range(state.town_detail.supplied_count)))
                detail = TownDetailRecord.from_buffer_copy(state.town_detail) if ready else None
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if detail is None:
                    raise TimeoutError(f"Native town detail request did not complete for town {town_id}")
                return detail

            def request_industry_detail(industry_id: int) -> IndustryDetailRecord:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x = industry_id
                state.request_y = 0
                state.request_argument = 0
                state.request_kind = 115  # QueryIndustryDetail
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = (state.response_sequence == sequence and state.status == 19 and
                         state.industry_detail.produced_count <= 16 and state.industry_detail.accepted_count <= 16 and
                         all(state.industry_detail.produced[i].history_count <= MAX_CARGO_HISTORY_MONTHS
                             and state.industry_detail.produced[i].history_quarter_count <= MAX_CARGO_HISTORY_MONTHS
                             and state.industry_detail.produced[i].history_year_count <= MAX_CARGO_HISTORY_MONTHS
                             for i in range(state.industry_detail.produced_count)))
                detail = IndustryDetailRecord.from_buffer_copy(state.industry_detail) if ready else None
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if detail is None:
                    raise TimeoutError(f"Native industry detail request did not complete for industry {industry_id}")
                return detail

            def request_object_spec_page(offset: int = 0, limit: int = 1024) -> tuple[int, int, list[ObjectSpecRecord], bool]:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x = offset
                state.request_y = 0
                state.request_argument = limit
                state.request_kind = 96  # ListObjectSpecs
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = (state.response_sequence == sequence and state.status == 13 and
                         state.object_spec_count <= min(limit, 1024))
                registered = state.object_spec_total_count if ready else 0
                available = state.object_spec_available_count if ready else 0
                response_offset = state.object_spec_offset if ready else 0
                rows = [ObjectSpecRecord.from_buffer_copy(state.object_specs[index])
                        for index in range(state.object_spec_count)] if ready else []
                truncated = bool(state.object_specs_truncated) if ready else False
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready or response_offset != offset:
                    raise TimeoutError(f"Native object catalog page did not complete at requested offset {offset}")
                if len(rows) > min(limit, 1024) or response_offset + len(rows) > available:
                    raise RuntimeError(f"Native object catalog page metadata is inconsistent at offset {offset}")
                if truncated != (response_offset + len(rows) < available):
                    raise RuntimeError("Native object catalog page has an incorrect truncation flag")
                return registered, available, rows, truncated

            def request_newgrf_page(kind: int, offset: int = 0, limit: int = 1) -> tuple[int, list[NewGRFRecord], bool]:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x, state.request_y, state.request_argument = offset, kind, limit
                state.request_kind = 97  # ListNewGRFs
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = (state.response_sequence == sequence and state.status == 14 and
                         state.newgrf_count <= min(limit, 128))
                total = state.newgrf_total_count if ready else 0
                response_offset = state.newgrf_offset if ready else -1
                rows = [NewGRFRecord.from_buffer_copy(state.newgrfs[i]) for i in range(state.newgrf_count)] if ready else []
                truncated = bool(state.newgrf_truncated) if ready else False
                response_kind = state.newgrf_catalog_kind
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready or response_offset != offset or response_kind != kind:
                    raise TimeoutError(f"OpenTTD NewGRF catalog page failed at kind={kind}, offset={offset}, status={state.status}")
                if truncated != (offset + len(rows) < total):
                    raise RuntimeError("OpenTTD NewGRF catalog page has inconsistent truncation metadata")
                return total, rows, truncated

            def request_newgrf_catalog(kind: int) -> list[NewGRFRecord]:
                total, page, truncated = request_newgrf_page(kind)
                records = list(page)
                while truncated:
                    next_total, page, truncated = request_newgrf_page(kind, len(records))
                    if next_total != total or not page:
                        raise RuntimeError("OpenTTD NewGRF catalog changed or returned an empty page while paging")
                    records.extend(page)
                if len(records) != total or len({r.catalog_index for r in records}) != total:
                    raise RuntimeError(f"OpenTTD NewGRF catalog returned {len(records)} unique rows for total {total}")
                return records

            def request_file_page(file_type: int, offset: int = 0, kind: int = 16,
                                  entry_name: str = "") -> tuple[list[tuple[str, int]], int, int]:
                nonlocal sequence, owns_request_mutex, last_file_page_directory
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_kind = kind
                state.request_x = offset if kind == 16 else 0
                state.request_argument = file_type
                state.request_filename = entry_name.encode("utf-8")
                state.request_file_directory = b""
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 5
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = state.response_sequence == sequence and state.status == 5 and state.savegame_count <= 128
                entries = [(bytes(state.savegames[i].name).split(b"\\0", 1)[0].decode("utf-8"), state.savegames[i].modified_time) for i in range(state.savegame_count)] if ready else []
                response_offset = state.savegame_offset if ready else 0
                total_count = state.savegame_total_count if ready else 0
                last_file_page_directory = bytes(state.savegame_directory).split(b"\0", 1)[0].decode("utf-8") if ready else ""
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready:
                    raise TimeoutError("OpenTTD savegame list request did not complete")
                if response_offset != offset:
                    raise RuntimeError(f"OpenTTD returned file catalog offset {response_offset}, requested {offset}")
                if len(entries) > 128 or total_count < response_offset + len(entries):
                    raise RuntimeError(f"OpenTTD returned inconsistent paged file catalog metadata: offset={response_offset}, page={len(entries)}, total={total_count}")
                return entries, response_offset, total_count

            last_file_page_directory = ""

            def request_file_load_check(file_type: int, name: str, directory: str) -> dict[str, object]:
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
                state.request_argument = file_type
                state.request_filename = name.encode("utf-8")
                state.request_file_directory = directory.encode("utf-8")
                state.request_kind = 126
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 10
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = state.response_sequence == sequence and state.status == 20
                result = {
                    "file_type": state.load_check_file_type,
                    "valid": bool(state.load_check_valid),
                    "checkable": bool(state.load_check_checkable),
                    "allowed": bool(state.load_check_allowed),
                    "width": state.load_check_map_width,
                    "height": state.load_check_map_height,
                    "year": state.load_check_starting_year,
                    "landscape": state.load_check_landscape,
                    "grf_compatibility": state.load_check_grf_compatibility,
                    "grf_count": state.load_check_grf_count,
                    "name": bytes(state.load_check_name).split(b"\0", 1)[0].decode("utf-8", errors="replace"),
                    "directory": bytes(state.load_check_directory).split(b"\0", 1)[0].decode("utf-8", errors="replace"),
                    "error": bytes(state.load_check_error).split(b"\0", 1)[0].decode("utf-8", errors="replace"),
                }
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready:
                    raise TimeoutError(f"OpenTTD native file preflight did not complete (status={state.status})")
                if result["file_type"] != file_type or result["name"] != name or result["directory"] != directory:
                    raise RuntimeError(f"OpenTTD preflight response was not bound to the requested path: {result}")
                return result

            def request_scenario_preview(filename: str) -> dict[str, object]:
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
                state.request_argument = 1
                state.request_filename = filename.encode("utf-8")
                state.request_kind = 94  # PreviewScenario
                kernel32.FlushProcessWriteBuffers()
                state.request_sequence = sequence
                deadline = time.monotonic() + 15
                while state.response_sequence != sequence and time.monotonic() < deadline:
                    time.sleep(0.02)
                ready = state.response_sequence == sequence and state.status == 12
                result = {
                    "valid": bool(state.scenario_preview_valid),
                    "checkable": bool(state.scenario_preview_checkable),
                    "width": state.scenario_preview_map_width,
                    "height": state.scenario_preview_map_height,
                    "starting_year": state.scenario_preview_starting_year,
                    "landscape": state.scenario_preview_landscape,
                    "grf_compatibility": state.scenario_preview_grf_compatibility,
                    "grf_count": state.scenario_preview_grf_count,
                    "error": bytes(state.scenario_preview_error).split(b"\0", 1)[0].decode("utf-8"),
                }
                kernel32.ReleaseMutex(request_mutex)
                owns_request_mutex = False
                if not ready:
                    raise TimeoutError(f"OpenTTD scenario preview did not complete (status={state.status})")
                return result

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

            def select_fios_file(file_type: int, requested_name: str) -> tuple[str, str]:
                entries, _, _ = request_file_page(file_type)
                parts = requested_name.replace("/", "\\").split("\\")
                if len(parts) > 1:
                    for part in parts[:-1]:
                        directory_entry = next((name for name, modified_time in entries
                            if modified_time == -(1 << 63) and (name == part or name.endswith("\\" + part))), None)
                        if directory_entry is None:
                            raise RuntimeError(f"Could not find FIOS folder {part!r} while resolving {requested_name!r}: {entries}")
                        entries = request_browse_directory(file_type, directory_entry)
                        entries, _, _ = request_file_page(file_type)
                target = next((name for name, modified_time in entries
                    if modified_time != -(1 << 63) and (name == parts[-1] or name.endswith("\\" + parts[-1]))), None)
                if target is None and len(parts) == 1:
                    root_directory = last_file_page_directory
                    directories = [name for name, modified_time in entries if modified_time == -(1 << 63)
                                   and name not in ("..", ".")]
                    for directory_entry in directories:
                        request_browse_directory(file_type, directory_entry)
                        entries, _, _ = request_file_page(file_type)
                        target = next((name for name, modified_time in entries
                            if modified_time != -(1 << 63) and (name == parts[0] or name.endswith("\\" + parts[0]))), None)
                        if target is not None:
                            return target, last_file_page_directory
                        request_browse_directory(file_type, "..")
                        entries, _, _ = request_file_page(file_type)
                        if last_file_page_directory != root_directory:
                            raise RuntimeError(f"FIOS folder scan failed to restore {root_directory!r}")
                if target is None:
                    raise RuntimeError(f"Could not resolve exact FIOS file {requested_name!r}: {entries}")
                return target, last_file_page_directory

            def request_browse_directory_all(file_type: int, entry_name: str) -> list[tuple[str, int]]:
                request_browse_directory(file_type, entry_name)
                return request_file_entries_all(file_type)

            def file_entry_matches(name: str, expected_name: str) -> bool:
                return name == expected_name or name.endswith("\\" + expected_name) or Path(name).name == expected_name

            def request_snapshot(x: int = 1, y: int = 1, max_region_side: int = 128,
                                 town_catchment_town_id: int | None = None) -> None:
                nonlocal sequence, owns_request_mutex
                # During map generation, the published dimensions still describe
                # the old world. A 128x128 request can therefore be out of bounds
                # for the new map and prevent the snapshot from publishing its
                # dimensions. The minimum supported map side is 64.
                region_width = min(max_region_side, state.map_width)
                region_height = min(max_region_side, state.map_height)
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
                state.request_argument = (REQUEST_FLAG_TOWN_CATCHMENT | town_catchment_town_id
                                          if town_catchment_town_id is not None else 0)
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
                for tile in state.tiles[:state.tile_count]:
                    reserved_tracks = (tile.signal_reserved >> 8) & 0x3F
                    if (tile.rail_catenary_track_bits & ~0x3F or tile.road_catenary_bits & ~0x0F or
                            tile.tram_catenary_bits & ~0x0F or tile.catenary_flags & ~0x03):
                        raise RuntimeError(f"Invalid native catenary masks at {tile.x},{tile.y}")
                    b_rail_depot = tile.tile_type == 1 and bool(tile.feature_flags & 0x08)
                    if tile.tile_type in (1, 2) and not b_rail_depot and reserved_tracks & ~tile.rail_track_bits:
                        raise RuntimeError(
                            f"Native reserved TrackBits exceed published rail geometry at "
                            f"{tile.x},{tile.y}: reserved={reserved_tracks:#04x}, tracks={tile.rail_track_bits:#04x}"
                        )

            if args.level_land_quote_only or args.level_land_legacy_reject:
                level_start, level_end = level_land_pair
                if args.level_land_legacy_reject:
                    before_cash = state.company_money
                    before = [(t.x, t.y, t.corner_north_height, t.corner_east_height, t.corner_south_height, t.corner_west_height) for t in state.tiles[:state.tile_count]]
                    request_command(158, 0, *level_start, *level_end, expected_status=2)
                    request_snapshot()
                    after = [(t.x, t.y, t.corner_north_height, t.corner_east_height, t.corner_south_height, t.corner_west_height) for t in state.tiles[:state.tile_count]]
                    if before != after or before_cash != state.company_money:
                        raise RuntimeError("Legacy helper changed state on unknown quote request")
                    print("PASS: legacy helper rejected request 158 without terrain or cash changes")
                    return 0
                level_start, level_end = level_land_pair
                before_level = [(item.x, item.y, item.corner_north_height, item.corner_east_height,
                                 item.corner_south_height, item.corner_west_height)
                                for item in state.tiles[:state.tile_count]]
                before_cash = state.company_money
                quote_result, quote_error, quote_cost, _ = request_command(158, 0, *level_start, *level_end)
                if quote_result != 1:
                    raise RuntimeError(f"LevelLand estimate failed: {quote_result}/{quote_error}")
                request_snapshot()
                after_quote = [(item.x, item.y, item.corner_north_height, item.corner_east_height,
                                item.corner_south_height, item.corner_west_height)
                               for item in state.tiles[:state.tile_count]]
                if before_level != after_quote or state.company_money != before_cash:
                    raise RuntimeError("LevelLand estimate changed terrain or cash")
                invalid_result, _, _, _ = request_command(158, 0, -1, -1, *level_end)
                if invalid_result != 0:
                    raise RuntimeError("Invalid LevelLand estimate succeeded")
                request_snapshot()
                if state.company_money != before_cash or before_level != [(item.x, item.y, item.corner_north_height,
                        item.corner_east_height, item.corner_south_height, item.corner_west_height)
                        for item in state.tiles[:state.tile_count]]:
                    raise RuntimeError("Invalid LevelLand estimate changed terrain or cash")
                level_result, level_error, level_cost, _ = request_command(53, 0, *level_start, *level_end)
                if level_result == 1 and level_cost != quote_cost:
                    raise RuntimeError(f"LevelLand cost differed from estimate: {level_cost} != {quote_cost}")
                if level_result != 1:
                    raise RuntimeError(f"Native LevelLand rejected the selected clear area {level_land_pair}: {level_result}/{level_error}")
                request_snapshot()
                levelled_tiles = [next(item for item in state.tiles[:state.tile_count] if (item.x, item.y) == point)
                                  for point in level_land_pair]
                levelled_corners = [tuple((item.corner_north_height, item.corner_east_height,
                                           item.corner_south_height, item.corner_west_height)) for item in levelled_tiles]
                if levelled_tiles[0].corner_north_height != levelled_tiles[1].corner_north_height:
                    raise RuntimeError(f"OpenTTD LevelLand did not align both selected tile heights: {levelled_corners}")
                print(f"PASS: LevelLand quote and invalid quote preserve terrain and cash; actual cost={level_cost}")
                return 0

            if args.vehicle_service_only in ("calendar", "wallclock"):
                wallclock = args.vehicle_service_only == "wallclock"
                default_values = (0, 12, 15, 18) if wallclock else (0, 150, 180, 120)
                request_snapshot(0, 0)
                generation, epoch = int(state.map_generation), int(state.server_epoch)

                def service_query(vehicle: int, map_gen: int = generation, server_epoch: int = epoch):
                    result, error, _, _ = request_command(
                        QUERY_VEHICLE_SERVICE, vehicle, 0, 0, command_height=server_epoch,
                        expected_map_generation=map_gen, expected_status=VEHICLE_SERVICE_READY
                    )
                    return result, error, VehicleServiceRecord.from_buffer_copy(state.vehicle_service)

                def service_write(vehicle: int, interval: int, mode: int,
                                  map_gen: int = generation, server_epoch: int = epoch):
                    result, error, cost, extra = request_command(
                        CHANGE_VEHICLE_SERVICE, vehicle, interval, mode, command_height=server_epoch,
                        expected_map_generation=map_gen
                    )
                    if state.vehicle_service.valid or state.vehicle_service.vehicle_id != 0xFFFFFFFF:
                        raise RuntimeError("A service write exposed a stale selected-vehicle record")
                    return result, error, cost, extra

                def read_service(vehicle: int) -> VehicleServiceRecord:
                    result, error, row = service_query(vehicle)
                    if (result, error, row.valid, row.vehicle_id) != (1, 0xFFFF, 1, vehicle):
                        raise RuntimeError(f"Native service query failed for vehicle {vehicle}: {result}/{error:#x}")
                    return row

                def require_empty_service(response, expected_error: int) -> None:
                    result, error, row = response
                    if (result, error, row.valid, row.vehicle_id) != (0, expected_error, 0, 0xFFFFFFFF):
                        raise RuntimeError(f"Invalid service query exposed data: {result}/{error:#x}/{row.vehicle_id}")

                def fleet_rows() -> list[VehicleRecord]:
                    request_command(32, 0, 0, 0, expected_status=6)
                    return [VehicleRecord.from_buffer_copy(row) for row in state.vehicles[:state.vehicle_count]]

                def check_service_metadata(row: VehicleServiceRecord, percent: bool, editable: bool) -> None:
                    expected_limits = (5, 90, 10, 5) if percent else ((1, 30, 5, 1) if wallclock else (30, 800, 10, 5))
                    if (row.min_interval, row.max_interval, row.step, row.ctrl_step) != expected_limits:
                        raise RuntimeError(f"Native service bounds/steps are incorrect for vehicle {row.vehicle_id}")
                    expected_flags = SERVICE_PRIMARY | (SERVICE_WALLCLOCK if wallclock else 0)
                    if percent:
                        expected_flags |= SERVICE_PERCENT
                    if editable:
                        expected_flags |= SERVICE_CAN_SELECT_MODE
                        if row.company_default != 0:
                            expected_flags |= SERVICE_CAN_ADJUST
                    if row.flags & ~(SERVICE_CUSTOM | SERVICE_COMPANY_PERCENT) != expected_flags:
                        raise RuntimeError(f"Native service units/editability mismatch: {row.flags:#x}/{expected_flags:#x}")
                    labels = tuple(item.value.decode("utf-8") for item in row.mode_labels)
                    display = bytes(row.display_label).decode("utf-8")
                    unit = "%" if percent else ("minute" if wallclock else "days")
                    if (labels != ("Default", "Minutes" if wallclock else "Days", "Percentage") or
                        "Servicing interval:" not in display or "Last service:" not in display or
                        unit not in display or "(invalid parameter)" in display):
                        raise RuntimeError(f"Incomplete native service labels: {labels!r}/{display!r}")

                if args.mode == "dedicated":
                    rows = fleet_rows()
                    # Front-engine bits are ground-only. Native details are emitted
                    # for all primary vehicles, excluding aircraft shadows and rotors.
                    primary_ids = {detail.id for detail in state.vehicle_details[:state.vehicle_detail_count]}
                    vehicles = {row.vehicle_type: row.id for row in rows
                                if row.id in primary_ids and row.vehicle_type in range(4)}
                    if set(vehicles) != set(range(4)):
                        raise RuntimeError(f"Dedicated helper did not load the saved four-type fleet: {vehicles}")
                    for vehicle_type, vehicle in vehicles.items():
                        row = read_service(vehicle)
                        check_service_metadata(row, bool(row.flags & SERVICE_PERCENT), False)
                        if row.company_default != default_values[vehicle_type]:
                            raise RuntimeError("Dedicated service query lost the saved company default")
                        if service_write(vehicle, 45, 3) != (0, NETWORK_COMMAND_NOT_SUPPORTED, 0, 0xFFFF):
                            raise RuntimeError("Dedicated service mutation was accepted")
                        if bytes(read_service(vehicle)) != bytes(row):
                            raise RuntimeError("Dedicated rejection changed the native servicing state")
                    print(f"PASS: dedicated {args.vehicle_service_only} reads all four saved service policies and rejects writes")
                    return 0

                if not wallclock:
                    request_snapshot(0, 0)
                    initial_cash, initial_loan = int(state.company_money), int(state.company_loan)
                    if request_command(12, 1, 0, 0)[0] != 1:
                        raise RuntimeError("Could not pause the loan fixture")
                    try:
                        for kind in (20, 21):
                            result, error, _, _ = request_command(kind, 0, 0, 0)
                            message = bytes(state.command_error_text).decode("utf-8")
                            if result or error in (0, 0xFFFF) or "not allowed while paused" not in message.lower():
                                raise RuntimeError(f"Paused loan command {kind} lacked its native error: {result}/{error:#x}/{message!r}")
                            request_snapshot(0, 0)
                            if (state.company_money, state.company_loan) != (initial_cash, initial_loan):
                                raise RuntimeError("Paused loan command changed cash or debt")
                    finally:
                        if request_command(12, 0, 0, 0)[0] != 1:
                            raise RuntimeError("Could not resume the loan fixture")
                    if request_command(20, 0, 0, 0)[0] != 1:
                        raise RuntimeError("Unpaused loan interval borrow failed")
                    request_snapshot(0, 0)
                    if state.company_money <= initial_cash or state.company_loan <= initial_loan:
                        raise RuntimeError("Unpaused loan interval did not increase cash and debt")
                    if request_command(21, 0, 0, 0)[0] != 1:
                        raise RuntimeError("Unpaused loan interval repayment failed")
                    request_snapshot(0, 0)
                    if (state.company_money, state.company_loan) != (initial_cash, initial_loan):
                        raise RuntimeError("Loan interval repayment did not restore cash and debt")

                if request_command(20, 1, 0, 0)[0] != 1:
                    raise RuntimeError("Could not fund the four-type native service fixture")
                request_snapshot(0, 0)
                clear = {(row.x, row.y): row.corner_north_height for row in state.tiles[:state.tile_count]
                         if row.tile_type in (0, 4) and row.slope == 0 and 3 <= row.x < 122 and 3 <= row.y < 122}
                water = {(row.x, row.y) for row in state.tiles[:state.tile_count]
                         if row.tile_type == 6 and row.slope == 0 and row.x >= 2 and row.y >= 2}
                # Preserve the region's tile candidates before the fleet snapshot
                # replaces the shared snapshot fields and publishes engines.
                fleet_rows()
                if state.engines_truncated:
                    raise RuntimeError("Service fixture native engine catalog was truncated")
                engines = [EngineRecord.from_buffer_copy(row) for row in state.engines[:state.engine_count]]
                places: dict[int, tuple[int, int]] = {}
                for kind, depot, argument in ((0, 22, 0), (1, 28, 1)):
                    for x, y in sorted(clear)[:128]:
                        if request_command(depot, argument, x, y)[0] == 1:
                            places[kind] = (x, y)
                            del clear[x, y]
                            break
                    if kind not in places:
                        raise RuntimeError(f"Could not build service fixture depot for vehicle type {kind}")
                for x, y in sorted(water):
                    if (x + 1, y) in water and request_command(41, 0, x, y)[0] == 1:
                        places[2] = (x, y)
                        break
                if 2 not in places:
                    raise RuntimeError("Could not build a stock ship depot in the service fixture")

                airport_sites = sorted(
                    ((x, y) for x, y in clear
                     if all(clear.get((x + dx, y + dy)) == clear[x, y] for dx in range(4) for dy in range(3))),
                    key=lambda point: (abs(point[0] - 64) + abs(point[1] - 64), point)
                )
                airport_tiles = []
                for x, y in airport_sites[:128]:
                    if request_command(47, 0, x, y)[0] != 1:
                        continue
                    request_snapshot(x, y)
                    airport_tiles = [(row.x, row.y) for row in state.tiles[:state.tile_count]
                                     if row.tile_type == 5 and row.station_type == 1
                                     and x <= row.x < x + 4 and y <= row.y < y + 3]
                    break
                if not airport_tiles:
                    raise RuntimeError("Could not build a stock small airport in the service fixture")

                def buy(service_type: int, wagon: bool = False) -> int:
                    buy_kind = (23, 29, 42, 48)[service_type]
                    locations = airport_tiles if service_type == 3 else [places[service_type]]
                    options = sorted((row for row in engines if row.vehicle_type == service_type and
                                      (service_type != 0 or bool(row.flags & 1) == wagon)),
                                     key=lambda row: (row.purchase_cost, row.id))
                    before = {row.id for row in fleet_rows()}
                    for point in locations:
                        for engine in options:
                            if request_command(buy_kind, engine.id, *point)[0] != 1:
                                continue
                            fleet = fleet_rows()
                            primary_ids = {detail.id for detail in state.vehicle_details[:state.vehicle_detail_count]}
                            rows = [row for row in fleet if row.id not in before and
                                    row.owner == state.local_company and row.vehicle_type == service_type and
                                    (bool(row.role_flags & 0x08) if wagon else row.id in primary_ids)]
                            if len(rows) != 1:
                                raise RuntimeError(f"Native type {service_type} purchase published unexpected IDs")
                            return int(rows[0].id)
                    raise RuntimeError(f"Could not buy native service type {service_type}, wagon={wagon}")

                vehicles = {kind: buy(kind) for kind in range(4)}
                wagon = buy(0, wagon=True)
                for kind, vehicle in vehicles.items():
                    initial = read_service(vehicle)
                    check_service_metadata(initial, False, True)
                    if initial.flags & (SERVICE_CUSTOM | SERVICE_COMPANY_PERCENT) or (
                        initial.interval, initial.company_default
                    ) != (default_values[kind], default_values[kind]):
                        raise RuntimeError(f"Vehicle type {kind} did not inherit stock configured defaults")
                    if bytes(read_service(vehicle)) != bytes(initial):
                        raise RuntimeError("Selected read-only query changed service state")
                    if service_write(vehicle, initial.interval, 1) != (1, 0xFFFF, 0, 0xFFFF):
                        raise RuntimeError("Selecting custom time from default failed")
                    custom_time = read_service(vehicle)
                    if custom_time.interval != max(initial.interval, initial.min_interval) or not custom_time.flags & SERVICE_CUSTOM:
                        raise RuntimeError("Custom time did not clamp the disabled company default")
                    if service_write(vehicle, 91, 3)[0] or bytes(read_service(vehicle)) != bytes(custom_time):
                        raise RuntimeError("An arbitrary invalid edit was treated as a dropdown selection")
                    if service_write(vehicle, custom_time.interval, 3) != (1, 0xFFFF, 0, 0xFFFF):
                        raise RuntimeError("Selecting percentage from custom time failed")
                    switched = read_service(vehicle)
                    check_service_metadata(switched, True, True)
                    if switched.interval != max(5, min(90, custom_time.interval)):
                        raise RuntimeError("Percentage selection did not clamp the existing time interval")
                    time_interval = 10 if wallclock else 130
                    if service_write(vehicle, time_interval, 1) != (1, 0xFFFF, 0, 0xFFFF):
                        raise RuntimeError("Stock command refused custom time mode")
                    custom = read_service(vehicle)
                    if custom.interval != time_interval or not custom.flags & SERVICE_CUSTOM:
                        raise RuntimeError("Custom servicing time did not round trip")
                    check_service_metadata(custom, False, True)
                    if service_write(vehicle, 45, 3) != (1, 0xFFFF, 0, 0xFFFF):
                        raise RuntimeError("Stock command refused custom percent mode")
                    percent = read_service(vehicle)
                    check_service_metadata(percent, True, True)
                    if percent.interval != 45 or not percent.flags & SERVICE_CUSTOM:
                        raise RuntimeError("Custom percent did not round trip")
                    for invalid_interval, mode in ((4, 3), (91, 3), (-1, 3), (65536, 3), (45, 4)):
                        if service_write(vehicle, invalid_interval, mode)[0] or bytes(read_service(vehicle)) != bytes(percent):
                            raise RuntimeError("Denied native service mutation changed the selected policy")
                    if service_write(vehicle, percent.interval, 1) != (1, 0xFFFF, 0, 0xFFFF):
                        raise RuntimeError("Selecting time mode from percent failed")
                    switched_back = read_service(vehicle)
                    check_service_metadata(switched_back, False, True)
                    if switched_back.interval != (30 if wallclock else 45):
                        raise RuntimeError("Time selection did not clamp the existing percentage")
                    if service_write(vehicle, 65535, 2) != (1, 0xFFFF, 0, 0xFFFF):
                        raise RuntimeError("Returning to default improperly validated the ignored interval or percent bit")
                    default = read_service(vehicle)
                    check_service_metadata(default, False, True)
                    if default.interval != initial.company_default or default.flags & SERVICE_CUSTOM:
                        raise RuntimeError("Returning to default did not inherit the company's current policy")

                require_empty_service(service_query(wagon), INVALID_REQUEST)
                if service_write(wagon, 45, 3)[0]:
                    raise RuntimeError("A non-primary train wagon accepted a service policy")
                require_empty_service(service_query(0xFFFFFFFF), INVALID_REQUEST)
                if service_write(0xFFFFFFFF, 45, 3)[0]:
                    raise RuntimeError("An invalid vehicle ID accepted a service policy")

                target = vehicles[1]
                require_empty_service(service_query(target, server_epoch=0), VEHICLE_SERVICE_CONTEXT_CHANGED)
                require_empty_service(service_query(target, server_epoch=epoch ^ 0x80000000), VEHICLE_SERVICE_CONTEXT_CHANGED)
                if service_write(target, 45, 3, map_gen=0)[1] != VEHICLE_SERVICE_CONTEXT_CHANGED or (
                    service_write(target, 45, 3, server_epoch=epoch ^ 0x80000000)[1] != VEHICLE_SERVICE_CONTEXT_CHANGED
                ):
                    raise RuntimeError("Service writes accepted absent generation or stale epoch")

                paused_service = read_service(target)
                if request_command(12, 1, 0, 0)[0] != 1:
                    raise RuntimeError("Could not pause the service fixture")
                try:
                    result, error, _, _ = service_write(target, 45, 3)
                    if result or error in (0, 0xFFFF) or not bytes(state.command_error_text):
                        raise RuntimeError("Pre-post failure while paused lacked its native error")
                    if bytes(read_service(target)) != bytes(paused_service):
                        raise RuntimeError("Service changed despite a paused native rejection")
                finally:
                    if request_command(12, 0, 0, 0)[0] != 1:
                        raise RuntimeError("Could not resume the service fixture")

                if service_fixture_save is not None:
                    save_name = "ttd3d_vehicle_service_dedicated_fixture"
                    if request_command(17, 0, 0, 0, filename=save_name)[0] != 1:
                        raise RuntimeError("Could not save the four-type service fixture for dedicated verification")
                    fixture_file = temp_path / "save" / f"{save_name}.sav"
                    deadline = time.monotonic() + 15
                    while (not fixture_file.is_file() or fixture_file.stat().st_size == 0) and time.monotonic() < deadline:
                        time.sleep(0.1)
                    saved_world = fixture_file.read_bytes()
                    if not saved_world:
                        raise RuntimeError("The service fixture produced an empty save")
                    with service_fixture_save.open("xb") as destination:
                        destination.write(saved_world)

                if request_command(31, 0, target, 0)[0] != 1:
                    raise RuntimeError("Could not sell an isolated road vehicle for deleted-target checks")
                require_empty_service(service_query(target), INVALID_REQUEST)
                if service_write(target, 45, 3)[0]:
                    raise RuntimeError("A sold native vehicle still accepted service writes")

                if request_command(61, 0, 7, 7, command_width=3,
                                   command_new_game_options={"landscape": 0, "land_generator": 0, "starting_year": 1980})[0] != 1:
                    raise RuntimeError("Could not replace the test map for the service request fence")
                deadline = time.monotonic() + 30
                while time.monotonic() < deadline:
                    try:
                        request_snapshot(0, 0, max_region_side=64)
                    except TimeoutError:
                        continue
                    if state.map_generation != generation and state.native_game_mode == 2:
                        break
                    time.sleep(0.05)
                else:
                    raise RuntimeError("Service fixture map replacement did not settle")
                require_empty_service(service_query(vehicles[0]), VEHICLE_SERVICE_CONTEXT_CHANGED)
                if service_write(vehicles[0], 45, 3)[1] != VEHICLE_SERVICE_CONTEXT_CHANGED:
                    raise RuntimeError("A service action crossed map replacement")
                print(f"PASS: {args.vehicle_service_only} service policies for distinct train/road/ship/air vehicles, "
                      "custom/default, disabled train adjustment, localized labels, paused/invalid/deleted and session fences")
                return 0

            if args.station_waypoint_labels_only:
                generation = int(state.map_generation)

                def query_waypoint(identifier: int, fence: int = generation, limit: int = 0,
                                   offset: int = 0, revision: int = 0) -> WaypointDetailRecord:
                    request_command(139, limit, offset, revision, expected_status=25,
                                    station_id=identifier, expected_map_generation=fence)
                    return WaypointDetailRecord.from_buffer_copy(state.waypoint_detail)

                if args.mode == "dedicated":
                    request_snapshot()
                    for subtype, vehicle_type in ((7, 0), (6, 2)):
                        waypoint_id = next((row.id for row in state.entities[:state.entity_count]
                                            if row.kind == 4 and row.metric_b == subtype), None)
                        if waypoint_id is None:
                            raise RuntimeError(f"Dedicated save is missing native waypoint subtype {subtype}")
                        detail = query_waypoint(waypoint_id, limit=1)
                        if (detail.id, detail.flags, detail.vehicle_type) != (waypoint_id, 3, vehicle_type):
                            raise RuntimeError("Dedicated authority did not publish a read-only native waypoint")
                        if subtype == 7 and (
                            state.waypoint_vehicle_total_count != 2 or state.waypoint_vehicle_count != 1 or
                            state.waypoint_vehicles[0].vehicle_type != 0
                        ):
                            raise RuntimeError("Dedicated waypoint read did not include the saved scheduled trains")
                        result, error, _, _ = request_command(140, 0, 0, 0, station_id=waypoint_id,
                                                               expected_map_generation=generation, filename="Not permitted")
                        if result != 0 or error != NETWORK_COMMAND_NOT_SUPPORTED:
                            raise RuntimeError("Dedicated authority accepted a waypoint rename")
                    result, error, _, _ = request_command(141, 0, 0, 0)
                    if result != 0 or error != NETWORK_COMMAND_NOT_SUPPORTED:
                        raise RuntimeError("Dedicated authority accepted a viewport preference change")
                    print("PASS: dedicated reads rail waypoint and buoy detail while rejecting rename and local viewport settings")
                    return 0

                station_left, station_anchor, station_right = station_rectangle[:3]
                commands = (
                    (2, 0, single_rail_tile, "rail track"),
                    (79, 0, single_rail_tile, "rail waypoint"),
                    (10, 1 << 1, station_anchor, "one-track rail station"),
                )
                for command, argument, point, label in commands:
                    result, error, _, _ = request_command(command, argument, *point)
                    if result != 1:
                        raise RuntimeError(f"Native label fixture could not build {label} at {point}: {result}/{error}")

                request_snapshot()
                points = {single_rail_tile, station_anchor}
                tiles = {(row.x, row.y): TileRecord.from_buffer_copy(row)
                         for row in state.tiles[:state.tile_count] if (row.x, row.y) in points}
                if set(tiles) != points:
                    raise RuntimeError(f"Viewport label fixture tiles are missing: {tiles.keys()}")
                waypoint_tile, station_tile = tiles[single_rail_tile], tiles[station_anchor]
                if (waypoint_tile.tile_type, waypoint_tile.station_type) != (5, 7) or (
                    station_tile.tile_type, station_tile.station_type
                ) != (5, 0) or waypoint_tile.entity_id == station_tile.entity_id:
                    raise RuntimeError("The native station and waypoint do not have distinct matching tile identities")

                region_rows = [NativeEntityRecord.from_buffer_copy(row) for row in state.entities[:state.entity_count]]
                waypoints = [row for row in region_rows if row.kind == 4]
                if not waypoints or any(row.kind != 4 for row in region_rows[-len(waypoints):]):
                    raise RuntimeError("Waypoint labels displaced existing region entity priority")
                labels = []
                for kind, tile, point, facilities, station_type in (
                    (1, station_tile, station_anchor, 0x01, 0),
                    (4, waypoint_tile, single_rail_tile, 0x81, 7),
                ):
                    rows = [row for row in region_rows if row.kind == kind and row.id == tile.entity_id]
                    if len(rows) != 1:
                        raise RuntimeError(f"Expected one native label for entity {kind}/{tile.entity_id}")
                    label = rows[0]
                    if ((label.tile_x, label.tile_y) != point or label.owner != tile.owner or
                        label.metric_a != facilities or (kind == 4 and label.metric_b != station_type)):
                        raise RuntimeError(f"Wrong native label anchor, owner, or facilities for entity {kind}/{label.id}")
                    labels.append(label)
                station, waypoint = labels
                station_name, waypoint_name = bytes(station.name).decode("utf-8"), bytes(waypoint.name).decode("utf-8")
                _, towns = request_entity_directory(3)
                waypoint_town = next((row for row in towns if row.id == waypoint.parent_id), None)
                expected_waypoint_name = f"{bytes(waypoint_town.name).decode('utf-8')} Waypoint" if waypoint_town else None
                if not station_name or station_name == waypoint_name or waypoint_name != expected_waypoint_name:
                    raise RuntimeError(
                        f"Unexpected localized default labels: station={station_name!r}, "
                        f"waypoint={waypoint_name!r}, expected waypoint={expected_waypoint_name!r}"
                    )

                station_total, stations = request_entity_directory(1)
                directory_station = next((row for row in stations if row.id == station.id), None)
                if (station_total == 0 or directory_station is None or
                    any(row.kind != 1 or row.id == waypoint.id for row in stations) or
                    (bytes(directory_station.name), directory_station.tile_x, directory_station.tile_y) !=
                    (bytes(station.name), station.tile_x, station.tile_y)):
                    raise RuntimeError("Viewport waypoint publication altered the native station directory")
                _, all_entities = request_entity_directory()
                if any(row.kind == 4 for row in all_entities):
                    raise RuntimeError("Region-only waypoint leaked into the aggregate native entity directory")
                print(
                    f"PASS: native station {station.id} {station_name!r} at {station_anchor} and rail waypoint "
                    f"{waypoint.id} {waypoint_name!r} at {single_rail_tile}; station directories retain their scope"
                )

                request_snapshot()
                presentation = NativeSignPresentationRecord.from_buffer_copy(state.native_sign_presentation)
                display_flags = presentation.display_options
                facility_flags = presentation.facility_display_options
                selected_colours = presentation.company_colours[waypoint.owner]
                if (display_flags & ~0xC7 or facility_flags & ~0x5F or any(
                    value >> 8 == 0 or value & 0xFF != 0xFF for value in (
                        selected_colours.frame_rgba, selected_colours.text_rgba,
                        presentation.neutral_colour.frame_rgba, presentation.neutral_colour.text_rgba,
                    )
                )):
                    raise RuntimeError("Native viewport flags or palette alpha are invalid")

                def set_label_options(display: int, facilities: int) -> int:
                    result, _, _, _ = request_command(141, 0, display, facilities)
                    return result

                try:
                    if set_label_options(display_flags ^ 0x40, facility_flags ^ 0x40) != 1:
                        raise RuntimeError("OpenTTD rejected valid waypoint-label and ghost-station display toggles")
                    request_snapshot()
                    if (state.native_sign_presentation.display_options,
                        state.native_sign_presentation.facility_display_options) != (display_flags ^ 0x40, facility_flags ^ 0x40):
                        raise RuntimeError("Native viewport display preferences did not round-trip")
                    if set_label_options(display_flags | 0x08, facility_flags) != 0:
                        raise RuntimeError("Viewport label command accepted the unrelated animation flag")
                    if set_label_options(display_flags, facility_flags | 0x20) != 0:
                        raise RuntimeError("Viewport label command accepted an invalid station facility flag")
                finally:
                    if set_label_options(display_flags, facility_flags) != 1:
                        raise RuntimeError("Native viewport preferences could not be restored")
                print("PASS: native viewport labels use company palette colours and preserve separate waypoint and ghost display controls")

                active = query_waypoint(waypoint.id, limit=1)
                if (active.id, active.parent_id, active.flags, active.station_type, active.vehicle_type,
                    active.owner, active.facilities, (active.anchor_x, active.anchor_y),
                    (active.center_x, active.center_y), bytes(active.name)) != (
                    waypoint.id, waypoint.parent_id, 7, 7, 0, waypoint.owner, 0x81,
                    single_rail_tile, single_rail_tile, bytes(waypoint.name)
                ):
                    raise RuntimeError("Native waypoint detail did not preserve Center, authority, or name metadata")
                if state.waypoint_vehicle_count or state.waypoint_vehicle_total_count or state.waypoint_vehicle_offset:
                    raise RuntimeError("A newly built waypoint unexpectedly had vehicles scheduled")
                page_revision = int(state.waypoint_vehicle_revision)
                if (page_revision == 0 or query_waypoint(waypoint.id, limit=1, revision=page_revision).flags != 7 or
                    state.waypoint_vehicle_revision != page_revision):
                    raise RuntimeError("A valid unchanged empty page failed its native vehicle revision fence")
                for invalid in (query_waypoint(station.id), query_waypoint(waypoint.id, fence=0),
                                query_waypoint(waypoint.id, limit=257), query_waypoint(waypoint.id, offset=-1),
                                query_waypoint(waypoint.id, limit=1, offset=1, revision=page_revision),
                                query_waypoint(waypoint.id, limit=1, revision=page_revision + 1)):
                    if invalid.flags or invalid.id != 0xFFFFFFFF:
                        raise RuntimeError("Native waypoint detail accepted the wrong subtype, map generation, or page bounds")

                def rename_waypoint(name: str, fence: int = generation) -> int:
                    result, _, _, _ = request_command(140, 0, 0, 0, station_id=waypoint.id,
                                                       expected_map_generation=fence, filename=name)
                    return result

                custom = "TTD3D waypoint " + chr(0x03A9)
                if rename_waypoint(custom, fence=0) != 0 or rename_waypoint("x" * 32) != 0:
                    raise RuntimeError("Native waypoint rename accepted a stale generation or an overlength name")
                if rename_waypoint(custom) != 1 or query_waypoint(waypoint.id).name.decode("utf-8") != custom:
                    raise RuntimeError("Native waypoint rename did not publish the UTF-8 name")
                request_snapshot()
                if not any(row.kind == 4 and row.id == waypoint.id and row.name.decode("utf-8") == custom
                           for row in state.entities[:state.entity_count]):
                    raise RuntimeError("Native waypoint rename did not refresh the region label")
                if rename_waypoint("") != 1 or bytes(query_waypoint(waypoint.id).name) != bytes(waypoint.name):
                    raise RuntimeError("Native waypoint rename did not restore its default localized name")

                buoy = None
                buoy_deadline = time.monotonic() + 20
                while buoy is None and time.monotonic() < buoy_deadline:
                    request_snapshot()
                    buoy = next((NativeEntityRecord.from_buffer_copy(row)
                                 for row in state.entities[:state.entity_count]
                                 if row.kind == 4 and row.metric_b == 6), None)
                    if buoy is None:
                        time.sleep(0.15)
                if buoy is None:
                    request_command(127, 1, 0, 0, expected_status=21)
                    catalog = [(record.name.decode("utf-8"), record.selected)
                               for record in state.scripts[:state.script_count]]
                    logs = (Path(stderr.name), temp_path / "openttd.log")
                    diagnostics = "\n".join(log.read_text(encoding="utf-8", errors="replace")[-5000:]
                                            for log in logs if log.is_file())
                    raise RuntimeError(
                        f"The temporary GameScript did not publish a neutral buoy. Catalog={catalog}, "
                        f"paused={state.native_paused}. Native logs: {diagnostics}"
                    )
                buoy_detail = query_waypoint(buoy.id, limit=1)
                if (buoy_detail.station_type, buoy_detail.vehicle_type, buoy_detail.owner,
                    buoy_detail.facilities, buoy_detail.flags) != (6, 2, 0x10, 0x90, 7):
                    raise RuntimeError("Native buoy view did not preserve neutral ownership, dock facilities or rename permission")
                buoy_name = "TTD3D neutral buoy"
                result, error, _, _ = request_command(140, 0, 0, 0, station_id=buoy.id,
                                                       expected_map_generation=generation, filename=buoy_name)
                if result != 1 or query_waypoint(buoy.id).name.decode("utf-8") != buoy_name:
                    raise RuntimeError(f"Native buoy rename rejected an active company: {result}/{error}")
                print("PASS: native neutral buoy publishes ship details and can be renamed by a valid company")

                request_command(32, 0, 0, 0, expected_status=6)
                locomotive = next((row.id for row in state.engines[:state.engine_count]
                                   if row.vehicle_type == 0 and not (row.flags & 1)), None)
                if locomotive is None:
                    raise RuntimeError("The waypoint fixture has no available native locomotive")
                depot_result, depot_error, _, _ = request_command(22, 0, *depot_tile)
                if depot_result != 1:
                    raise RuntimeError(f"Waypoint fixture rail depot build failed: {depot_result}/{depot_error}")
                trains = []
                for train_name in ("TTD3D waypoint train A", "TTD3D waypoint train B", "TTD3D unordered train"):
                    result, error, _, _ = request_command(23, locomotive, *depot_tile)
                    if result != 1:
                        raise RuntimeError(f"Waypoint fixture could not buy a native train: {result}/{error}")
                    request_snapshot(*depot_tile, max_region_side=1)
                    new_trains = [row.id for row in state.vehicles[:state.vehicle_count]
                                  if row.owner == state.local_company and row.vehicle_type == 0 and row.role_flags & 1
                                  and row.id not in trains]
                    if len(new_trains) != 1:
                        raise RuntimeError(f"Expected one new depot train, got {new_trains}")
                    trains.append(new_trains[0])
                    if request_command(38, 0, trains[-1], 0, filename=train_name)[0] != 1:
                        raise RuntimeError("Native fixture could not distinguish its scheduled and unscheduled trains")

                order_deadline = time.monotonic() + 25
                while time.monotonic() < order_deadline:
                    first_page = query_waypoint(waypoint.id, limit=1)
                    if first_page.flags == 7 and state.waypoint_vehicle_total_count == 2:
                        break
                    time.sleep(0.1)
                else:
                    raise RuntimeError(
                        f"Native scripts did not schedule both fixture trains: expected={trains[:2]}, "
                        f"published total={state.waypoint_vehicle_total_count}"
                    )

                page_revision = int(state.waypoint_vehicle_revision)
                page_vehicle_ids = []
                for offset in (0, 1):
                    detail = query_waypoint(waypoint.id, limit=1, offset=offset, revision=page_revision)
                    first = state.waypoint_vehicles[0]
                    if (detail.flags, state.waypoint_vehicle_total_count, state.waypoint_vehicle_count,
                        state.waypoint_vehicle_offset, state.waypoint_vehicle_revision, first.vehicle_type,
                        first.owner) != (7, 2, 1, offset, page_revision, 0, waypoint.owner):
                        raise RuntimeError("Waypoint vehicle page did not match its native total, offset, type or revision")
                    page_vehicle_ids.append(first.id)
                if set(page_vehicle_ids) != set(trains[:2]) or page_revision == 0:
                    raise RuntimeError(f"Native waypoint vehicle membership was wrong: {page_vehicle_ids} vs {trains[:2]}")
                if (query_waypoint(waypoint.id, limit=1, offset=2, revision=page_revision).flags != 7 or
                    state.waypoint_vehicle_count or state.waypoint_vehicle_offset != 2):
                    raise RuntimeError("Waypoint vehicle paging rejected the exact empty end page")

                if waypoint_fixture_save is not None:
                    save_name = "ttd3d_waypoint_dedicated_fixture"
                    if request_command(17, 0, 0, 0, filename=save_name)[0] != 1:
                        raise RuntimeError("Native waypoint fixture could not save a dedicated test world")
                    fixture_file = temp_path / "save" / f"{save_name}.sav"
                    save_deadline = time.monotonic() + 15
                    while not fixture_file.is_file() and time.monotonic() < save_deadline:
                        time.sleep(0.1)
                    saved_world = fixture_file.read_bytes()
                    if not saved_world:
                        raise RuntimeError("The waypoint fixture produced an empty save")
                    with waypoint_fixture_save.open("xb") as destination:
                        destination.write(saved_world)

                removed_train, remaining_train = trains[:2]
                if (request_command(38, 0, removed_train, 0, filename="TTD3D cleared train")[0] != 1 or
                    request_command(27, 0, removed_train, 0)[0] != 1):
                    raise RuntimeError("Native fixture could not clear one train's real waypoint order")
                stale = query_waypoint(waypoint.id, limit=1, offset=1, revision=page_revision)
                if stale.flags or state.waypoint_vehicle_count or state.waypoint_vehicle_revision:
                    raise RuntimeError("Waypoint paging reused an old membership revision after an actual order removal")
                fresh = query_waypoint(waypoint.id, limit=1)
                if (fresh.flags != 7 or state.waypoint_vehicle_total_count != 1 or state.waypoint_vehicle_count != 1 or
                    state.waypoint_vehicles[0].id != remaining_train or state.waypoint_vehicle_revision == page_revision):
                    raise RuntimeError("Native waypoint list did not converge to the train that retained its waypoint order")
                print(f"PASS: native waypoint paged scheduled trains {page_vehicle_ids}, excluded {trains[2]}, and fenced removal of {removed_train}")

                for end in (station_left, station_right):
                    result, error, _, _ = request_command(10, (1 << 17) | (1 << 1), *end, station_id=station.id,
                                                           expected_map_generation=generation)
                    if result != 1:
                        raise RuntimeError(f"Could not extend native station across its future label gap: {result}/{error}")
                result, error, _, _ = request_command(11, 1 << 1, *station_anchor)
                if result != 1:
                    raise RuntimeError(f"Could not remove the center station tile: {result}/{error}")
                request_snapshot(*station_anchor, max_region_side=1)
                gap_labels = [row for row in state.entities[:state.entity_count]
                              if row.kind == 1 and row.id == station.id]
                if (state.tile_count != 1 or state.tiles[0].tile_type == 5 or len(gap_labels) != 1 or
                    (gap_labels[0].tile_x, gap_labels[0].tile_y, gap_labels[0].metric_a, bytes(gap_labels[0].name)) !=
                    (*station_anchor, 1, bytes(station.name))):
                    raise RuntimeError("Native active station label disappeared from its non-facility anchor")
                print(f"PASS: live station label {station.id} was published at non-facility anchor {station_anchor}")

                station_remove = request_command(11, 1 << 1, *station_left, *station_right)
                waypoint_remove = request_command(80, 0, *single_rail_tile)
                if station_remove[0] != 1 or waypoint_remove[0] != 1:
                    raise RuntimeError(f"Native ghost fixture could not remove the final station/waypoint tiles: "
                                       f"station={station_remove[:2]}, waypoint={waypoint_remove[:2]}")
                for item, point, facilities in ((station, station_anchor, 0x00), (waypoint, single_rail_tile, 0x80)):
                    request_snapshot(*point, max_region_side=1)
                    relevant = [row for row in state.entities[:state.entity_count]
                                if row.kind == item.kind and row.id == item.id]
                    if (state.tile_count != 1 or state.tiles[0].tile_type == 5 or len(relevant) != 1 or
                        (relevant[0].metric_a, relevant[0].tile_x, relevant[0].tile_y, bytes(relevant[0].name)) !=
                        (facilities, *point, bytes(item.name)) or (item.kind == 4 and relevant[0].metric_b != 7)):
                        raise RuntimeError(f"Native ghost label {item.kind}/{item.id} did not remain at the removed tile's anchor")
                ghost = query_waypoint(waypoint.id, limit=1)
                if ((ghost.flags, ghost.center_x, ghost.center_y) != (1, *single_rail_tile) or
                    state.waypoint_vehicle_total_count or rename_waypoint(custom) != 0):
                    raise RuntimeError("An inactive waypoint did not retain Center or allowed an active-only action")
                print("PASS: map-fenced waypoint detail, UTF-8 rename/reset, and native ghost labels survived facility removal")
                return 0

            if args.map_signs_only:
                current_generation = int(state.map_generation)
                if current_generation == 0:
                    raise RuntimeError("Map sign fixture requires an authoritative map generation")

                def read_signs() -> tuple[int, list[MapSignRecord]]:
                    revision, cursor = 0, 0
                    records = []
                    while cursor != 0xFFFFFFFF:
                        request_command(136, revision, cursor, 1, expected_status=24,
                                        expected_map_generation=current_generation)
                        if state.sign_count > 1 or state.sign_revision == 0:
                            raise RuntimeError("Invalid native map sign page")
                        if cursor and (state.sign_revision != revision or state.sign_count == 0):
                            raise RuntimeError("Native sign page lost its revision or continuation row")
                        revision = int(state.sign_revision)
                        records.extend(MapSignRecord.from_buffer_copy(row) for row in state.signs[:state.sign_count])
                        next_cursor = int(state.sign_next_cursor)
                        if next_cursor != 0xFFFFFFFF and next_cursor != cursor + state.sign_count:
                            raise RuntimeError("Native sign pagination did not advance by the emitted rows")
                        cursor = next_cursor
                    if len({row.id for row in records}) != len(records):
                        raise RuntimeError("Paged native sign readback returned duplicate IDs")
                    return revision, records

                initial_revision, initial_rows = read_signs()
                if initial_rows:
                    raise RuntimeError("The empty stock map sign fixture unexpectedly contains signs")
                if args.mode == "dedicated":
                    result, error, _, _ = request_command(137, 0, 12, 12, expected_map_generation=current_generation)
                    if result != 0 or error != NETWORK_COMMAND_NOT_SUPPORTED:
                        raise RuntimeError(f"Dedicated sign placement was not rejected: {result}/{error:#x}")
                    result, error, _, _ = request_command(138, initial_revision, 0, 255, filename="Dedicated",
                                                          expected_map_generation=current_generation)
                    if result != 0 or error != NETWORK_COMMAND_NOT_SUPPORTED or read_signs() != (initial_revision, []):
                        raise RuntimeError("Dedicated mode changed the sign pool or rejected a read-only listing")
                    print("PASS: native dedicated sign directory is readable and place and rename requests are rejected")
                    return 0

                def place_sign(x: int, y: int) -> int:
                    result, error, cost, _ = request_command(137, 0, x, y, expected_map_generation=current_generation)
                    sign_id = int(state.command_sign_id)
                    if result != 1 or not 0 <= sign_id < 64000 or cost != 0:
                        raise RuntimeError(f"Native sign placement failed: {result}/{error:#x}, cost={cost}, id={sign_id}")
                    return sign_id

                def rename_sign(sign_id: int, name: str, colour: int = 255) -> None:
                    revision = int(state.sign_revision)
                    result, error, cost, _ = request_command(138, revision, sign_id, colour, filename=name,
                                                             expected_map_generation=current_generation)
                    if result != 1 or cost != 0 or state.sign_revision == revision:
                        raise RuntimeError(f"Native sign edit failed: {result}/{error:#x}, cost={cost}")

                first = place_sign(12, 12)
                first_revision, rows = read_signs()
                if len(rows) != 1 or rows[0].id != first or rows[0].flags != 3 or rows[0].owner != state.local_company or (
                        rows[0].x, rows[0].y) != (12 * 16, 12 * 16) or not rows[0].name:
                    raise RuntimeError("Native placement omitted the default sign name, coordinates, ownership, or editability")

                second = place_sign(13, 12)
                request_command(136, first_revision, 1, 1, expected_status=2,
                                expected_map_generation=current_generation)
                if state.sign_count != 0:
                    raise RuntimeError("Native readback accepted a stale page")
                result, error, _, _ = request_command(138, first_revision, first, 255, filename="Stale name",
                                                       expected_map_generation=current_generation)
                if result != 0 or error != INVALID_REQUEST:
                    raise RuntimeError("Native edit accepted a stale sign revision")

                rename_sign(first, "Station 10")
                rename_sign(second, "Station 2")
                third = place_sign(14, 12)
                long_name = "\U0001F680" * 31
                rename_sign(third, long_name)
                revision, rows = read_signs()
                if len(rows) != 3 or rows.index(next(row for row in rows if row.id == second)) >= rows.index(
                        next(row for row in rows if row.id == first)):
                    raise RuntimeError("Native natural sign ordering across pages did not place Station 2 before Station 10")
                if next(row for row in rows if row.id == third).name.decode("utf-8") != long_name:
                    raise RuntimeError("Native sign readback lost one of 31 four-byte UTF-8 characters")
                result, _, _, _ = request_command(138, revision, third, 255, filename="z" * 32,
                                                  expected_map_generation=current_generation)
                if result != 0 or next(row for row in read_signs()[1] if row.id == third).name.decode("utf-8") != long_name:
                    raise RuntimeError("Native command accepted an over-length sign name")

                save_name = "ttd3d_map_signs_fixture"
                if request_command(17, 0, 0, 0, filename=save_name)[0] != 1:
                    raise RuntimeError("Could not save the native map sign fixture")
                rename_sign(third, "")
                if any(row.id == third for row in read_signs()[1]):
                    raise RuntimeError("Empty native rename did not delete the selected sign")
                old_generation = current_generation
                old_epoch = int(state.server_epoch)
                name, directory = select_fios_file(0, save_name + ".sav")
                if request_command(18, 0, 0, 0, filename=name, directory=directory)[0] != 1:
                    raise RuntimeError("Could not reload the native map sign fixture")
                request_snapshot(0, 0)
                current_generation = int(state.map_generation)
                revision, rows = read_signs()
                if current_generation == old_generation or state.server_epoch != old_epoch or len(rows) != 3 or not any(
                        row.id == third and row.name.decode("utf-8") == long_name for row in rows):
                    raise RuntimeError("Native save reload did not restore all sign data in a fresh map generation")
                result, error, _, _ = request_command(138, revision, third, 255, filename="Stale world",
                                                       expected_map_generation=old_generation)
                if result != 0 or error != INVALID_REQUEST:
                    raise RuntimeError("Native sign edit crossed a map replacement")
                print("PASS: native sign placement IDs, default labels, ownership, paged natural order, 31-scalar UTF-8, deletion, and save replay")

                editor_result, editor_error, _, _ = request_command(
                    61, 0, 7, 6, command_width=3,
                    command_new_game_options={"landscape": 0, "land_generator": 0,
                                              "tgen_smoothness": 1, "variety": 2, "starting_year": 1950})
                if editor_result != 1:
                    raise RuntimeError(f"Could not enter Scenario Editor for a native deity sign: {editor_error:#x}")
                request_snapshot(0, 0, max_region_side=64)
                if (state.native_game_mode & 0xFF) != 2 or state.company_valid:
                    raise RuntimeError("Map sign editor fixture did not enter Scenario Editor")
                current_generation = int(state.map_generation)
                editor_sign = place_sign(12, 12)
                rename_sign(editor_sign, "Editor sign", colour=4)
                _, rows = read_signs()
                if len(rows) != 1 or rows[0].id != editor_sign or rows[0].owner != 0x12 or rows[0].flags != 5 or rows[0].colour != 4:
                    raise RuntimeError("Scenario Editor sign lost native deity ownership, color, or editability")
                print("PASS: Scenario Editor sign keeps native deity ownership and its authoritative selected color")
                return 0

            if args.catenary_only:
                # The fixture starts a clean stock world in a year when both
                # vanilla powered types are available. Runtime rendering does
                # not depend on these fixture-only built-in type identifiers.
                electric_rail = 1  # RAILTYPE_ELECTRIC
                powered_tram = 1  # ROADTYPE_TRAM
                request_snapshot(0, 0)
                if state.native_starting_year != 2050 or not state.company_valid:
                    raise RuntimeError("Catenary fixture expected a local company in the deterministic 2050 world")
                if not any(row.type == electric_rail and row.flags & 0x02 for row in state.rail_types[:state.rail_type_count]):
                    raise RuntimeError("Vanilla electric rail is unavailable in the catenary fixture")
                if not any(row.type == powered_tram and (row.flags & 0x06) == 0x06 for row in state.road_types[:state.road_type_count]):
                    raise RuntimeError("Vanilla powered tram is unavailable in the catenary fixture")

                flat_ground = {(tile.x, tile.y): tile.corner_north_height for tile in state.tiles[:state.tile_count]
                               if tile.tile_type == 0 and tile.slope == 0 and tile.owner == 16}
                available = set(flat_ground)
                selected: dict[str, tuple[int, int]] = {}

                def build_catenary_fixture(label: str, kind: int, argument: int, dx: int = 0, dy: int = 0) -> None:
                    for x, y in sorted(available):
                        positions = {(x + i * dx, y + i * dy) for i in range(3)}
                        if not positions <= available:
                            continue
                        result, _, _, _ = request_command(kind, argument, x, y, x + 2 * dx, y + 2 * dy)
                        if result == 1:
                            available.difference_update(positions)
                            selected[label] = (x + dx, y + dy)
                            return
                    raise RuntimeError(f"Could not build the {label} catenary fixture")

                build_catenary_fixture("electric rail", 2, (electric_rail << 8) | 5)  # Track::Right
                build_catenary_fixture("conventional rail", 2, 2)  # Track::Upper
                build_catenary_fixture("road", 4, 0, dx=1)
                build_catenary_fixture("tram", 4, (powered_tram << 8) | 1, dy=1)

                # A short level bridge leaves exactly one native height level
                # above the perpendicular electrified track. Verify that the
                # underlying e-rail retains its route and low-bridge marker.
                for x, y in sorted(available):
                    route = ((x, y), (x + 1, y), (x + 2, y))
                    if any(point not in available or flat_ground[point] != flat_ground[(x, y)] for point in route):
                        continue
                    underpass = route[1]
                    result, _, _, _ = request_command(2, (electric_rail << 8) | 1, *underpass)  # Track::Y
                    if result != 1:
                        continue
                    result, _, _, _ = request_command(58, electric_rail << 8, *route[0], *route[2])
                    if result == 1:
                        selected["electric rail below low bridge"] = underpass
                        selected["electric rail first bridge head"] = route[0]
                        selected["electric rail second bridge head"] = route[2]
                        break
                    cleanup_result, cleanup_error, _, _ = request_command(3, 1, *underpass)
                    if cleanup_result != 1:
                        raise RuntimeError(f"Failed to clear rejected low bridge fixture: {cleanup_error:#x}")
                else:
                    raise RuntimeError("Could not build an electrified bridge over the perpendicular rail fixture")

                def catenary_state() -> dict[str, tuple[tuple[int, ...], tuple[int, ...]]]:
                    request_snapshot(0, 0)
                    tiles = {(tile.x, tile.y): tile for tile in state.tiles[:state.tile_count]}
                    records = {}
                    for label, point in selected.items():
                        tile = tiles[point]
                        geometry = (tile.tile_type, tile.rail_type, tile.rail_track_bits,
                                    tile.road_type, tile.road_bits, tile.signal_reserved & 0x0F)
                        wires = (tile.rail_catenary_track_bits, tile.road_catenary_bits,
                                 tile.tram_catenary_bits, tile.catenary_flags)
                        records[label] = (geometry, wires)
                    return records

                before = catenary_state()
                expected_wires = {
                    "electric rail": (1 << 5, 0, 0, 0), "conventional rail": (0, 0, 0, 0),
                    "road": (0, 0, 0, 0), "tram": (0, 0, 0x05, 0),
                    "electric rail below low bridge": (1 << 1, 0, 0, 0x02),
                    "electric rail first bridge head": (1, 0, 0, 0),
                    "electric rail second bridge head": (1, 0, 0, 0),
                }
                for label, expected in expected_wires.items():
                    if before[label][1] != expected:
                        raise RuntimeError(f"{label} actual wire masks {before[label][1]} do not match {expected}")
                if (before["electric rail"][0][1:3] != (electric_rail, 1 << 5) or
                        before["conventional rail"][0][1:3] != (0, 1 << 2) or
                        before["road"][0][3:5] != (0, 0x0A) or before["tram"][0][5] != 0x05):
                    raise RuntimeError(f"The catenary fixture did not build the expected track directions: {before}")

                result, error, _, _ = request_command(67, 4, 1, 0, setting_name="vehicle.disable_elrails")
                if result != 1:
                    raise RuntimeError(f"Native Disable Electrified Railways setting change failed: {result}/{error}")
                disabled = catenary_state()
                for label, (geometry, masks) in before.items():
                    if label.startswith("electric rail"):
                        masks = (0, 0, 0, 0)
                    if disabled[label] != (geometry, masks):
                        raise RuntimeError(f"Disabling electric rail changed the wrong geometry/masks: {label} {before[label]} -> {disabled[label]}")
                result, error, _, _ = request_command(67, 4, 0, 0, setting_name="vehicle.disable_elrails")
                if result != 1 or catenary_state() != before:
                    raise RuntimeError(f"Restoring electric rail did not restore only the wire routes: {result}/{error}")
                print(f"PASS: native catenary publishes electric rail and tram directions, conventional road and rail masks stay zero, and the electrification setting changes only the electric rail wire. Tiles={selected}")
                return 0

            if args.mode == "singleplayer" and state.company_valid:
                original_company_name = bytes(state.native_company_name).split(b"\0", 1)[0].decode("utf-8")
                original_president_name = bytes(state.native_president_name).split(b"\0", 1)[0].decode("utf-8")
                if not original_company_name or not original_president_name:
                    raise RuntimeError("OpenTTD omitted the active company's native company or president name")
                company_probe = "TTD3D Company Probe"
                president_probe = "TTD3D President Probe"
                result, error, _, _ = request_command(112, 0, 0, 0, filename=company_probe)
                if result != 1 or error not in (0, 65535):
                    raise RuntimeError(f"OpenTTD rejected company rename probe: {result}/{error}")
                result, error, _, _ = request_command(113, 0, 0, 0, filename=president_probe)
                if result != 1 or error not in (0, 65535):
                    raise RuntimeError(f"OpenTTD rejected president rename probe: {result}/{error}")
                request_snapshot(0, 0)
                if (bytes(state.native_company_name).split(b"\0", 1)[0].decode("utf-8") != company_probe or
                        bytes(state.native_president_name).split(b"\0", 1)[0].decode("utf-8") != president_probe):
                    raise RuntimeError("OpenTTD rename commands did not round-trip through the authoritative snapshot")
                for kind in (112, 113):
                    result, error, _, _ = request_command(kind, 0, 0, 0)
                    if result != 1 or error not in (0, 65535):
                        raise RuntimeError(f"OpenTTD rejected native identity reset request {kind}: {result}/{error}")
                request_snapshot(0, 0)
                reset_company_name = bytes(state.native_company_name).split(b"\0", 1)[0].decode("utf-8")
                reset_president_name = bytes(state.native_president_name).split(b"\0", 1)[0].decode("utf-8")
                if (not reset_company_name or not reset_president_name or
                        reset_company_name == company_probe or reset_president_name == president_probe):
                    raise RuntimeError("OpenTTD identity reset commands did not restore native default display names")
                result, error, _, _ = request_command(112, 0, 0, 0, filename=original_company_name)
                if result != 1 or error not in (0, 65535):
                    raise RuntimeError(f"OpenTTD failed to restore the company name after the rename probe: {result}/{error}")
                result, error, _, _ = request_command(113, 0, 0, 0, filename=original_president_name)
                if result != 1 or error not in (0, 65535):
                    raise RuntimeError(f"OpenTTD failed to restore the president name after the rename probe: {result}/{error}")
                request_snapshot(0, 0)
                if (bytes(state.native_company_name).split(b"\0", 1)[0].decode("utf-8") != original_company_name or
                        bytes(state.native_president_name).split(b"\0", 1)[0].decode("utf-8") != original_president_name):
                    raise RuntimeError("OpenTTD rename probe did not restore the original visible company identity")
                print("PASS: native company and president rename/reset commands round-trip and restore the original display names")

            def request_map_overview(authority_town_id: int | None = None) -> list[int]:
                nonlocal sequence, owns_request_mutex
                mutex_result = kernel32.WaitForSingleObject(request_mutex, 0)
                if mutex_result not in (0, 0x80):
                    raise TimeoutError("Another bridge client owns the shared request slot")
                owns_request_mutex = True
                sequence += 1
                state.request_x = state.request_y = 0
                state.request_width = state.request_height = 0
                state.request_argument = (REQUEST_FLAG_TOWN_AUTHORITY_OVERVIEW | authority_town_id
                                          if authority_town_id is not None else 0)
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
                       cell.elevation_quarters > 4 * 255 or not (cell.feature_flags & (1 << cell.tile_type)) or
                       (authority_town_id is None and cell.reserved != 0) or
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

            def verify_native_authority_overview() -> None:
                town_total, towns = request_entity_directory(3, 0, MAX_REGION_ENTITIES)
                if not towns:
                    raise RuntimeError("Authority overview conformance requires a populated town directory")
                town = towns[0]
                detail = request_town_detail(town.id)
                if not detail.valid or detail.reserved <= 0 or state.map_width <= 0 or state.map_height <= 0:
                    raise RuntimeError(f"Town {town.id} has no valid native Local Authority distance or map dimensions")

                request_map_overview(town.id)
                coverage = [cell.reserved for cell in state.map_overview]
                center_x = min(MAP_OVERVIEW_SIDE - 1,
                    ((2 * detail.tile_x + 1) * MAP_OVERVIEW_SIDE) // (2 * state.map_width))
                center_y = min(MAP_OVERVIEW_SIDE - 1,
                    ((2 * detail.tile_y + 1) * MAP_OVERVIEW_SIDE) // (2 * state.map_height))
                center_coverage = coverage[center_y * MAP_OVERVIEW_SIDE + center_x]
                if center_coverage == 0 or not any(value == 0 for value in coverage):
                    raise RuntimeError("Native authority overview must cover the town center and leave outside cells clear")

                verified_towns = 1
                town_owned_road_count = 0
                if len(towns) == town_total and state.map_width <= 256 and state.map_height <= 256:
                    prev_origin = (state.tiles[0].x, state.tiles[0].y) if state.tile_count > 0 else None
                    map_w, map_h = state.map_width, state.map_height
                    tile_meta: list[tuple[int, int, int] | None] = [None] * (map_w * map_h)
                    try:
                        for origin_y in range(0, map_h, 128):
                            for origin_x in range(0, map_w, 128):
                                request_snapshot(origin_x, origin_y)
                                for tile in state.tiles[:state.tile_count]:
                                    tile_meta[tile.y * map_w + tile.x] = (tile.tile_type, tile.feature_flags, tile.parent_id)
                    finally:
                        if prev_origin is not None:
                            request_snapshot(*prev_origin)
                    if any(entry is None for entry in tile_meta):
                        raise RuntimeError("Failed to gather complete tile map for authority overview parity verification")

                    town_centers = [(t.id, t.tile_x, t.tile_y) for t in towns]
                    authority_distance = detail.reserved

                    def expected_authority_overview(selected_id: int, sel_x: int, sel_y: int) -> tuple[list[int], int]:
                        expected = [0] * MAP_OVERVIEW_CELLS
                        owned_roads = 0
                        other_towns = [
                            (oid, ox, oy) for oid, ox, oy in town_centers
                            if oid != selected_id and abs(ox - sel_x) + abs(oy - sel_y) < authority_distance * 2
                        ]
                        side = MAP_OVERVIEW_SIDE
                        for cell_y in range(side):
                            y0 = cell_y * map_h // side
                            y1 = max(y0 + 1, (cell_y + 1) * map_h // side)
                            for cell_x in range(side):
                                x0 = cell_x * map_w // side
                                x1 = max(x0 + 1, (cell_x + 1) * map_w // side)
                                covered = 0
                                total = 0
                                for ty in range(y0, y1):
                                    row_offset = ty * map_w
                                    for tx in range(x0, x1):
                                        total += 1
                                        ttype, fflags, pid = tile_meta[row_offset + tx]  # type: ignore[misc]
                                        in_zone = False
                                        if ttype == 3:
                                            in_zone = (pid == selected_id)
                                        elif ttype == 2 and (fflags & 0x10) == 0:
                                            if pid != 0xFFFFFFFF and (pid & ROAD_PARENT_HAS_TOWN_FLAG):
                                                road_tid = pid & ROAD_PARENT_TOWN_ID_MASK
                                                if road_tid != 0xFFFF:
                                                    if pid & ROAD_PARENT_TOWN_OWNED_FLAG:
                                                        in_zone = (road_tid == selected_id)
                                                        if in_zone:
                                                            owned_roads += 1
                                                    else:
                                                        in_zone = (road_tid == selected_id and
                                                            abs(tx - sel_x) + abs(ty - sel_y) < authority_distance)
                                        else:
                                            sel_dist = abs(tx - sel_x) + abs(ty - sel_y)
                                            if sel_dist < authority_distance:
                                                in_zone = True
                                                for oid, ox, oy in other_towns:
                                                    odist = abs(tx - ox) + abs(ty - oy)
                                                    if odist < sel_dist or (odist == sel_dist and oid < selected_id):
                                                        in_zone = False
                                                        break
                                        if in_zone:
                                            covered += 1
                                if covered > 0 and total > 0:
                                    expected[cell_y * side + cell_x] = max(1, (covered * 255 + total // 2) // total)
                        return expected, owned_roads

                    expected_primary, town_owned_road_count = expected_authority_overview(town.id, detail.tile_x, detail.tile_y)
                    if coverage != expected_primary:
                        mismatch = next(idx for idx in range(MAP_OVERVIEW_CELLS) if coverage[idx] != expected_primary[idx])
                        raise RuntimeError(
                            f"Native authority overview mismatch for town {town.id} at cell {mismatch}: "
                            f"got {coverage[mismatch]}, expected {expected_primary[mismatch]}"
                        )
                    if town_owned_road_count == 0:
                        raise RuntimeError(f"Expected town {town.id} to publish at least one town-owned road tile in native snapshot")

                    if len(towns) >= 2:
                        second = towns[1]
                        second_detail = request_town_detail(second.id)
                        if not second_detail.valid:
                            raise RuntimeError(f"Town {second.id} detail unavailable for secondary authority overview check")
                        request_map_overview(second.id)
                        second_coverage = [cell.reserved for cell in state.map_overview]
                        expected_second, _ = expected_authority_overview(second.id, second_detail.tile_x, second_detail.tile_y)
                        if second_coverage != expected_second or second_coverage == coverage:
                            raise RuntimeError(f"Secondary town {second.id} authority overview failed exact parity or distinctness check")
                        verified_towns = 2

                request_map_overview(0xFFFF)
                if any(cell.reserved for cell in state.map_overview):
                    raise RuntimeError("Invalid town ID produced Local Authority overview coverage")
                request_map_overview()
                if any(cell.reserved for cell in state.map_overview):
                    raise RuntimeError("Unselected native map overview retained town-zone coverage")
                print(
                    f"PASS: native authority overview matches ClosestTownFromTile across all {MAP_OVERVIEW_CELLS} cells "
                    f"for {verified_towns} town(s) (town {town.id} road_tiles={town_owned_road_count}), "
                    f"rejects invalid town IDs, and clears when disabled"
                )

            def verify_town_and_industry_management() -> None:
                history_evidence = {scale: {"valid": 0, "nonzero": 0} for scale in ("month", "quarter", "year")}

                def record_history_evidence(row, scale: str) -> None:
                    mask = getattr(row, f"history_{scale}_valid_mask")
                    production_name = "production_history" if scale == "month" else f"production_{scale}_history"
                    transported_name = "transported_history" if scale == "month" else f"transported_{scale}_history"
                    production = getattr(row, production_name)
                    transported = getattr(row, transported_name)
                    history_evidence[scale]["valid"] += mask.bit_count()
                    history_evidence[scale]["nonzero"] += sum(
                        1 for index in range(MAX_CARGO_HISTORY_MONTHS)
                        if mask & (1 << index) and (production[index] != 0 or transported[index] != 0)
                    )

                town_total, town_rows = request_entity_directory(3, 0, MAX_REGION_ENTITIES)
                ind_total, ind_rows = request_entity_directory(2, 0, MAX_REGION_ENTITIES)
                if town_total == 0 or not town_rows:
                    raise RuntimeError("Native entity directory returned no towns")
                if ind_total == 0 or not ind_rows:
                    raise RuntimeError("Native entity directory returned no industries")

                sample_town = town_rows[0]
                sample_town_name = bytes(sample_town.name).split(b"\0", 1)[0].decode("utf-8")
                town_detail = request_town_detail(sample_town.id)
                if town_detail.valid != 1 or town_detail.town_id != sample_town.id:
                    raise RuntimeError(f"QueryTownDetail failed for valid town {sample_town.id}")
                validate_history_capture_date(town_detail, f"Town {sample_town.id}")
                detail_town_name = bytes(town_detail.name).split(b"\0", 1)[0].decode("utf-8")
                if detail_town_name != sample_town_name or town_detail.population != sample_town.metric_a or town_detail.num_houses != sample_town.metric_b:
                    raise RuntimeError("QueryTownDetail summary disagrees with NativeEntityRecord")
                if town_detail.reserved <= 0 or town_detail.reserved > 64:
                    raise RuntimeError(f"QueryTownDetail returned invalid native authority distance {town_detail.reserved}")
                if (sample_town.metric_c & 0xFFFF) != town_detail.growth_rate or ((sample_town.metric_c >> 16) & 0xFFFF) != town_detail.grow_counter:
                    raise RuntimeError("NativeEntityRecord town growth_rate/grow_counter disagrees with QueryTownDetail")
                if ((sample_town.metric_d >> 16) & 0xFFFF) != min(town_detail.growth_days, 0xFFFF):
                    raise RuntimeError("NativeEntityRecord town growth_days disagrees with QueryTownDetail")
                if (sample_town.reserved & 0x01FF) != (town_detail.flags & 0x01FF):
                    raise RuntimeError(f"NativeEntityRecord town flags {sample_town.reserved:#x} disagree with QueryTownDetail {town_detail.flags:#x}")
                if town_detail.supplied_count < 2:
                    raise RuntimeError(f"QueryTownDetail expected Passengers & Mail supplied entries, got {town_detail.supplied_count}")
                for sup_idx in range(town_detail.supplied_count):
                    sup = town_detail.supplied[sup_idx]
                    sup_name = bytes(sup.cargo_name).split(b"\0", 1)[0].decode("utf-8")
                    if not sup_name or sup.pct_transported_last_month > 100 or sup.legend_a == 0:
                        raise RuntimeError(f"Invalid town supplied cargo row: name={sup_name!r}, pct={sup.pct_transported_last_month}")
                    for range_name in ("month", "quarter", "year"):
                        validate_cargo_history_series(sup, f"Town {sup_name}", range_name)
                        record_history_evidence(sup, range_name)
                    validate_cargo_history_rollups(sup, f"Town {sup_name}", town_detail.history_capture_economy_month)
                if town_detail.action_count != 8:
                    raise RuntimeError(f"QueryTownDetail expected 8 Local Authority actions, got {town_detail.action_count}")
                for act_idx in range(town_detail.action_count):
                    act = town_detail.actions[act_idx]
                    act_name = bytes(act.name).split(b"\0", 1)[0].decode("utf-8")
                    act_desc = bytes(act.description).split(b"\0", 1)[0].decode("utf-8")
                    if act.action != act_idx or act.cost <= 0 or not act_name or not act_desc:
                        raise RuntimeError(f"Invalid Local Authority action record {act_idx}: cost={act.cost}, name={act_name!r}")
                invalid_town = request_town_detail(65000)
                if invalid_town.valid != 0 or invalid_town.supplied_count != 0:
                    raise RuntimeError("QueryTownDetail returned valid=1 for nonexistent town 65000")

                producing_ind = next((row for row in ind_rows if ((row.metric_c >> 16) & 0xFF) > 0), None)
                accepting_ind = next((row for row in ind_rows if ((row.metric_c >> 24) & 0xFF) > 0), None)
                if producing_ind is None or accepting_ind is None:
                    raise RuntimeError("Expected at least one producing industry and one accepting industry on the generated map")
                for label, ind_row in (("producing", producing_ind), ("accepting", accepting_ind)):
                    ind_detail = request_industry_detail(ind_row.id)
                    if ind_detail.valid != 1 or ind_detail.industry_id != ind_row.id:
                        raise RuntimeError(f"QueryIndustryDetail failed for {label} industry {ind_row.id}")
                    validate_history_capture_date(ind_detail, f"Industry {ind_row.id}")
                    ind_name = bytes(ind_detail.name).split(b"\0", 1)[0].decode("utf-8")
                    ind_type_name = bytes(ind_detail.type_name).split(b"\0", 1)[0].decode("utf-8")
                    if not ind_name or not ind_type_name or ind_detail.width == 0 or ind_detail.height == 0:
                        raise RuntimeError(f"Incomplete {label} industry metadata: {ind_name!r} / {ind_type_name!r}")
                    if ind_row.metric_d != ind_detail.industry_type or (ind_row.metric_c & 0xFF) != ind_detail.prod_level:
                        raise RuntimeError("NativeEntityRecord industry type or prod_level disagrees with QueryIndustryDetail")
                    rate_sum = 0
                    waiting_sum = 0
                    prod_mask = 0
                    for p_idx in range(ind_detail.produced_count):
                        p = ind_detail.produced[p_idx]
                        p_name = bytes(p.cargo_name).split(b"\0", 1)[0].decode("utf-8")
                        if p.cargo_type >= 64 or not p_name or p.pct_transported_last_month > 100 or p.legend_a == 0:
                            raise RuntimeError(f"Invalid produced cargo row on industry {ind_row.id}: {p_name!r}")
                        for range_name in ("month", "quarter", "year"):
                            validate_cargo_history_series(p, f"Industry {p_name}", range_name)
                            record_history_evidence(p, range_name)
                        validate_cargo_history_rollups(p, f"Industry {p_name}", ind_detail.history_capture_economy_month)
                        rate_sum += p.rate
                        waiting_sum += p.waiting
                        prod_mask |= 1 << p.cargo_type
                    acc_mask = 0
                    for a_idx in range(ind_detail.accepted_count):
                        a = ind_detail.accepted[a_idx]
                        a_name = bytes(a.cargo_name).split(b"\0", 1)[0].decode("utf-8")
                        if a.cargo_type >= 64 or not a_name:
                            raise RuntimeError(f"Invalid accepted cargo row on industry {ind_row.id}: {a_name!r}")
                        acc_mask |= 1 << a.cargo_type
                    if rate_sum != ind_row.metric_a or waiting_sum != ind_row.metric_b:
                        raise RuntimeError("Industry per-cargo sums disagree with NativeEntityRecord rate/waiting totals")
                    if prod_mask != ind_row.cargo_rating_mask or acc_mask != ind_row.cargo_acceptance_mask:
                        raise RuntimeError("Industry per-cargo masks disagree with NativeEntityRecord masks")
                if args.mode == "singleplayer" and any(
                    history_evidence[scale]["valid"] == 0 or history_evidence[scale]["nonzero"] == 0
                    for scale in ("month", "quarter", "year")
                ):
                    raise RuntimeError(f"Native cargo-history fixture produced no populated monthly/quarterly/yearly sample: {history_evidence}")
                print(
                    "PASS: native cargo histories have " + ", ".join(
                        f"{scale} valid={history_evidence[scale]['valid']} nonzero={history_evidence[scale]['nonzero']}"
                        for scale in ("month", "quarter", "year")
                    ) + "; latest quarter/year values match OpenTTD's aligned lower-scale averages"
                )
                invalid_ind = request_industry_detail(65000)
                if invalid_ind.valid != 0 or invalid_ind.produced_count != 0:
                    raise RuntimeError("QueryIndustryDetail returned valid=1 for nonexistent industry 65000")

                if args.mode == "dedicated":
                    if (town_detail.flags & (1 << 4)) != 0 or any((town_detail.actions[i].flags & 0x02) != 0 for i in range(8)):
                        raise RuntimeError("Dedicated mode reported local company rating or available Local Authority actions")
                    for arg in (5 | (1 << 16), 5, 4 | (1 << 16), 4):
                        res, err, _, _ = request_command(116, arg, sample_town.id, 0)
                        if res != 0 or err != NETWORK_COMMAND_NOT_SUPPORTED:
                            raise RuntimeError(f"Dedicated mode accepted DoTownAction arg={arg:#x}: {res}/{err:#x}")
                    rename_result, rename_error, _, _ = request_command(
                        132, 0, sample_town.id, 0, filename="Rejected Dedicated Rename")
                    if rename_result != 0 or rename_error != NETWORK_COMMAND_NOT_SUPPORTED:
                        raise RuntimeError(f"Dedicated mode accepted RenameTown: {rename_result}/{rename_error:#x}")
                    for kind, arg in ((133, 0), (134, 0)):
                        res, err, _, _ = request_command(kind, arg, sample_town.id, 0)
                        if res != 0 or err != NETWORK_COMMAND_NOT_SUPPORTED:
                            raise RuntimeError(f"Dedicated mode accepted town editor request {kind}: {res}/{err:#x}")
                    print(f"PASS: dedicated mode published populated town ({detail_town_name}) and industry details read-only and rejected DoTownAction/RenameTown with NETWORK_COMMAND_NOT_SUPPORTED")
                    return

                if not state.company_valid:
                    raise RuntimeError("Singleplayer town/industry management check expected a valid local company")

                # A local company can build a bay stop beside a house without
                # clearing a town-owned road. Prefer the edge of a large town so
                # the snapshot includes houses both inside and outside its catchment.
                catchment_town = max(town_rows, key=lambda row: row.metric_b)
                catchment_detail = request_town_detail(catchment_town.id)
                if catchment_detail.valid != 1 or catchment_detail.num_houses < 2:
                    raise RuntimeError("Native catchment fixture needs a generated town with at least two houses")
                town_x, town_y = catchment_detail.tile_x, catchment_detail.tile_y
                catchment_x = max(0, min(town_x - 64, state.map_width - min(128, state.map_width)))
                catchment_y = max(0, min(town_y - 64, state.map_height - min(128, state.map_height)))
                request_snapshot(catchment_x, catchment_y)
                catchment_tiles = state.tiles[:state.tile_count]
                town_houses = {(tile.x, tile.y) for tile in catchment_tiles
                               if tile.tile_type == 3 and tile.parent_id == catchment_town.id}
                stop_sites = sorted(
                    ((tile.x, tile.y) for tile in catchment_tiles if tile.tile_type == 0
                     and any((tile.x + dx, tile.y + dy) in town_houses
                             for dx, dy in ((1, 0), (0, 1), (-1, 0), (0, -1)))),
                    key=lambda site: abs(site[0] - town_x) + abs(site[1] - town_y), reverse=True,
                )
                station_tile = None
                for x, y in stop_sites:
                    for direction in range(4):
                        arg = (direction << 1) | (1 << 16)
                        quoted, quote_error, _, _ = request_command(30, arg, x, y)
                        if quoted == 1 and quote_error in (0, 65535):
                            built, build_error, _, _ = request_command(30, direction << 1, x, y)
                            if built == 1 and build_error in (0, 65535):
                                station_tile = (x, y)
                                break
                    if station_tile is not None:
                        break
                if station_tile is None:
                    raise RuntimeError(f"Could not build a bus stop on {len(stop_sites)} clear tiles next to houses in town {catchment_town.id}")
                request_snapshot(catchment_x, catchment_y, town_catchment_town_id=catchment_town.id)
                catchment_tiles = state.tiles[:state.tile_count]
                catchment_counts = validate_native_town_catchment(catchment_tiles, catchment_town.id, state.local_company)
                if catchment_counts[1] <= 0 or catchment_counts[2] <= 0 or not any(
                    (tile.x, tile.y) == station_tile and tile.town_catchment == TOWN_CATCHMENT_OWNED_STATION
                    for tile in catchment_tiles
                ):
                    raise RuntimeError(
                        "Native catchment fixture must include served and unserved houses and the new owned bus stop; "
                        f"town={catchment_town.id}, counts={catchment_counts}, station={station_tile}"
                    )
                request_snapshot(catchment_x, catchment_y)
                if any(tile.town_catchment != TOWN_CATCHMENT_NONE for tile in state.tiles[:state.tile_count]):
                    raise RuntimeError("Native catchment highlight persisted after requesting a plain region snapshot")
                print(f"PASS: owned native bus stop at {station_tile} classified houses "
                      f"total/served/unserved={catchment_counts[:3]} and "
                      f"owned station tiles={catchment_counts[3]}; plain snapshot cleared highlights")

                original_town_name = bytes(town_detail.name).split(b"\0", 1)[0].decode("utf-8")
                normal_rename_result, normal_rename_error, _, _ = request_command(
                    132, 0, sample_town.id, 0, filename="Rejected Normal-Game Rename")
                if normal_rename_result != 0 or normal_rename_error != INVALID_REQUEST:
                    raise RuntimeError(f"Normal game accepted Scenario Editor RenameTown: {normal_rename_result}/{normal_rename_error:#x}")
                if bytes(request_town_detail(sample_town.id).name).split(b"\0", 1)[0].decode("utf-8") != original_town_name:
                    raise RuntimeError("Rejected normal-game RenameTown changed authoritative town name")
                for kind, arg in ((133, 0), (134, 0)):
                    res, err, _, _ = request_command(kind, arg, sample_town.id, 0)
                    if res != 0 or err != INVALID_REQUEST:
                        raise RuntimeError(f"Normal game accepted Scenario Editor town request {kind}: {res}/{err:#x}")
                if request_town_detail(sample_town.id).valid != 1:
                    raise RuntimeError("Rejected normal-game town deletion invalidated its native town")

                request_snapshot(0, 0)
                pre_cash = state.company_money
                pre_loan = state.company_loan
                target_town = sample_town
                target_detail = town_detail
                pre_fund_months = target_detail.fund_buildings_months
                pre_statue_flag = bool(target_detail.flags & (1 << 5))
                save_res, save_err, _, _ = request_command(17, 1, 0, 0, filename="ttd3d_town_authority_restore")
                if save_res != 1:
                    raise RuntimeError(f"Could not save pre-mutation state before Local Authority check: {save_res}/{save_err:#x}")

                def restore_town_authority_state() -> None:
                    gen_before_restore = state.map_generation
                    restore_name, restore_directory = select_fios_file(0, "ttd3d_town_authority_restore.sav")
                    load_res, load_err, _, _ = request_command(18, 0, 0, 0, filename=restore_name, directory=restore_directory)
                    if load_res != 1:
                        raise RuntimeError(f"Could not restore pre-mutation save after Local Authority check: {load_res}/{load_err:#x}")
                    restore_deadline = time.monotonic() + 15
                    while state.map_generation == gen_before_restore and time.monotonic() < restore_deadline:
                        time.sleep(0.05)
                    if state.map_generation == gen_before_restore:
                        raise TimeoutError("LoadNamed did not replace map while restoring Local Authority test state")
                    request_snapshot(0, 0)

                # 1) AdvertiseSmall is affordable with starting cash: verify quote (no mutation) + exec.
                if (target_detail.actions[0].flags & 0x02) == 0:
                    raise RuntimeError(f"Expected AdvertiseSmall to be available with starting cash {pre_cash} (cost={target_detail.actions[0].cost})")
                adv_quote_res, adv_quote_err, adv_quote_cost, _ = request_command(116, 0 | (1 << 16), target_town.id, 0)
                if adv_quote_res != 1 or adv_quote_cost != target_detail.actions[0].cost or adv_quote_cost <= 0:
                    raise RuntimeError(f"AdvertiseSmall QueryCost quote failed: {adv_quote_res}/{adv_quote_err:#x}/cost={adv_quote_cost}")
                request_snapshot(0, 0)
                if state.company_money != pre_cash:
                    raise RuntimeError("AdvertiseSmall QueryCost quote mutated company cash")
                adv_res, adv_err, adv_cost, _ = request_command(116, 0, target_town.id, 0)
                if adv_res != 1 or adv_cost != adv_quote_cost:
                    raise RuntimeError(f"AdvertiseSmall execution failed: {adv_res}/{adv_err:#x}/cost={adv_cost}")
                request_snapshot(0, 0)
                if state.company_money != pre_cash - adv_cost:
                    raise RuntimeError(f"AdvertiseSmall did not debit expected cash: {pre_cash} -> {state.company_money} (cost {adv_cost})")

                # 2) Unaffordable FundBuildings must be marked unavailable and rejected before borrowing.
                if target_detail.actions[5].cost > state.company_money:
                    unavail_detail = request_town_detail(target_town.id)
                    if (unavail_detail.actions[5].flags & 0x02) != 0:
                        raise RuntimeError("QueryTownDetail marked unaffordable FundBuildings as available")
                    unavail_res, _, _, _ = request_command(116, 5 | (1 << 16), target_town.id, 0)
                    if unavail_res != 0:
                        raise RuntimeError("DoTownAction allowed unaffordable FundBuildings quote")

                # 3) Borrow max loan via OpenTTD to fund FundBuildings, verify quote/no-mutation + exec convergence.
                loan_res, loan_err, _, _ = request_command(20, 1, 0, 0)  # IncreaseLoan(Max)
                if loan_res != 1:
                    raise RuntimeError(f"IncreaseLoan(Max) failed before FundBuildings check: {loan_res}/{loan_err:#x}")
                request_snapshot(0, 0)
                funded_cash_before = state.company_money
                funded_pre_detail = request_town_detail(target_town.id)
                if (funded_pre_detail.actions[5].flags & 0x02) == 0:
                    raise RuntimeError(f"FundBuildings remained unavailable after IncreaseLoan(Max): cash={funded_cash_before}, cost={funded_pre_detail.actions[5].cost}")
                fund_quote_res, fund_quote_err, fund_quote_cost, _ = request_command(116, 5 | (1 << 16), target_town.id, 0)
                if fund_quote_res != 1 or fund_quote_cost != funded_pre_detail.actions[5].cost or fund_quote_cost <= 0:
                    raise RuntimeError(f"FundBuildings QueryCost quote failed: {fund_quote_res}/{fund_quote_err:#x}/cost={fund_quote_cost}")
                request_snapshot(0, 0)
                after_quote_detail = request_town_detail(target_town.id)
                if state.company_money != funded_cash_before or after_quote_detail.fund_buildings_months != pre_fund_months:
                    raise RuntimeError("FundBuildings QueryCost quote mutated cash or town state")
                fund_res, fund_err, fund_cost, _ = request_command(116, 5, target_town.id, 0)
                if fund_res != 1 or fund_cost != fund_quote_cost:
                    raise RuntimeError(f"FundBuildings execution failed: {fund_res}/{fund_err:#x}/cost={fund_cost} (expected {fund_quote_cost})")
                request_snapshot(0, 0)
                after_fund_detail = request_town_detail(target_town.id)
                if state.company_money != funded_cash_before - fund_cost:
                    raise RuntimeError(f"FundBuildings did not debit expected cash: {funded_cash_before} -> {state.company_money} (cost {fund_cost})")
                if after_fund_detail.fund_buildings_months != 3 or (after_fund_detail.flags & 0x05) != 0x05:
                    raise RuntimeError(f"FundBuildings did not update town growth/funded state: months={after_fund_detail.fund_buildings_months}, flags={after_fund_detail.flags:#x}")

                # 4) Restore, borrow max loan, and verify BuildStatue + statue flag + duplicate rejection.
                restore_town_authority_state()
                loan_res, loan_err, _, _ = request_command(20, 1, 0, 0)  # IncreaseLoan(Max)
                if loan_res != 1:
                    raise RuntimeError(f"IncreaseLoan(Max) failed before BuildStatue check: {loan_res}/{loan_err:#x}")
                request_snapshot(0, 0)
                statue_town = None
                statue_pre_detail = None
                for candidate in town_rows:
                    cand_detail = request_town_detail(candidate.id)
                    if cand_detail.valid != 1 or (cand_detail.actions[4].flags & 0x02) == 0:
                        continue
                    q_statue, _, q_statue_cost, _ = request_command(116, 4 | (1 << 16), candidate.id, 0)
                    if q_statue == 1 and q_statue_cost == cand_detail.actions[4].cost:
                        statue_town = candidate
                        statue_pre_detail = cand_detail
                        break
                if statue_town is None or statue_pre_detail is None:
                    raise RuntimeError("No town on the generated map accepted a BuildStatue QueryCost quote after IncreaseLoan(Max)")
                cash_before_statue = state.company_money
                statue_res, statue_err, statue_cost, _ = request_command(116, 4, statue_town.id, 0)
                if statue_res != 1 or statue_cost != statue_pre_detail.actions[4].cost:
                    raise RuntimeError(f"BuildStatue execution failed: {statue_res}/{statue_err:#x}/cost={statue_cost}")
                request_snapshot(0, 0)
                after_statue_detail = request_town_detail(statue_town.id)
                if state.company_money != cash_before_statue - statue_cost:
                    raise RuntimeError("BuildStatue did not debit expected cash")
                if (after_statue_detail.flags & (1 << 5)) == 0 or (after_statue_detail.actions[4].flags & 0x02) != 0:
                    raise RuntimeError("BuildStatue did not update statue flag or mark BuildStatue unavailable")
                dup_statue_res, _, _, _ = request_command(116, 4 | (1 << 16), statue_town.id, 0)
                if dup_statue_res != 0:
                    raise RuntimeError("OpenTTD allowed a duplicate BuildStatue quote after statue construction")

                # 5) Final restore via LoadNamed and verify exact pre-mutation state.
                restore_town_authority_state()
                restored_detail = request_town_detail(target_town.id)
                restored_statue_detail = request_town_detail(statue_town.id)
                if (state.company_money != pre_cash or state.company_loan != pre_loan or
                        restored_detail.fund_buildings_months != pre_fund_months or
                        bool(restored_detail.flags & (1 << 5)) != pre_statue_flag or
                        bool(restored_statue_detail.flags & (1 << 5))):
                    raise RuntimeError(
                        f"Local Authority state restoration mismatch: cash={state.company_money}/{pre_cash}, "
                        f"loan={state.company_loan}/{pre_loan}, "
                        f"fund_months={restored_detail.fund_buildings_months}/{pre_fund_months}, "
                        f"statue={bool(restored_statue_detail.flags & (1 << 5))}"
                    )
                restore_save_path = temp_path / "save" / "ttd3d_town_authority_restore.sav"
                if restore_save_path.exists():
                    restore_save_path.unlink()
                target_town_name = bytes(target_detail.name).split(b"\0", 1)[0].decode("utf-8")
                print(
                    f"PASS: populated town ({target_town_name}) and industry details verified; Local Authority "
                    f"AdvertiseSmall (cost={adv_cost}), FundBuildings (cost={fund_cost}) & BuildStatue (cost={statue_cost}) "
                    f"quote/exec/rejection round-tripped and restored exact state"
                )

            if not args.bridge_chooser_only and not args.intro_startup and not args.file_catalogs_only and not args.canal_only and not args.lock_only and (not args.new_game_only or args.town_industry_only):
                if args.skip_town_industry_management:
                    print("SKIP: town/industry management fixture omitted by --skip-town-industry-management")
                else:
                    verify_town_and_industry_management()
            if args.town_industry_only:
                if args.mode == "singleplayer":
                    verify_native_authority_overview()
                return 0

            @contextmanager
            def native_pause_scope():
                """Freeze simulation ticks for a quote comparison, then restore the prior Normal pause state."""
                request_snapshot()
                was_paused = bool(state.native_paused)
                try:
                    if not was_paused:
                        pause_result, pause_error, _, _ = request_command(12, 1, 0, 0)
                        if pause_result != 1:
                            raise RuntimeError(
                                f"Could not pause native simulation for quote check: {pause_result}/{pause_error:#x}"
                            )
                        request_snapshot()
                        if state.native_paused != 1:
                            raise RuntimeError("OpenTTD did not confirm the native pause before quote comparison")
                    yield
                finally:
                    # Force the original state even if acquiring the pause timed
                    # out or the quote/assertion failed partway through.
                    restore_argument = 1 if was_paused else 0
                    restore_result, restore_error, _, _ = request_command(12, restore_argument, 0, 0)
                    if restore_result != 1:
                        raise RuntimeError(
                            "Could not restore native pause state after quote check: "
                            f"{restore_result}/{restore_error:#x}, expected paused={int(was_paused)}"
                        )
                    request_snapshot()
                    if bool(state.native_paused) != was_paused:
                        raise RuntimeError(
                            "OpenTTD did not restore the caller's pause state after quote check: "
                            f"expected={int(was_paused)}, observed={state.native_paused}"
                        )

            if args.bridge_chooser_only:
                def query_bridges(start: tuple[int, int], end: tuple[int, int], transport: int,
                                  fence: int) -> tuple[int, int, list[BridgeCandidateRecord]]:
                    result, error, _, _ = request_command(142, transport, *start, *end, expected_status=26,
                                                            expected_map_generation=fence)
                    if state.bridge_candidate_count > 13 or bool(result) != bool(state.bridge_candidate_count):
                        raise RuntimeError("Native bridge candidates diverged from the bounded response/result")
                    return result, error, [
                        BridgeCandidateRecord.from_buffer_copy(row)
                        for row in state.bridge_candidates[:state.bridge_candidate_count]
                    ]

                request_snapshot()
                bridge_generation = int(state.map_generation)
                if args.mode == "dedicated":
                    result, error, choices = query_bridges((16, 16), (20, 16), 0, bridge_generation)
                    build_result, build_error, _, _ = request_command(58, 0, 16, 16, 20, 16)
                    if (result, error, choices, build_result, build_error) != (
                        0, NETWORK_COMMAND_NOT_SUPPORTED, [], 0, NETWORK_COMMAND_NOT_SUPPORTED
                    ):
                        raise RuntimeError("Dedicated authority permitted the local bridge chooser or build")
                    print("PASS: dedicated rejects local bridge candidates and selected mutation without returning stale rows")
                    return 0

                if args.bridge_road_autoconnect_only:
                    with native_pause_scope():
                        # A flat isolated span with perpendicular roads outside each head would
                        # need a single inward approach bit at either end.
                        request_snapshot()
                        ground = {(row.x, row.y): row.corner_north_height for row in state.tiles[:state.tile_count]
                                  if row.tile_type == 0 and row.slope == 0 and row.owner == 16}
                        if not any(row.type == 1 and (row.flags & 0x06) == 0x06
                                   for row in state.road_types[:state.road_type_count]):
                            raise RuntimeError("The metadata-only fixture did not introduce stock tram track")
                        used = set()
                        for road_type, approaches in ((0, ((0, 1), (0,))), (1, ((0,), (0, 1)))):
                            for x, y in sorted(ground):
                                if x < 4 or y < 4:
                                    continue
                                start, end = (x, y), (x + 5, y)
                                outside = ((x - 1, y), (x + 6, y))
                                need = {(i, y) for i in range(x - 1, x + 7)}
                                need.update((i, j) for i, _ in outside for j in (y - 1, y + 1))
                                if need & used or any(ground.get(point) != ground[start] for point in need):
                                    continue
                                used.update(need)
                                break
                            else:
                                raise RuntimeError("No isolated flat span with road approaches was found")

                            for (i, j), types in zip(outside, approaches):
                                for existing_type in types:
                                    result, error, _, _ = request_command(
                                        4, (existing_type << 8) | 1, i, j - 1, i, j + 1
                                    )
                                    if result != 1:
                                        raise RuntimeError(f"Could not prepare approach {(i, j)}: {existing_type}/{error}")

                            request_snapshot()
                            before = {(row.x, row.y): TileRecord.from_buffer_copy(row)
                                      for row in state.tiles[:state.tile_count] if (row.x, row.y) in outside}
                            if any(before[point].road_bits != 0x05 or before[point].road_type != 0 or
                                   (before[point].signal_reserved & 0x0F) != (0x05 if 1 in types else 0)
                                   for point, types in zip(outside, approaches)):
                                raise RuntimeError("Approaches must start with perpendicular road and only the specified tram")

                            # A one-tile X road quote adds the inward NE bit on the right
                            # approach. Flat left-side SW has the same one-piece cost.
                            quote_result, quote_error, piece_cost, _ = request_command(
                                4, (road_type << 8) | (1 << 16), *outside[1]
                            )
                            if quote_result != 1 or piece_cost <= 0:
                                raise RuntimeError(f"Could not quote the inward approach piece: {quote_result}/{quote_error}")
                            _, _, choices = query_bridges(start, end, (road_type << 8) | 1, bridge_generation)
                            if not choices:
                                raise RuntimeError("Stock chooser returned no bridge for the road approach fixture")
                            selected = choices[0]
                            cash_before = int(state.company_money)
                            date_before = (state.calendar_year, state.calendar_month, state.calendar_day)
                            argument = (road_type << 8) | (selected.bridge_type << 1) | 1
                            result, error, cost, _ = request_command(58, argument, *start, *end)
                            if (result, error, cost) != (1, 0xFFFF, selected.cost):
                                raise RuntimeError(f"Approach posts changed bridge completion: {result}/{error}/{cost}")
                            request_snapshot()
                            after = {(row.x, row.y): row for row in state.tiles[:state.tile_count]
                                     if (row.x, row.y) in (*outside, start, end)}
                            for point, types, inward in zip(outside, approaches, (0x02, 0x08)):
                                expected = 0x05 | (inward if road_type in types else 0)
                                expected_tram = (0x05 | (inward if road_type == 1 else 0)) if 1 in types else 0
                                if (after[point].road_type, after[point].road_bits,
                                        after[point].signal_reserved & 0x0F) != (0, expected, expected_tram):
                                    raise RuntimeError(
                                        f"Bridge approach {point} applied the wrong subtype/direction for {road_type}: "
                                        f"combined={after[point].road_bits:#x} tram={after[point].signal_reserved & 0x0F:#x}"
                                    )
                            if any(after[point].tile_type != 9 for point in (start, end)):
                                raise RuntimeError("Road approach posts did not preserve the bridge endpoints")
                            expected_total = selected.cost + sum(road_type in types for types in approaches) * piece_cost
                            actual_total = cash_before - state.company_money
                            if (not state.native_paused or actual_total != expected_total or
                                (state.calendar_year, state.calendar_month, state.calendar_day) != date_before):
                                raise RuntimeError(f"Bridge + approach cash debit {actual_total}, expected {expected_total}")
                            print(f"PASS: native bridge road type {road_type} preserves the other subtype; "
                                  f"bridge={selected.cost}, approach piece={piece_cost}, total={actual_total}")

                        # Raising an outside tile's south corner leaves the bridge head flat.
                        # Its existing road points SE, but the inward NE bit needs an invalid
                        # junction on this slope. Use the same road command for the refusal probe.
                        for x, y in sorted(ground):
                            if x < 4 or y < 4:
                                continue
                            start, end, blocked = (x, y), (x + 5, y), (x + 6, y)
                            need = {(i, j) for i in range(x, x + 9) for j in range(y - 1, y + 4)}
                            if need & used or any(ground.get(point) != ground[start] for point in need):
                                continue
                            break
                        else:
                            raise RuntimeError("No isolated span for a sloped road approach was found")
                        if request_command(19, 0x102, *blocked)[0] != 1:
                            raise RuntimeError("Could not raise the outside road's south corner")
                        if request_command(4, 1, *blocked, blocked[0], blocked[1] + 1)[0] != 1:
                            raise RuntimeError("Could not lay the outside road away from the span")
                        request_snapshot()
                        before = next(TileRecord.from_buffer_copy(row) for row in state.tiles[:state.tile_count]
                                      if (row.x, row.y) == blocked)
                        if before.slope != 0x02 or before.road_type != 0 or before.road_bits != 0x04:
                            raise RuntimeError(f"Outside slope fixture has slope={before.slope}, road={before.road_bits:#x}")
                        result, error, _, _ = request_command(4, 1 << 16, *blocked)
                        if result or error in (0, 0xFFFF):
                            raise RuntimeError("Native road command did not reject the inward bit on the slope")
                        _, _, choices = query_bridges(start, end, 1, bridge_generation)
                        if not choices:
                            raise RuntimeError("Outside slope blocked the bridge chooser itself")
                        selected = choices[0]
                        cash_before = int(state.company_money)
                        result, error, cost, _ = request_command(58, (selected.bridge_type << 1) | 1, *start, *end)
                        if (result, error, cost) != (1, 0xFFFF, selected.cost):
                            raise RuntimeError(f"Rejected approach changed bridge completion: {result}/{error}/{cost}")
                        request_snapshot()
                        after = {(row.x, row.y): row for row in state.tiles[:state.tile_count]
                                 if (row.x, row.y) in (blocked, start, end)}
                        if (tile_record_fields_differ(before, after[blocked]) or
                            any(after[point].tile_type != 9 for point in (start, end)) or
                            cash_before - state.company_money != selected.cost):
                            raise RuntimeError("Rejected slope approach changed its tile, bridge heads, or charged cash")
                        print("PASS: native slope refusal leaves the approach unchanged and charges only the completed bridge")
                    return 0

                specs = {}
                for bridge_type in range(13):
                    result, year, speed, _ = request_command(59, bridge_type, 0, 0)
                    if result != 1:
                        raise RuntimeError(f"Native bridge spec {bridge_type} is absent")
                    specs[bridge_type] = (year, speed, state.request_width & 0xFFFF, state.request_width >> 16,
                                          bytes(state.command_error_text))

                with native_pause_scope():
                    request_snapshot()
                    before_cash = int(state.company_money)
                    before_date = (state.calendar_year, state.calendar_month, state.calendar_day)
                    clear = {(row.x, row.y): TileRecord.from_buffer_copy(row) for row in state.tiles[:state.tile_count]
                             if row.tile_type == 0 and row.slope == 0 and (row.reserved & 7) in (0, 1)}
                    for start in sorted(clear, key=lambda point: (point[1], point[0])):
                        end = (start[0] + 5, start[1])
                        footprint = [(x, start[1]) for x in range(start[0], end[0] + 1)]
                        if start[0] < 4 or start[1] < 4 or not all(point in clear for point in footprint):
                            continue
                        _, _, rail_choices = query_bridges(start, end, 0, bridge_generation)
                        if rail_choices:
                            break
                    else:
                        raise RuntimeError("No clear native six-tile rail bridge span was found")
                    _, road_error, road_choices = query_bridges(start, end, 1, bridge_generation)
                    expected_types = [index for index, (year, _, minimum, maximum, _) in specs.items()
                                      if year <= before_date[0] and minimum <= 4 <= maximum]
                    if [row.bridge_type for row in rail_choices] != expected_types or [
                        row.bridge_type for row in road_choices
                    ] != expected_types:
                        raise RuntimeError(f"Bridge chooser changed native year/length ordering: {expected_types}, road error={road_error}")
                    if not any(year > before_date[0] for year, *_ in specs.values()) or not any(
                        maximum < 4 and year <= before_date[0] for year, _, _, maximum, _ in specs.values()
                    ):
                        raise RuntimeError("Bridge fixture did not exercise both year and length filters")

                    for transport, choices in ((0, rail_choices), (1, road_choices)):
                        for row in choices:
                            _, speed, _, _, name = specs[row.bridge_type]
                            if (row.cost <= 0 or row.speed != speed or bytes(row.name) != name or
                                name.decode("utf-8") not in row.display_text.decode("utf-8") or row.flags != 1):
                                raise RuntimeError("Native bridge chooser lost the selected material, cost or speed")
                            result, error, cost, _ = request_command(
                                58, (row.bridge_type << 1) | transport | (1 << 16), *start, *end
                            )
                            if (result, error, cost) != (1, 0xFFFF, row.cost):
                                raise RuntimeError(f"Selected bridge quote differs from chooser: {row.bridge_type}/{result}/{error}/{cost}")

                    result, error, choices = query_bridges(start, (end[0], end[1] + 1), 0, bridge_generation)
                    if result or error in (0, 0xFFFF) or choices or not bytes(state.command_error_text):
                        raise RuntimeError("Invalid diagonal bridge did not return a localized native error with zero candidates")
                    diagonal_error = error
                    result, error, choices = query_bridges((16, 16), (82, 16), 0, bridge_generation)
                    if result or error in (0, 0xFFFF, diagonal_error) or choices or not bytes(state.command_error_text):
                        raise RuntimeError("A span longer than the stock 64-middle-tile limit did not return a native error")
                    for argument, fence, expected_error in ((0xFF00, bridge_generation, INVALID_REQUEST),
                                                             (0, 0, BRIDGE_MAP_CHANGED)):
                        result, error, choices = query_bridges(start, end, argument, fence)
                        if (result, error, choices) != (0, expected_error, []):
                            raise RuntimeError("Invalid infrastructure type or unfenced bridge query leaked candidates")

                    request_snapshot()
                    after = {(row.x, row.y): row for row in state.tiles[:state.tile_count]}
                    if (not state.native_paused or state.company_money != before_cash or
                        (state.calendar_year, state.calendar_month, state.calendar_day) != before_date or
                        any(point not in after or tile_record_fields_differ(clear[point], after[point]) for point in footprint)):
                        raise RuntimeError("Native bridge candidate/quote requests mutated their paused footprint, cash or clock")
                print(f"PASS: bridge chooser rows {expected_types} match stock length/year for rail and road, with exact non-mutating selected quotes")

                selected = max(rail_choices, key=lambda row: row.speed)
                cost_arg = selected.bridge_type << 1
                if request_command(21, 1, 0, 0)[0] != 1:
                    raise RuntimeError("Could not repay the fixture's current loan before the affordability check")
                request_snapshot()
                cash_before = int(state.company_money)
                if cash_before >= selected.cost:
                    raise RuntimeError(f"Fixture company can still afford the selected bridge: cash={cash_before} cost={selected.cost}")
                if query_bridges(start, end, 0, bridge_generation)[0] != 1:
                    raise RuntimeError("Native chooser filtered by cash, unlike the classic choice window")
                result, error, _, _ = request_command(58, cost_arg, *start, *end)
                if result or error in (0, 0xFFFF) or not bytes(state.command_error_text):
                    raise RuntimeError("Selected unaffordable bridge build did not return a native error")
                request_snapshot()
                if state.company_money != cash_before or any(row.tile_type == 9 and (row.x, row.y) in (start, end)
                                                             for row in state.tiles[:state.tile_count]):
                    raise RuntimeError("Rejected bridge purchase changed cash or built one of the bridge heads")
                if request_command(20, 1, 0, 0)[0] != 1:
                    raise RuntimeError("Could not fund the selected bridge after the affordability refusal")

                impossible = next(index for index in specs if index not in expected_types)
                if request_command(58, impossible << 1, *start, *end)[0] != 0:
                    raise RuntimeError("Selected build accepted a bridge excluded by native year/length")
                for transport, choices in ((0, rail_choices), (1, road_choices)):
                    selected = max(choices, key=lambda row: row.speed)
                    # Demolishing the rail bridge can change the road bridge's clearing cost.
                    # Reopen the chooser on the actual footprint immediately before purchasing.
                    result, error, current_choices = query_bridges(start, end, transport, bridge_generation)
                    current = next((row for row in current_choices if row.bridge_type == selected.bridge_type), None)
                    if result != 1 or current is None:
                        raise RuntimeError(
                            f"Native bridge selection disappeared before build: transport={transport}, "
                            f"type={selected.bridge_type}, result={result}, error={error}"
                        )
                    argument = (selected.bridge_type << 1) | transport
                    result, error, actual_cost, _ = request_command(58, argument, *start, *end)
                    if (result, error, actual_cost) != (1, 0xFFFF, current.cost):
                        raise RuntimeError(
                            f"Native selected bridge build did not match chosen price: transport={transport}, "
                            f"type={selected.bridge_type}, initial={selected.cost}, current={current.cost}, "
                            f"actual={actual_cost}, result={result}, error={error}"
                        )
                    print(f"PASS: native bridge transport={transport} type={selected.bridge_type} "
                          f"initial={selected.cost} current={current.cost} built={actual_cost}")
                    request_snapshot()
                    heads = {(row.x, row.y): row for row in state.tiles[:state.tile_count]
                             if (row.x, row.y) in (start, end)}
                    if len(heads) != 2 or any(
                        heads[point].tile_type != 9 or heads[point].parent_id != selected.bridge_type or
                        ((heads[point].reserved >> 2) & 3) != transport or
                        heads[point].entity_id != other[1] * state.map_width + other[0]
                        for point, other in ((start, end), (end, start))
                    ):
                        raise RuntimeError("Native selected bridge type/transport was not built at both endpoints")
                    result, _, replacement_choices = query_bridges(start, end, transport, bridge_generation)
                    if result != 1 or selected.bridge_type not in {row.bridge_type for row in replacement_choices}:
                        raise RuntimeError("Classic chooser omitted the existing type before selected replacement validation")
                    result, error, _, _ = request_command(58, argument, *start, *end)
                    if result or error in (0, 0xFFFF):
                        raise RuntimeError("Native selected build did not reject same-type replacement")
                    if request_command(55, 0, *start, *start)[0] != 1:
                        raise RuntimeError("Could not clear the native bridge before the next transport fixture")
                print("PASS: chooser preserves unaffordable rows; selected type, price and reciprocal heads revalidate on actual build")

                editor_result, editor_error, _, _ = request_command(
                    61, 0, 8, 8, command_width=3,
                    command_new_game_options={"landscape": 0, "land_generator": 0, "starting_year": 1961}
                )
                if editor_result != 1:
                    raise RuntimeError(f"Could not start the flat Scenario Editor bridge fixture: {editor_result}/{editor_error}")
                editor_deadline = time.monotonic() + 30
                while time.monotonic() < editor_deadline:
                    try:
                        request_snapshot()
                    except TimeoutError:
                        continue
                    if state.map_generation != bridge_generation and state.native_game_mode == 2:
                        break
                    time.sleep(0.05)
                else:
                    raise RuntimeError("Scenario Editor did not publish a replacement world for bridge map fencing")
                editor_generation = int(state.map_generation)
                editor_start, editor_end = (16, 16), (21, 16)
                result, error, choices = query_bridges(editor_start, editor_end, 1, bridge_generation)
                stale_result, stale_error, _, _ = request_command(58, 1, *editor_start, *editor_end,
                                                                    expected_map_generation=bridge_generation)
                if (result, error, choices, stale_result, stale_error) != (0, BRIDGE_MAP_CHANGED, [], 0, BRIDGE_MAP_CHANGED):
                    raise RuntimeError("Bridge chooser or selected build crossed native world generations")
                result, error, editor_choices = query_bridges(editor_start, editor_end, 1, editor_generation)
                if result != 1 or any(row.flags != 0 for row in editor_choices):
                    raise RuntimeError(f"Scenario Editor did not expose cost-hidden native road bridge choices: {result}/{error}")
                print("PASS: native bridge queries and actions fence replaced maps; Scenario Editor rows hide cost")
                return 0

            def verify_native_quote(kind: int, argument: int, x: int, y: int,
                                    footprint: list[tuple[int, int]], label: str,
                                    allow_rejected: bool = False) -> int | None:
                with native_pause_scope():
                    request_snapshot(x, y)
                    footprint_points = set(footprint)
                    # SharedState tile rows are ctypes views into the mapping;
                    # snapshot requests overwrite them in place. Freeze just the
                    # queried footprint before asking for the post-quote snapshot.
                    before_tiles = {
                        (item.x, item.y): TileRecord.from_buffer_copy(
                            ctypes.string_at(ctypes.addressof(item), ctypes.sizeof(TileRecord))
                        )
                        for item in state.tiles[:state.tile_count]
                        if (item.x, item.y) in footprint_points
                    }
                    before_cash = state.company_money
                    before_date = (state.calendar_year, state.calendar_month, state.calendar_day)
                    result, error, cost, _ = request_command(kind, argument | (1 << 16), x, y)
                    request_snapshot(x, y)
                    after_tiles = {
                        (item.x, item.y): item for item in state.tiles[:state.tile_count]
                        if (item.x, item.y) in footprint_points
                    }
                    # Town catchment is a read-only snapshot overlay and can refresh
                    # between quotes; it is not part of the native map footprint.
                    changed = [point for point in footprint if point not in before_tiles or point not in after_tiles or
                               tile_record_fields_differ(before_tiles[point], after_tiles[point])]
                    after_date = (state.calendar_year, state.calendar_month, state.calendar_day)
                    if state.native_paused != 1:
                        raise RuntimeError(f"{label} QueryCost did not remain inside the confirmed native pause")
                    if state.company_money != before_cash or changed or after_date != before_date:
                        raise RuntimeError(
                            f"{label} QueryCost changed map/cash/clock: tiles={changed[:4]}, "
                            f"cash={before_cash}->{state.company_money}, date={before_date}->{after_date}"
                        )
                    if result != 1 or cost <= 0 or error not in (0, 65535):
                        if allow_rejected:
                            return None
                        raise RuntimeError(f"OpenTTD rejected {label} QueryCost quote: {result}/{error}/{cost}")
                    print(f"PASS: native {label} QueryCost quote={cost} preserved map, cash, and calendar")
                    return cost

            def native_terrain_signature() -> tuple[tuple[int, ...], ...]:
                return tuple(
                    (
                        tile.slope,
                        tile.corner_north_height, tile.corner_east_height,
                        tile.corner_south_height, tile.corner_west_height,
                    )
                    for tile in state.tiles[:state.tile_count]
                )


            def verify_configured_scenario_generation() -> int:
                previous_editor_generation = state.map_generation
                for invalid_options, label in (
                    ({"land_generator": 2, "tgen_smoothness": 1, "variety": 2}, "land generator"),
                    ({"land_generator": 1, "tgen_smoothness": 4, "variety": 2}, "smoothness"),
                    ({"land_generator": 1, "tgen_smoothness": 1, "variety": 6}, "variety"),
                ):
                    invalid_result, invalid_error, _, _ = request_command(
                        61, 1, 7, 6, command_width=0,
                        command_new_game_options={"landscape": 1, "starting_year": 1961, **invalid_options})
                    if (invalid_result != 0 or invalid_error != INVALID_REQUEST or
                            state.map_generation != previous_editor_generation):
                        raise RuntimeError(
                            f"Scenario Editor accepted invalid random-land {label} or changed the active world: "
                            f"result={invalid_result}/{invalid_error:#x}, "
                            f"generation={previous_editor_generation}->{state.map_generation}"
                        )
                print("PASS: Scenario Editor rejects out-of-range random-land smoothness and variety without changing the world")
                negative_flat_height_result, negative_flat_height_error, _, _ = request_command(
                    61, 0, 7, 6, command_width=0xFFFFFFFF,
                    command_new_game_options={"landscape": 1, "starting_year": 1961})
                if (negative_flat_height_result != 0 or negative_flat_height_error != INVALID_REQUEST or
                        state.map_generation != previous_editor_generation):
                    raise RuntimeError(
                        "Scenario Editor accepted a negative flat-world height encoding or changed the active world: "
                        f"result={negative_flat_height_result}/{negative_flat_height_error:#x}, "
                        f"generation={previous_editor_generation}->{state.map_generation}"
                    )
                print("PASS: Scenario Editor rejected negative flat height (-1 on the uint32 wire) without changing the world")
                editor_result, editor_error, _, _ = request_command(
                    61, 0, 7, 6, command_width=3,
                    command_new_game_options={"landscape": 1, "land_generator": 0,
                        "tgen_smoothness": 1, "variety": 2, "starting_year": 1961})
                if editor_result != 1 or editor_error not in (0, 0xFFFF):
                    raise RuntimeError(f"Native Scenario Editor transition failed: {editor_result}/{editor_error:#x}")
                editor_deadline = time.monotonic() + 60
                expected_editor_dimensions = (128, 64)
                while (state.map_generation == previous_editor_generation or state.tile_count == 0 or
                       (state.map_width, state.map_height) != expected_editor_dimensions) and time.monotonic() < editor_deadline:
                    time.sleep(0.2)
                    try:
                        request_snapshot(0, 0, max_region_side=64)
                    except TimeoutError:
                        # Map-generation requests can temporarily be unavailable
                        # while OpenTTD replaces the old world and publishes the
                        # new map dimensions/tiles.
                        continue
                if (state.map_generation == previous_editor_generation or state.tile_count == 0 or
                        (state.map_width, state.map_height) != expected_editor_dimensions or state.company_valid):
                    raise TimeoutError(
                        "OpenTTD did not enter a native editor world after StartScenarioEditor: "
                        f"generation={previous_editor_generation}->{state.map_generation}, tiles={state.tile_count}, "
                        f"company_valid={state.company_valid}, status={state.status}"
                    )
                if (state.map_width, state.map_height, state.native_landscape, state.calendar_year) != (128, 64, 1, 1961):
                    raise RuntimeError(
                        "Configured flat Scenario Editor world did not preserve map size, climate, and date: "
                        f"map={state.map_width}x{state.map_height}, climate={state.native_landscape}, year={state.calendar_year}"
                    )
                request_snapshot(1, 1)
                flat_tile = next((tile for tile in state.tiles[:state.tile_count] if (tile.x, tile.y) == (1, 1)), None)
                if flat_tile is None or any(height != 3 for height in (
                        flat_tile.corner_north_height, flat_tile.corner_east_height,
                        flat_tile.corner_south_height, flat_tile.corner_west_height)):
                    raise RuntimeError(f"Configured flat Scenario Editor height was not applied: {flat_tile}")
                print("PASS: Scenario Editor generated a 128x64 arctic flat world at year 1961 and native height 3")
                random_generation = state.map_generation
                random_result, random_error, _, _ = request_command(
                    61, 1, 6, 7, command_width=0,
                    command_new_game_options={"landscape": 2, "land_generator": 1,
                        "tgen_smoothness": 3, "variety": 5, "starting_year": 1972})
                if random_result != 1 or random_error not in (0, 0xFFFF):
                    raise RuntimeError(f"Configured random Scenario Editor generation was rejected: {random_result}/{random_error:#x}")
                random_deadline = time.monotonic() + 60
                expected_random_dimensions = (64, 128)
                while (state.map_generation == random_generation or state.tile_count == 0 or
                       (state.map_width, state.map_height) != expected_random_dimensions) and time.monotonic() < random_deadline:
                    time.sleep(0.2)
                    try:
                        request_snapshot(0, 0, max_region_side=64)
                    except TimeoutError:
                        # Retry transient invalid/map-unavailable responses until
                        # the new world's authoritative snapshot is published.
                        continue
                if (state.map_generation == random_generation or state.tile_count == 0 or
                        (state.map_width, state.map_height, state.native_landscape, state.calendar_year) != (64, 128, 2, 1972)):
                    raise TimeoutError(
                        "Configured random Scenario Editor world did not preserve its options: "
                        f"generation={random_generation}->{state.map_generation}, map={state.map_width}x{state.map_height}, "
                        f"climate={state.native_landscape}, year={state.calendar_year}"
                    )
                if (state.native_land_generator, state.native_tgen_smoothness, state.native_terrain_variety) != (1, 3, 5):
                    raise RuntimeError(
                        "Random Scenario Editor generation did not apply its selected TerraGenesis settings: "
                        f"generator={state.native_land_generator}, smoothness={state.native_tgen_smoothness}, "
                        f"variety={state.native_terrain_variety}"
                    )
                request_snapshot(0, 0)
                random_signature = native_terrain_signature()
                if not any(max(corners[1:]) > 0 for corners in random_signature):
                    raise RuntimeError("Random Scenario Editor generation produced only zero-height flat terrain")
                print("PASS: Scenario Editor generated 64x128 random tropical terrain at year 1972")
                return state.map_generation

            active_newgrfs = request_newgrf_catalog(0)
            installed_newgrfs = request_newgrf_catalog(1)
            if any(not (record.flags & 1) for record in active_newgrfs):
                raise RuntimeError("Active NewGRF catalog contains a row not marked active")
            print(f"PASS: NewGRF catalogs paged successfully: active={len(active_newgrfs)}, installed={len(installed_newgrfs)}")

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
                selected_name, selected_directory = select_fios_file(1, scenario_name or scenario_fixture_name)
                result, error, _, _ = request_command(
                    18, request_argument, 0, 0, filename=selected_name, directory=selected_directory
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
                request_file_page(1)
                missing_scenario, missing_error, _, _ = request_command(18, 1, 0, 0, filename="ttd3d_missing_fixture.scn", directory=last_file_page_directory)
                if missing_scenario != 0 or missing_error != 0xFFFFFFFD:
                    raise RuntimeError(f"Native scenario loader accepted a missing scenario: {missing_scenario}/{missing_error}")
                nested_entries = request_browse_directory(2, nested_heightmap_entry)
                nested_heightmap_file = next((name for name, modified_time in nested_entries
                    if file_entry_matches(name, fixture_name) and modified_time != -(1 << 63)), None)
                if nested_heightmap_file is None:
                    raise RuntimeError(f"Browsing the native heightmap directory did not reveal {fixture_name}: {nested_entries}")
                if not any(name.endswith("\\" + empty_scenario_fixture_name) for name in scenarios):
                    raise RuntimeError(f"Native scenario catalog omitted valid empty fixture {empty_scenario_fixture_name}: {scenarios}")
                scenario_file_path = next(name for name in scenarios if name.endswith("\\" + empty_scenario_fixture_name))
                request_file_page(1)
                scenario_directory = last_file_page_directory
                check_generation = state.map_generation
                check_signature = native_terrain_signature()
                valid_load_check = request_file_load_check(1, scenario_file_path, scenario_directory)
                if (not valid_load_check["valid"] or not valid_load_check["allowed"] or
                        valid_load_check["name"] != scenario_file_path or
                        valid_load_check["directory"] != scenario_directory):
                    raise RuntimeError(f"OpenTTD did not approve the exact valid scenario path {scenario_file_path!r} in {scenario_directory!r}: {valid_load_check}")
                stale_load_check = request_file_load_check(1, scenario_file_path, scenario_directory + "\\stale")
                if stale_load_check["allowed"] or "folder changed" not in str(stale_load_check["error"]).lower():
                    raise RuntimeError(f"OpenTTD accepted a stale/mismatched scenario directory: {stale_load_check}")
                corrupt_scenario_path = next(name for name in scenarios if name.endswith("\\" + corrupt_scenario_fixture_name))
                corrupt_load_check = request_file_load_check(1, corrupt_scenario_path, scenario_directory)
                if corrupt_load_check["valid"] or corrupt_load_check["allowed"] or not corrupt_load_check["error"]:
                    raise RuntimeError(f"OpenTTD did not block/report a corrupt scenario preflight: {corrupt_load_check}")
                corrupt_load_result, corrupt_load_error, _, _ = request_command(
                    18, 1, 0, 0, filename=corrupt_scenario_path, directory=scenario_directory)
                if corrupt_load_result != 0 or corrupt_load_error != 0xFFFFFFFD:
                    raise RuntimeError(f"Native LoadNamed bypassed corrupt-file preflight: {corrupt_load_result}/{corrupt_load_error:#x}")
                stale_load_result, stale_load_error, _, _ = request_command(
                    18, 1, 0, 0, filename=scenario_file_path, directory=scenario_directory + "\\stale")
                if stale_load_result != 0 or stale_load_error != 0xFFFFFFFD:
                    raise RuntimeError(f"Native LoadNamed accepted a mismatched checked directory: {stale_load_result}/{stale_load_error:#x}")

                legacy_cases = (
                    (0, legacy_tto_save_name, "TTO save"),
                    (0, legacy_ttd_save_name, "TTD save"),
                    (0, legacy_ttdp_save_name, "TTDPatch save"),
                    (1, legacy_tto_scenario_name, "TTO scenario"),
                    (1, legacy_ttdp_scenario_name, "TTDPatch scenario"),
                )
                for legacy_type, legacy_fixture_name, legacy_label in legacy_cases:
                    legacy_names = request_savegame_list(legacy_type)
                    legacy_name = next((name for name in legacy_names
                        if Path(name.replace("\\", "/")).name == legacy_fixture_name), None)
                    if legacy_name is None:
                        raise RuntimeError(f"OpenTTD did not catalog the source-derived {legacy_label} fixture {legacy_fixture_name}: {legacy_names}")
                    request_file_page(legacy_type)
                    legacy_directory = last_file_page_directory
                    legacy_check = request_file_load_check(legacy_type, legacy_name, legacy_directory)
                    if (legacy_check["valid"] or legacy_check["checkable"] or not legacy_check["allowed"] or
                            legacy_check["name"] != legacy_name or legacy_check["directory"] != legacy_directory or
                            "legacy" not in str(legacy_check["error"]).lower()):
                        raise RuntimeError(f"OpenTTD did not preserve the native legacy path for {legacy_label}: {legacy_check}")
                print("PASS: source-derived TTO, TTD, and TTDPatch save/scenario headers are exact-path approved for OpenTTD's legacy loader without modern LoadCheck")
                request_file_page(1)
                scenario_directory = last_file_page_directory
                if state.map_generation != check_generation or native_terrain_signature() != check_signature:
                    raise RuntimeError("Native save/scenario preflight changed the current OpenTTD world")
                print("PASS: exact-path native scenario preflight allowed a valid file, rejected stale-directory and corrupt files, and left the world unchanged")
                preview_map_generation = state.map_generation
                preview_map_signature = native_terrain_signature()
                scenario_preview = request_scenario_preview(scenario_file_path)
                if (not scenario_preview["valid"] or not scenario_preview["checkable"] or
                        not 1 <= scenario_preview["width"] <= 4096 or not 1 <= scenario_preview["height"] <= 4096 or
                        scenario_preview["landscape"] > 3 or not scenario_preview["starting_year"]):
                    raise RuntimeError(f"OpenTTD returned incomplete scenario preview data: {scenario_preview}")
                if state.map_generation != preview_map_generation or native_terrain_signature() != preview_map_signature:
                    raise RuntimeError("Scenario metadata preview changed the active native world")
                rejected_preview = request_scenario_preview(str(temp_path / "scenario" / "ttd3d_missing_preview.scn"))
                if rejected_preview["valid"] or not rejected_preview["error"]:
                    raise RuntimeError(f"OpenTTD did not report a useful error for a missing scenario preview: {rejected_preview}")
                if state.map_generation != preview_map_generation or native_terrain_signature() != preview_map_signature:
                    raise RuntimeError("Rejected scenario preview changed the active native world")
                print(f"PASS: native scenario preview reports {scenario_preview['width']}x{scenario_preview['height']} landscape={scenario_preview['landscape']} year={scenario_preview['starting_year']} GRFs={scenario_preview['grf_count']}, with no world mutation")
                # Heightmap import settings use the classic GenerateLandscape bounds:
                # map size bits 6..12, peak height 1..native limit, and the two native rotations.
                request_file_page(2)
                heightmap_entries = request_file_entries_all(2)
                nested_heightmap_file = next((name for name, modified_time in heightmap_entries
                    if file_entry_matches(name, fixture_name) and modified_time != -(1 << 63)), None)
                if nested_heightmap_file is None:
                    heightmap_directory_entry = next((name for name, modified_time in heightmap_entries
                        if file_entry_matches(name, nested_heightmap_dir.name) and modified_time == -(1 << 63)), None)
                    if heightmap_directory_entry is None:
                        heightmap_entries = request_browse_directory_all(2, "..")
                        heightmap_directory_entry = next((name for name, modified_time in heightmap_entries
                            if file_entry_matches(name, nested_heightmap_dir.name) and modified_time == -(1 << 63)), None)
                    if heightmap_directory_entry is not None:
                        nested_entries = request_browse_directory(2, heightmap_directory_entry)
                        nested_heightmap_file = next((name for name, modified_time in nested_entries
                            if file_entry_matches(name, fixture_name) and modified_time != -(1 << 63)), None)
                if nested_heightmap_file is None:
                    raise RuntimeError(f"Native heightmap catalog lost the selected fixture before option validation; path={last_file_page_directory!r}, entries={heightmap_entries!r}")
                heightmap_selected_directory = last_file_page_directory
                for invalid_options in ((5, 7, 30, 0), (6, 13, 30, 0), (6, 7, 0, 0), (6, 7, 30, 2)):
                    bad_result, _, _, _ = request_command(
                        18, 2, invalid_options[0], invalid_options[1], filename=nested_heightmap_file,
                        command_width=invalid_options[2], command_height=invalid_options[3],
                        directory=heightmap_selected_directory)
                    if bad_result != 0:
                        raise RuntimeError(f"OpenTTD accepted out-of-range heightmap options {invalid_options}")
                stale_heightmap_result, _, _, _ = request_command(
                    18, 2, 6, 7, filename=nested_heightmap_file, command_width=30, command_height=0,
                    directory=heightmap_selected_directory + "\\stale")
                missing_heightmap_result, _, _, _ = request_command(
                    18, 2, 6, 7, filename="ttd3d_missing_heightmap.bmp", command_width=30, command_height=0,
                    directory=heightmap_selected_directory)
                if stale_heightmap_result != 0 or missing_heightmap_result != 0:
                    raise RuntimeError("Native heightmap loading accepted a stale directory or unlisted filename")
                print("PASS: native heightmap load rejects map-size, peak-height, and rotation values outside supported bounds")
                for size_x, size_y, peak_height, rotation in ((6, 7, 1, 0), (7, 6, 30, 1)):
                    request_file_page(2)
                    heightmap_entries = request_file_entries_all(2)
                    nested_heightmap_file = next((name for name, modified_time in heightmap_entries
                        if file_entry_matches(name, fixture_name) and modified_time != -(1 << 63)), None)
                    if nested_heightmap_file is None:
                        heightmap_directory_entry = next((name for name, modified_time in heightmap_entries
                            if file_entry_matches(name, nested_heightmap_dir.name) and modified_time == -(1 << 63)), None)
                        if heightmap_directory_entry is None:
                            heightmap_entries = request_browse_directory_all(2, "..")
                            heightmap_directory_entry = next((name for name, modified_time in heightmap_entries
                                if file_entry_matches(name, nested_heightmap_dir.name) and modified_time == -(1 << 63)), None)
                        if heightmap_directory_entry is not None:
                            nested_entries = request_browse_directory(2, heightmap_directory_entry)
                            nested_heightmap_file = next((name for name, modified_time in nested_entries
                                if file_entry_matches(name, fixture_name) and modified_time != -(1 << 63)), None)
                    if nested_heightmap_file is None:
                        raise RuntimeError(f"Native heightmap catalog lost the selected fixture during option conformance; path={last_file_page_directory!r}, entries={heightmap_entries!r}")
                    previous_generation = state.map_generation
                    heightmap_result, heightmap_error, _, _ = request_command(
                        18, 2, size_x, size_y, filename=nested_heightmap_file,
                        command_width=peak_height, command_height=rotation, directory=last_file_page_directory)
                    if heightmap_result != 1:
                        raise RuntimeError(f"OpenTTD did not accept heightmap options {(size_x, size_y, peak_height, rotation)}: {heightmap_error}")
                    expected_map_size = (1 << size_x, 1 << size_y)
                    generation_deadline = time.monotonic() + 60
                    while (state.map_generation == previous_generation or state.tile_count == 0 or
                           (state.map_width, state.map_height) != expected_map_size) and time.monotonic() < generation_deadline:
                        time.sleep(0.2)
                        try:
                            request_snapshot(0, 0)
                        except TimeoutError:
                            continue
                    if state.map_generation == previous_generation or state.tile_count == 0:
                        raise TimeoutError("OpenTTD did not publish a generated map after loading the selected heightmap")
                    if (state.map_width, state.map_height) != expected_map_size:
                        raise RuntimeError(
                            f"Native heightmap generation settled at {(state.map_width, state.map_height)} "
                            f"instead of requested {expected_map_size} for option bits {(size_x, size_y)} "
                            f"(generation={state.map_generation}, tiles={state.tile_count})")
                    if rotation == 1 and peak_height == 30:
                        heightmap_signature = native_terrain_signature()
                        heights = {max(tile.corner_north_height, tile.corner_east_height, tile.corner_south_height, tile.corner_west_height)
                                   for tile in state.tiles[:state.tile_count]}
                        if len(heights) < 2:
                            raise RuntimeError("Native heightmap generation did not produce varied terrain heights")
                print("PASS: native heightmap dispatch generated requested 64x128 and 128x64 worlds with both OpenTTD rotations and distinct peak settings")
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
                if (state.map_width, state.map_height) != (scenario_preview["width"], scenario_preview["height"]):
                    raise RuntimeError(f"Scenario preview dimensions {scenario_preview['width']}x{scenario_preview['height']} did not match loaded native world {state.map_width}x{state.map_height}")
                if empty_signature == heightmap_signature:
                    raise RuntimeError("Edit Scenario left the generated heightmap unchanged")
                if args.scenario_editor_only:
                    if (state.native_game_mode & 0xFF) != 2:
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
                    town_total, editor_towns = request_entity_directory(kind=3, limit=64)
                    editor_town = next((row for row in editor_towns if row.kind == 3), None)
                    if town_total == 0 or editor_town is None:
                        raise RuntimeError("Scenario Editor town creation did not appear in the native town directory")
                    editor_town_id = editor_town.id
                    generated_town_detail = request_town_detail(editor_town_id)
                    generated_town_name = bytes(generated_town_detail.name).split(b"\0", 1)[0].decode("utf-8")
                    rename_probe = "TTD3D Rename Conformance"
                    rename_result, rename_error, _, _ = request_command(
                        132, 0, editor_town_id, 0, filename=rename_probe)
                    if rename_result != 1:
                        raise RuntimeError(f"Scenario Editor RenameTown command failed: {rename_result}/{rename_error:#x}")
                    renamed_detail = request_town_detail(editor_town_id)
                    actual_renamed_name = bytes(renamed_detail.name).split(b"\0", 1)[0].decode("utf-8")
                    if renamed_detail.valid != 1 or actual_renamed_name != rename_probe:
                        raise RuntimeError(f"Native TownDetail did not read back renamed town: {actual_renamed_name!r}")
                    multibyte_name = "\U0001F680" * 31
                    if len(multibyte_name.encode("utf-8")) <= 95:
                        raise RuntimeError("Multibyte town-name fixture did not exceed the TownDetailRecord byte capacity")
                    multibyte_result, multibyte_error, _, _ = request_command(
                        132, 0, editor_town_id, 0, filename=multibyte_name)
                    if multibyte_result != 1:
                        raise RuntimeError(f"Scenario Editor rejected valid 31-character multibyte town name: {multibyte_result}/{multibyte_error:#x}")
                    multibyte_detail = request_town_detail(editor_town_id)
                    multibyte_readback = bytes(multibyte_detail.name).split(b"\0", 1)[0]
                    if multibyte_detail.valid != 1 or multibyte_detail.town_id != editor_town_id or not multibyte_readback:
                        raise RuntimeError("Native TownDetail did not return a valid record after multibyte RenameTown")
                    print("PASS: Scenario Editor accepted a valid 31-character multibyte town name and returned an authoritative byte-bounded detail record")
                    reset_result, reset_error, _, _ = request_command(132, 0, editor_town_id, 0, filename="")
                    if reset_result != 1:
                        raise RuntimeError(f"Scenario Editor RenameTown blank reset failed: {reset_result}/{reset_error:#x}")
                    reset_detail = request_town_detail(editor_town_id)
                    reset_name = bytes(reset_detail.name).split(b"\0", 1)[0].decode("utf-8")
                    if reset_detail.valid != 1 or not reset_name or reset_name == rename_probe:
                        raise RuntimeError(f"Native TownDetail did not restore a generated name: {reset_name!r}")
                    print(f"PASS: Scenario Editor RenameTown changed {generated_town_name!r} to {actual_renamed_name!r}, then blank reset restored native generated name {reset_name!r}")
                    disposable_town_result, disposable_town_error, _, _ = request_command(62, 0, 32, 32)
                    if disposable_town_result != 1:
                        raise RuntimeError(f"Could not create a disposable town for native deletion: {disposable_town_error:#x}")
                    _, towns_after_disposable = request_entity_directory(kind=3, limit=64)
                    disposable_town = next((row for row in towns_after_disposable
                                            if row.kind == 3 and row.id != editor_town_id), None)
                    if disposable_town is None:
                        raise RuntimeError("Scenario Editor disposable town did not appear for deletion")
                    disposable_town_id = disposable_town.id
                    before_expand = request_town_detail(disposable_town_id)
                    expand_result, expand_error, _, _ = request_command(133, 0, disposable_town_id, 0)
                    if expand_result != 1:
                        raise RuntimeError(f"Scenario Editor ExpandTown failed: {expand_result}/{expand_error:#x}")
                    after_expand = request_town_detail(disposable_town_id)
                    if after_expand.valid != 1 or after_expand.num_houses <= before_expand.num_houses or after_expand.population <= before_expand.population:
                        raise RuntimeError("Scenario Editor ExpandTown did not increase authoritative native town houses and population")
                    delete_result, delete_error, _, _ = request_command(134, 0, disposable_town_id, 0)
                    if delete_result != 1:
                        raise RuntimeError(f"Scenario Editor DeleteTown failed for disposable town: {delete_result}/{delete_error:#x}")
                    if request_town_detail(disposable_town_id).valid != 0:
                        raise RuntimeError("Scenario Editor DeleteTown left the deleted town valid in native detail lookup")
                    if request_town_detail(editor_town_id).valid != 1:
                        raise RuntimeError("Town retained for industry placement was unexpectedly deleted")
                    print("PASS: Scenario Editor ExpandTown used OpenTTD's grow_amount=0 default; DeleteTown removed only the disposable town and preserved the industry fixture town")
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
                    # A one-record page forces multi-page traversal even with the vanilla catalog.
                    object_page_limit = 1
                    registered_objects, available_object_count, object_specs, object_specs_truncated = request_object_spec_page(0, object_page_limit)
                    page_offset = len(object_specs)
                    while object_specs_truncated:
                        next_registered, next_available, page, object_specs_truncated = request_object_spec_page(page_offset, object_page_limit)
                        if next_registered != registered_objects or next_available != available_object_count or not page:
                            raise RuntimeError("Scenario Editor object catalog changed or returned an empty page during paging")
                        object_specs.extend(page)
                        page_offset += len(page)
                    if len(object_specs) != available_object_count:
                        raise RuntimeError(
                            f"Scenario Editor native object catalog paging stopped at {len(object_specs)} "
                            f"of {available_object_count} enabled object types")
                    if len({record.type for record in object_specs}) != len(object_specs):
                        raise RuntimeError(
                            "Scenario Editor native object catalog paging returned duplicate types: "
                            f"{[record.type for record in object_specs]}")
                    end_registered, end_available, end_page, end_truncated = request_object_spec_page(
                        available_object_count, object_page_limit)
                    if (end_registered != registered_objects or end_available != available_object_count or
                            end_page or end_truncated):
                        raise RuntimeError("Scenario Editor object catalog end offset returned unexpected records")
                    named_objects = [item for item in object_specs if item.views > 0 and
                                     bytes(item.name).split(b"\0", 1)[0]]
                    if not named_objects:
                        raise RuntimeError("Scenario Editor has no named native map objects")
                    single_view = next((item for item in named_objects if item.views == 1), None)
                    if single_view is not None:
                        invalid_site = next((tile for tile in state.tiles[:state.tile_count]
                                             if tile.tile_type == 0 and tile.x > 2 and tile.y > 2 and
                                             tile.x < state.map_width - 3 and tile.y < state.map_height - 3), None)
                        if invalid_site is not None:
                            before_money = state.company_money
                            before_signature = native_terrain_signature()
                            bad_view_result, bad_view_error, _, _ = request_command(
                                95, single_view.type | (1 << 16), invalid_site.x, invalid_site.y)
                            if bad_view_result != 0 or bad_view_error != INVALID_REQUEST:
                                raise RuntimeError(
                                    f"OpenTTD accepted an invalid view for object {single_view.type}: "
                                    f"{bad_view_result}/{bad_view_error:#x}")
                            if state.company_money != before_money or native_terrain_signature() != before_signature:
                                raise RuntimeError("Rejected object view changed Scenario Editor map or finances")
                    placed_object = None
                    last_object_error = 0
                    clear_sites = [type(tile).from_buffer_copy(tile) for tile in state.tiles[:state.tile_count]
                                   if tile.tile_type == 0 and tile.x > 2 and tile.y > 2 and
                                   tile.x < state.map_width - 3 and tile.y < state.map_height - 3]
                    for obj in named_objects:
                        for object_site in clear_sites[:64]:
                            result, error, object_cost, _ = request_command(
                                95, obj.type, object_site.x, object_site.y)
                            if result == 1:
                                placed_object = (obj, object_site, object_cost)
                                break
                            last_object_error = error
                        if placed_object:
                            break
                    if placed_object is None:
                        raise RuntimeError(
                            f"OpenTTD rejected native Scenario Editor object placement at sampled sites "
                            f"(last error {last_object_error:#x})")
                    obj, object_site, object_cost = placed_object
                    request_snapshot(object_site.x, object_site.y)
                    if not any(tile.tile_type == 10 and tile.raw_type == obj.type and
                               abs(tile.x - object_site.x) <= 12 and abs(tile.y - object_site.y) <= 12
                               for tile in state.tiles[:state.tile_count]):
                        raise RuntimeError("OpenTTD accepted object placement but native tile snapshot omitted its object type")
                    object_name = bytes(obj.name).split(bytes([0]), 1)[0].decode('utf-8', 'replace')
                    print(f"PASS: Scenario Editor native object catalog has {len(named_objects)} entries "
                          f"({registered_objects} registered, {available_object_count} available across all pages); placed object {obj.type} "
                          f"({object_name}) "
                          f"{obj.width}x{obj.height}, {obj.views} view(s), at {(object_site.x, object_site.y)} for {object_cost}")
                    object_width = obj.width
                    object_height = obj.height
                    object_clear_result, object_clear_error, object_clear_cost, _ = request_command(
                        55, 0, object_site.x, object_site.y,
                        object_site.x + object_width - 1, object_site.y + object_height - 1)
                    if object_clear_result != 1:
                        raise RuntimeError(
                            f"OpenTTD rejected native Scenario Editor object demolition: "
                            f"{object_clear_result}/{object_clear_error:#x}")
                    request_snapshot(object_site.x, object_site.y)
                    object_footprint = {
                        (object_site.x + dx, object_site.y + dy)
                        for dx in range(object_width) for dy in range(object_height)
                    }
                    remaining_object_tiles = [
                        (tile.x, tile.y) for tile in state.tiles[:state.tile_count]
                        if (tile.x, tile.y) in object_footprint and tile.tile_type == 10
                    ]
                    if remaining_object_tiles:
                        raise RuntimeError(
                            f"OpenTTD accepted object demolition but left native object tiles: "
                            f"{remaining_object_tiles}")
                    print(f"PASS: Scenario Editor native object demolition cleared its {object_width}x{object_height} "
                          f"footprint through OpenTTD ClearArea for {object_clear_cost}")
                    heightmap_entries = request_file_entries_all(2)
                    nested_heightmap_entry = next((name for name, modified_time in heightmap_entries
                        if file_entry_matches(name, nested_heightmap_dir.name) and modified_time == -(1 << 63)), None)
                    if nested_heightmap_entry is None:
                        raise RuntimeError(f"OpenTTD heightmap catalog omitted export fixture folder {nested_heightmap_dir.name}")
                    nested_entries = request_browse_directory(2, nested_heightmap_entry)
                    export_directory = last_file_page_directory
                    invalid_directory_result, invalid_directory_error, _, _ = request_command(
                        17, 0x200, 0, 0, filename=heightmap_export_name,
                        directory=export_directory + "\\stale")
                    invalid_name_result, _, _, _ = request_command(
                        17, 0x200, 0, 0, filename="..\\ttd3d_escape", directory=export_directory)
                    if (invalid_directory_result != 0 or invalid_directory_error != INVALID_REQUEST or
                            invalid_name_result != 0):
                        raise RuntimeError(
                            "OpenTTD heightmap export rejected neither the stale directory nor path traversal name: "
                            f"stale={invalid_directory_result}/{invalid_directory_error:#x}, "
                            f"traversal={invalid_name_result}")
                    export_result, export_error, _, _ = request_command(
                        17, 0x200, 0, 0, filename=heightmap_export_name, directory=export_directory)
                    if export_result != 1:
                        raise RuntimeError(f"OpenTTD could not export the native Scenario Editor heightmap: {export_result}/{export_error:#x}")
                    request_snapshot(0, 0)
                    exported_entries = request_savegame_list(2)
                    exported_entry = next((name for name in exported_entries
                        if Path(name.replace("\\", "/")).name.startswith(heightmap_export_name + ".")), None)
                    if exported_entry is None:
                        raise RuntimeError(f"Native heightmap catalog omitted the exported map {heightmap_export_name}: {exported_entries}")
                    heightmap_export_path = nested_heightmap_dir / Path(exported_entry.replace("\\", "/")).name
                    image_bytes = heightmap_export_path.read_bytes()
                    if image_bytes[:2] == b"BM" and len(image_bytes) >= 54:
                        image_width = int.from_bytes(image_bytes[18:22], "little")
                        image_height = int.from_bytes(image_bytes[22:26], "little")
                    elif image_bytes.startswith(b"\x89PNG\r\n\x1a\n") and len(image_bytes) >= 24:
                        image_width = int.from_bytes(image_bytes[16:20], "big")
                        image_height = int.from_bytes(image_bytes[20:24], "big")
                    else:
                        raise RuntimeError(f"OpenTTD heightmap export has an unsupported or truncated image: {heightmap_export_path}")
                    if (image_width, image_height) != (state.map_width, state.map_height):
                        raise RuntimeError(f"Heightmap export dimensions {(image_width, image_height)} do not match OpenTTD map {(state.map_width, state.map_height)}")
                    rejected_overwrite, overwrite_error, _, _ = request_command(
                        17, 0x200, 0, 0, filename=heightmap_export_name, directory=export_directory)
                    if rejected_overwrite != 0 or overwrite_error != 0xFFFFFFFC or heightmap_export_path.read_bytes() != image_bytes:
                        raise RuntimeError("OpenTTD heightmap export did not require overwrite confirmation without changing the existing file")
                    confirmed_export, confirmed_error, _, _ = request_command(
                        17, 0x201, 0, 0, filename=heightmap_export_name, directory=export_directory)
                    if confirmed_export != 1 or heightmap_export_path.read_bytes() != image_bytes:
                        raise RuntimeError(f"Confirmed OpenTTD heightmap overwrite failed: {confirmed_export}/{confirmed_error:#x}")
                    print(f"PASS: OpenTTD exported a {image_width}x{image_height} native heightmap ({heightmap_export_path.suffix}), rejected stale/path-traversal requests, and protected then confirmed overwrite")
                    request_file_page(1)
                    legacy_scenario_path = next((name for name, modified_time in request_file_entries(1)
                        if modified_time != -(1 << 63) and
                        Path(name.replace("\\", "/")).name == legacy_tto_scenario_name), None)
                    if legacy_scenario_path is None:
                        raise RuntimeError(f"OpenTTD legacy TTO scenario fixture disappeared before native-load check: {legacy_tto_scenario_name}")
                    legacy_scenario_directory = last_file_page_directory
                    state.command_error_text = b""
                    legacy_load_result, legacy_load_error, _, _ = request_command(
                        18, 1, 0, 0, filename=legacy_scenario_path, directory=legacy_scenario_directory,
                        timeout_seconds=20.0)
                    legacy_native_error = bytes(state.command_error_text).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                    if legacy_load_result != 0 or legacy_load_error != 0xFFFFFFFD or not legacy_native_error:
                        raise RuntimeError(
                            f"OpenTTD did not route malformed TTO scenario through its native legacy loader: "
                            f"result={legacy_load_result}, error={legacy_load_error:#x}, message={legacy_native_error!r}")
                    print(f"PASS: OpenTTD accepted the exact legacy TTO scenario path, ran its native legacy loader, and reported its malformed payload: {legacy_native_error}")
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
                verify_configured_scenario_generation()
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
                    log_parts = []
                    for log in (stdout, stderr):
                        try:
                            log_parts.append(Path(log.name).read_text(errors="replace")[-1600:])
                        except OSError:
                            continue
                    log_tail = "\n".join(log_part for log_part in log_parts if log_part)
                    raise TimeoutError(
                        "Map-wide vehicle snapshot did not complete as a fleet-only response "
                        f"(response={state.response_sequence}/{sequence}, status={state.status}, "
                        f"tiles={state.tile_count}, process_exit={process.poll()})\n{log_tail}"
                    )
                if state.groups_truncated not in (0, 1):
                    raise RuntimeError("Native group snapshot has invalid truncation state")
                engine_rows = state.engines[:state.engine_count]
                if any(item.vehicle_type not in (0, 1, 2, 3) or not bytes(item.name).split(b"\0", 1)[0] or item.purchase_cost < 0 for item in engine_rows):
                    raise RuntimeError("Native engine catalog contains malformed or unavailable vehicle data")
                if state.autoreplace_rules_truncated not in (0, 1):
                    raise RuntimeError("Native autoreplace rule snapshot has invalid truncation state")
                if any(rule.flags & ~0x01 for rule in state.autoreplace_rules[:state.autoreplace_rule_count]):
                    raise RuntimeError("Native autoreplace rule snapshot contains unsupported flags")

            def wait_for_fleet_state(predicate, description: str, timeout: float = 3.0) -> None:
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    request_fleet_snapshot()
                    if predicate():
                        return
                    time.sleep(0.05)
                raise TimeoutError(f"OpenTTD fleet snapshot did not converge: {description}")

            def wait_for_vehicle_absent(vehicle_id: int) -> None:
                deadline = time.monotonic() + 5
                while time.monotonic() < deadline:
                    request_fleet_snapshot()
                    if (not any(vehicle.id == vehicle_id for vehicle in state.vehicles[:state.vehicle_count]) and
                            not any(detail.id == vehicle_id for detail in state.vehicle_details[:state.vehicle_detail_count])):
                        return
                    time.sleep(0.05)
                raise TimeoutError(f"Vehicle {vehicle_id} remained in OpenTTD fleet snapshots after sale")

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

            if args.mode == "singleplayer":
                verify_native_authority_overview()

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
                if args.intro_startup and (state.native_game_mode & 0xFF) != 1:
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
                    transport_argument = available_alternate_rail.type << 8
                    query_result, _, _, _ = request_command(142, transport_argument, *start, *end,
                                                             expected_status=26, expected_map_generation=state.map_generation)
                    if query_result != 1:
                        continue
                    chosen = BridgeCandidateRecord.from_buffer_copy(state.bridge_candidates[0])
                    bridge_result, bridge_error, bridge_cost, _ = request_command(
                        58, transport_argument | (chosen.bridge_type << 1), *start, *end
                    )
                    if bridge_result == 1:
                        if bridge_cost != chosen.cost:
                            raise RuntimeError("Selected non-base rail bridge build did not match its native chooser price")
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
                new_game_generation = verify_configured_scenario_generation()
                editor_hq_result, editor_hq_error, _, _ = request_command(54, 0, 1, 1)
                editor_borrow_result, editor_borrow_error, _, _ = request_command(20, 0, 0, 0)
                editor_repay_result, editor_repay_error, _, _ = request_command(21, 0, 0, 0)
                editor_town_quote_res, editor_town_quote_err, _, _ = request_command(116, 5 | (1 << 16), 0, 0)
                editor_town_exec_res, editor_town_exec_err, _, _ = request_command(116, 5, 0, 0)
                if (editor_hq_result != 0 or editor_hq_error != INVALID_REQUEST or
                        editor_borrow_result != 0 or editor_borrow_error != INVALID_REQUEST or
                        editor_repay_result != 0 or editor_repay_error != INVALID_REQUEST or
                        editor_town_quote_res != 0 or editor_town_quote_err != INVALID_REQUEST or
                        editor_town_exec_res != 0 or editor_town_exec_err != INVALID_REQUEST):
                    raise RuntimeError(
                        "Scenario Editor no-company state accepted HQ/loan/town-action command: "
                        f"hq={editor_hq_result}/{editor_hq_error:#x}, "
                        f"borrow={editor_borrow_result}/{editor_borrow_error:#x}, "
                        f"repay={editor_repay_result}/{editor_repay_error:#x}, "
                        f"town_quote={editor_town_quote_res}/{editor_town_quote_err:#x}, "
                        f"town_exec={editor_town_exec_res}/{editor_town_exec_err:#x}"
                    )
                print("PASS: no-company Scenario Editor state cleanly rejected BuildCompanyHQ, IncreaseLoan, DecreaseLoan, and DoTownAction with INVALID_REQUEST")
                if args.intro_startup:
                    menu_result, menu_error, _, _ = request_command(63, 0, 0, 0)  # ReturnToMenu
                    if menu_result != 1 or menu_error not in (0, 0xFFFF):
                        raise RuntimeError(f"Native return-to-menu request failed: {menu_result}/{menu_error:#x}")
                    menu_deadline = time.monotonic() + 45
                    while (state.native_game_mode & 0xFF) != 0 and time.monotonic() < menu_deadline:
                        time.sleep(0.2)
                        try:
                            request_snapshot(0, 0)
                        except TimeoutError:
                            continue
                    if (state.native_game_mode & 0xFF) != 0:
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
            if (state.native_game_option_string_count > 16 or
                    state.native_game_option_string_total_count < state.native_game_option_string_count or
                    state.native_game_option_strings_truncated not in (0, 1) or
                    state.native_game_option_strings_truncated != 0 or
                    state.native_game_option_string_count != state.native_game_option_string_total_count):
                raise RuntimeError("OpenTTD native string-setting catalog has an invalid or truncated count")
            string_options = list(state.native_game_option_strings[:state.native_game_option_string_count])
            string_option_names = [bytes(option.name).split(b"\0", 1)[0].decode("utf-8") for option in string_options]
            if string_option_names != ["network.client_name"]:
                raise RuntimeError(f"Native string-setting slice did not expose only the safe client-name descriptor: {string_option_names}")
            client_name_setting = string_options[0]
            client_name_title = bytes(client_name_setting.title).split(b"\0", 1)[0].decode("utf-8")
            client_name_value_bytes = bytes(client_name_setting.value).split(b"\0", 1)[0]
            client_name_default_bytes = bytes(client_name_setting.default_value).split(b"\0", 1)[0]
            if (not client_name_title or client_name_setting.max_length != 25 or
                    client_name_setting.max_length > 128 or len(client_name_value_bytes) >= client_name_setting.max_length or
                    len(client_name_default_bytes) >= client_name_setting.max_length or
                    not client_name_setting.flags & (1 << 8)):
                raise RuntimeError("Native client-name string descriptor metadata violated OpenTTD's byte bound or client scope")
            if args.mode == "singleplayer" and not client_name_setting.flags & 1:
                raise RuntimeError("OpenTTD did not mark its standalone client-name setting as editable")
            print(f"PASS: native string options contain the localized player-name field with {client_name_setting.max_length - 1} UTF-8 content bytes max; credential descriptors are excluded")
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
                                        "gui.", "network.", "sound.", "music.", "news_display.", "company.")
            if len(option_names) != len(set(option_names)) or any(not name.startswith(supported_setting_groups) for name in option_names):
                duplicates = sorted(name for name in set(option_names) if option_names.count(name) > 1)
                outside = sorted(name for name in option_names if not name.startswith(supported_setting_groups))
                raise RuntimeError(f"Native Game Options catalog contains duplicate names or out-of-scope settings: duplicates={duplicates[:12]}, outside={outside[:12]}")
            if "game_creation.generation_seed" in option_names:
                raise RuntimeError("Unsigned/random native generation seed must use its dedicated seed control")
            option_groups = {name.split(".", 1)[0] for name in option_names}
            if not {"difficulty", "economy", "construction", "vehicle", "station", "gui", "company"}.issubset(option_groups):
                raise RuntimeError(f"Native Settings catalog did not cover expected game/client groups: {sorted(option_groups)}")
            if not any(option.flags & (1 << 8) for option in native_options):
                raise RuntimeError("Native Settings catalog did not mark any ClientSettings entries")
            invalid_options = [option for option in native_options if option.step < 1 or option.minimum > option.maximum or not option.minimum <= option.value <= option.maximum]
            if invalid_options:
                invalid_details = [
                    (bytes(option.name).split(b"\0", 1)[0].decode("utf-8"), option.value, option.minimum,
                     option.maximum, option.default_value, option.step, option.flags)
                    for option in invalid_options[:12]
                ]
                raise RuntimeError(f"Native Game Options catalog contains invalid range/value/step records: {invalid_details}")
            for option in native_options:
                if bool(option.flags & (1 << 10)) != (option.value != option.default_value):
                    raise RuntimeError(f"Changed-against-default filter flag mismatch for {bytes(option.name).split(bytes([0]), 1)[0]!r}")
                if bool(option.flags & (1 << 11)) != (option.value != option.newgame_value):
                    raise RuntimeError(f"Changed-against-new-game filter flag mismatch for {bytes(option.name).split(bytes([0]), 1)[0]!r}")
            invalid_categories = [bytes(option.name).split(b"\0", 1)[0].decode("utf-8")
                for option in native_options if option.category & ~0x7]
            if invalid_categories:
                raise RuntimeError(f"Native Settings catalog contains invalid OpenTTD category masks: {invalid_categories[:12]}")
            category_counts = {mask: sum(bool(option.category & mask) for option in native_options) for mask in (1, 2, 4)}
            if not (category_counts[1] <= category_counts[2] <= category_counts[4]):
                raise RuntimeError(f"Native OpenTTD Basic/Advanced/Expert settings filters are not inclusive: {category_counts}")
            if any(option.step != 1 for option in native_options if option.flags & ((1 << 1) | (1 << 2))):
                raise RuntimeError("Boolean and dropdown Game Options must advance by one native value")
            option_by_name = {name: option for name, option in zip(option_names, native_options)}
            for native_name in ("difficulty.vehicle_breakdowns", "difficulty.disasters", "economy.inflation"):
                option = option_by_name.get(native_name)
                if option is None or option.minimum > option.value or option.value > option.maximum or option.flags & ~0xFFF:
                    raise RuntimeError(f"Native Game Options catalog omitted or malformed {native_name}")
            dropdown_options = [option for option in native_options if option.flags & (1 << 2)]
            dropdown_ranges_over_limit = []
            for option in dropdown_options:
                range_size = option.maximum - option.minimum + 1
                if range_size > 32:
                    dropdown_ranges_over_limit.append((bytes(option.name).split(b"\0", 1)[0].decode("utf-8"), range_size))
                expected_count = range_size if 0 < range_size <= 32 else 0
                name = bytes(option.name).split(b"\0", 1)[0].decode("utf-8")
                if option.choice_count != expected_count:
                    raise RuntimeError(f"Native dropdown choice count mismatch for {name}: {option.choice_count} != {expected_count}")
                labels = [bytes(option.choice_labels[index]).split(b"\0", 1)[0].decode("utf-8")
                          for index in range(option.choice_count)]
                if any(not label for label in labels):
                    raise RuntimeError(f"Native dropdown contains an empty localized choice label: {name}")
            breakdown_dropdown = next((option for option in dropdown_options
                if bytes(option.name).split(b"\0", 1)[0].decode("utf-8") == "difficulty.vehicle_breakdowns"), None)
            if breakdown_dropdown is None or breakdown_dropdown.choice_count != 3:
                raise RuntimeError("Vehicle-breakdown dropdown did not publish all three OpenTTD choices")
            palette_dropdown = next((option for option in dropdown_options
                if bytes(option.name).split(b"\0", 1)[0].decode("utf-8") == "gui.newgrf_default_palette"), None)
            palette_choices = [] if palette_dropdown is None else [ctypes.string_at(ctypes.addressof(palette_dropdown.choice_labels[index]), 128).split(bytes([0]), 1)[0].decode("utf-8")
                for index in range(palette_dropdown.choice_count)]
            if palette_dropdown is not None and palette_choices != ["0", "1"]:
                raise RuntimeError(f"Unlabeled OpenTTD dropdown did not retain its native numeric choice values: {palette_choices}")
            print(f"PASS: OpenTTD Settings catalog contains {len(option_names)} entries, Basic/Advanced/All filters {category_counts[1]}/{category_counts[2]}/{category_counts[4]}, and {len(dropdown_options) - len(dropdown_ranges_over_limit)}/{len(dropdown_options)} dropdowns within the 32-choice native menu bound across groups {sorted(option_groups)}; oversized={dropdown_ranges_over_limit}")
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

            company_setting = option_record_by_name("company.engine_renew")
            if company_setting is None or not company_setting.flags & (1 << 9) or company_setting.flags & (1 << 8):
                raise RuntimeError("OpenTTD did not publish engine renewal as a company-scoped setting")
            if args.mode == "dedicated" and company_setting.flags & 1:
                raise RuntimeError("Dedicated mode exposed company defaults as editable without a local company")

            if args.mode == "singleplayer":
                original_client_name = client_name_value_bytes.decode("utf-8")
                if client_name_setting.flags & 1:
                    overlong_name = "X" * client_name_setting.max_length
                    overlong_result, overlong_error, _, _ = request_command(
                        67, 5, 0, 0, setting_name="network.client_name", setting_string_value=overlong_name)
                    if overlong_result != 0 or overlong_error != INVALID_REQUEST:
                        raise RuntimeError("OpenTTD accepted a client name that does not fit its UTF-8 byte buffer")
                    denied_result, denied_error, _, _ = request_command(
                        67, 5, 0, 0, setting_name="network.server_password", setting_string_value="fixture-only")
                    if denied_result != 0 or denied_error != INVALID_REQUEST:
                        raise RuntimeError("OpenTTD exposed or accepted a secret string descriptor through the public settings adapter")
                    request_snapshot()
                    refreshed_string_options = list(state.native_game_option_strings[:state.native_game_option_string_count])
                    if (not refreshed_string_options or
                            bytes(refreshed_string_options[0].value).split(b"\0", 1)[0].decode("utf-8") != original_client_name):
                        raise RuntimeError("Rejected string-setting requests changed the native player name")

                    selected_client_name = f"TTD3D-{os.getpid()}"
                    if len(selected_client_name.encode("utf-8")) >= client_name_setting.max_length:
                        raise RuntimeError("Generated client-name smoke value exceeds OpenTTD's native byte limit")
                    string_result, string_error, _, _ = request_command(
                        67, 5, 0, 0, setting_name="network.client_name", setting_string_value=selected_client_name)
                    if string_result != 1:
                        raise RuntimeError(f"OpenTTD rejected the valid client-name string setting: {string_error:#x}")
                    string_deadline = time.monotonic() + 5
                    while time.monotonic() < string_deadline:
                        request_snapshot()
                        refreshed_string_options = list(state.native_game_option_strings[:state.native_game_option_string_count])
                        if refreshed_string_options and bytes(refreshed_string_options[0].value).split(b"\0", 1)[0].decode("utf-8") == selected_client_name:
                            break
                        time.sleep(0.05)
                    if not refreshed_string_options or bytes(refreshed_string_options[0].value).split(b"\0", 1)[0].decode("utf-8") != selected_client_name:
                        raise TimeoutError("Native player-name string setting did not converge to the requested value")
                    if not refreshed_string_options[0].flags & (1 << 10):
                        raise RuntimeError("Changed string setting did not enter the native changed-vs-default filter")

                    restore_result, restore_error, _, _ = request_command(
                        67, 5, 0 if original_client_name else 1, 0, setting_name="network.client_name",
                        setting_string_value=original_client_name if original_client_name else None)
                    if restore_result != 1:
                        raise RuntimeError(f"OpenTTD rejected restoration of the player-name string setting: {restore_error:#x}")
                    string_deadline = time.monotonic() + 5
                    while time.monotonic() < string_deadline:
                        request_snapshot()
                        refreshed_string_options = list(state.native_game_option_strings[:state.native_game_option_string_count])
                        if refreshed_string_options and bytes(refreshed_string_options[0].value).split(b"\0", 1)[0].decode("utf-8") == original_client_name:
                            break
                        time.sleep(0.05)
                    if not refreshed_string_options or bytes(refreshed_string_options[0].value).split(b"\0", 1)[0].decode("utf-8") != original_client_name:
                        raise TimeoutError("Native player-name string setting did not restore to its original value")
                    if bool(refreshed_string_options[0].flags & (1 << 10)) != (original_client_name != client_name_default_bytes.decode("utf-8")):
                        raise RuntimeError("Restored string setting has an incorrect changed-vs-default flag")
                    print("PASS: editable native client-name string option changed/restored through OpenTTD; byte bounds and secret-setting rejection hold")

                original_company_setting = company_setting.value
                selected_company_setting = advance_option_value(company_setting)
                if selected_company_setting is None:
                    raise RuntimeError("Company engine renewal setting has no alternate legal value")
                company_result, company_error, _, _ = request_command(67, 4, selected_company_setting, 0,
                    setting_name="company.engine_renew")
                if company_result != 1:
                    raise RuntimeError(f"OpenTTD rejected company engine renewal setting: {company_error:#x}")
                setting_deadline = time.monotonic() + 5
                while time.monotonic() < setting_deadline:
                    request_snapshot()
                    refreshed = option_record_by_name("company.engine_renew")
                    if refreshed is not None and refreshed.value == selected_company_setting:
                        break
                    time.sleep(0.05)
                if refreshed is None or refreshed.value != selected_company_setting:
                    raise TimeoutError("Company setting did not converge to requested value")
                if not refreshed.flags & (1 << 10) or not refreshed.flags & (1 << 11):
                    raise RuntimeError("Changed company setting did not enter OpenTTD's changed filters")
                restore_result, restore_error, _, _ = request_command(67, 4, original_company_setting, 0,
                    setting_name="company.engine_renew")
                if restore_result != 1:
                    raise RuntimeError(f"OpenTTD rejected company setting restoration: {restore_error:#x}")
                setting_deadline = time.monotonic() + 5
                while time.monotonic() < setting_deadline:
                    request_snapshot()
                    refreshed = option_record_by_name("company.engine_renew")
                    if refreshed is not None and refreshed.value == original_company_setting:
                        break
                    time.sleep(0.05)
                if refreshed is None or refreshed.value != original_company_setting:
                    raise TimeoutError("Company setting did not return to its original value")
                if refreshed.flags & ((1 << 10) | (1 << 11)):
                    raise RuntimeError("Restored company setting remained in OpenTTD's changed filters")
                print("PASS: company engine renewal setting changed and restored through OpenTTD's company command")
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
                inflation_option = option_record_by_name("economy.inflation")
                if inflation_option is None or inflation_option.newgame_value != original_inflation:
                    raise RuntimeError("OpenTTD did not publish the native new-game inflation value")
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
                inflation_option = option_record_by_name("economy.inflation")
                if inflation_option is None or not inflation_option.flags & (1 << 11):
                    raise RuntimeError("Changed inflation setting did not enter the changed-against-new-game filter")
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
                inflation_option = option_record_by_name("economy.inflation")
                if inflation_option is None or inflation_option.flags & (1 << 11):
                    raise RuntimeError("Restored inflation setting remained in the changed-against-new-game filter")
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

                # Speed strings are native-formatted; raw speed values remain stable when units change.
                request_fleet_snapshot()
                initial_engines = {e.id: (e.vehicle_type, e.max_speed, bytes(e.display_max_speed_text))
                                   for e in state.engines[:state.engine_count] if e.vehicle_type < 4 and e.max_speed > 0}
                if {row[0] for row in initial_engines.values()} != {0, 1, 2, 3}:
                    raise RuntimeError("Speed fixture requires catalog engines of all four vehicle types")
                for setting_name, affected in (("locale.units_velocity", {0, 1}), ("locale.units_velocity_nautical", {2, 3})):
                    option = option_record_by_name(setting_name)
                    if option is None:
                        raise RuntimeError(f"Missing speed unit setting {setting_name}")
                    original = int(option.value)
                    changed = 0 if original != 0 else 1
                    try:
                        result, error, _, _ = request_command(67, 4, changed, 0, setting_name=setting_name)
                        if result != 1:
                            raise RuntimeError(f"Could not change {setting_name}: {error:#x}")
                        request_fleet_snapshot()
                        current = {e.id: (e.vehicle_type, e.max_speed, bytes(e.display_max_speed_text))
                                   for e in state.engines[:state.engine_count] if e.id in initial_engines}
                        for kind in affected:
                            if not any(current.get(i, (None, None, b""))[2] != text and current[i][1] == speed
                                       for i, (typ, speed, text) in initial_engines.items() if typ == kind and i in current):
                                raise RuntimeError(f"Speed text did not refresh for vehicle type {kind} after {setting_name}")
                    finally:
                        result, error, _, _ = request_command(67, 4, original, 0, setting_name=setting_name)
                        if result != 1:
                            raise RuntimeError(f"Could not restore {setting_name}: {error:#x}")
                        request_fleet_snapshot()
                print("PASS: native vehicle speed units refresh for rail, road, ship and aircraft without changing raw catalog speeds")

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
                object_result, object_error, _, _ = request_command(
                    95, 0, state.map_width - 1, state.map_height - 1
                )
                if object_result != 0 or object_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local Scenario Editor object placement")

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
            if args.mode == "singleplayer":
                request_snapshot(single_rail_tile[0], single_rail_tile[1])
                rail_before_quote = next((tile for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) == single_rail_tile), None)
                if rail_before_quote is None:
                    raise RuntimeError("Native single-rail quote tile was absent from the pre-quote snapshot")
                rail_before_quote_state = (rail_before_quote.tile_type, rail_before_quote.rail_track_bits, state.company_money)
                quote_result, quote_error, quote_cost, _ = request_command(
                    2, 1 << 16, single_rail_tile[0], single_rail_tile[1])  # BuildSingleRail QueryCost-only flag.
                if quote_result != 1 or quote_cost <= 0:
                    raise RuntimeError(f"Native single-rail quote failed: result={quote_result}, error={quote_error:#x}, cost={quote_cost}")
                request_snapshot(single_rail_tile[0], single_rail_tile[1])
                rail_after_quote = next((tile for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) == single_rail_tile), None)
                if rail_after_quote is None or (rail_after_quote.tile_type, rail_after_quote.rail_track_bits, state.company_money) != rail_before_quote_state:
                    raise RuntimeError("Single-rail QueryCost quote changed native tile state or company cash")
                print(f"PASS: OpenTTD single-rail QueryCost quote={quote_cost} returned with no tile or cash mutation")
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
                signal_line_tiles = {
                    (state.tiles[index].x, state.tiles[index].y): state.tiles[index]
                    for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) in rail_pair
                }
                if len(signal_line_tiles) != 2 or any(tile.signal_trackdirs for tile in signal_line_tiles.values()):
                    raise RuntimeError("Signal-line fixture did not start with two unsignalled native rail tiles")
                signal_line_money_before_quote = state.company_money
                signal_line_quote_result, signal_line_quote_error, signal_line_quote_cost, _ = request_command(
                    110, 1 << 16, rail_pair[0][0], rail_pair[0][1], rail_pair[1][0], rail_pair[1][1]
                )  # BuildSignalLong QueryCost with OpenTTD's native spacing settings.
                if signal_line_quote_result != 1 or signal_line_quote_cost <= 0:
                    raise RuntimeError(f"Native drag-signal quote failed: {signal_line_quote_result}/{signal_line_quote_error}, cost={signal_line_quote_cost}")
                request_snapshot()
                if state.company_money != signal_line_money_before_quote or any(
                    tile.signal_trackdirs for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) in rail_pair
                ):
                    raise RuntimeError("Drag-signal QueryCost changed signals or company cash")
                signal_line_result, signal_line_error, signal_line_cost, _ = request_command(
                    110, 0, rail_pair[0][0], rail_pair[0][1], rail_pair[1][0], rail_pair[1][1]
                )  # BuildSignalLong using OpenTTD drag density and spacing settings.
                if signal_line_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native signal-line construction: {signal_line_result}/{signal_line_error}")
                request_snapshot()
                signals_after_line = {
                    (state.tiles[index].x, state.tiles[index].y): state.tiles[index]
                    for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) in rail_pair
                }
                if not any(tile.signal_trackdirs for tile in signals_after_line.values()):
                    raise RuntimeError("Native BuildSignalLong completed without directional signals on the route")
                signal_line_remove_result, signal_line_remove_error, _, _ = request_command(
                    111, 0, rail_pair[0][0], rail_pair[0][1], rail_pair[1][0], rail_pair[1][1]
                )  # RemoveSignalLong over the same native route.
                if signal_line_remove_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native signal-line removal: {signal_line_remove_result}/{signal_line_remove_error}")
                request_snapshot()
                if any(tile.signal_trackdirs for tile in state.tiles[:state.tile_count]
                       if (tile.x, tile.y) in rail_pair):
                    raise RuntimeError("Native RemoveSignalLong left signals on the test route")
                print(f"PASS: native signal drag QueryCost={signal_line_quote_cost} is non-mutating; OpenTTD built and removed signal lines at cost={signal_line_cost}")

                request_snapshot()
                built_waypoint = next((state.tiles[index] for index in range(state.tile_count)
                                       if (state.tiles[index].x, state.tiles[index].y) == single_rail_tile), None)
                if built_waypoint is None or built_waypoint.station_type != 7 or built_waypoint.rail_track_bits != straight_rail.rail_track_bits:
                    raise RuntimeError("Native waypoint command did not publish the expected rail waypoint and preserved track")
                built_parallel_waypoint = next((state.tiles[index] for index in range(state.tile_count)
                    if (state.tiles[index].x, state.tiles[index].y) == parallel_tile), None)
                if built_parallel_waypoint is None or built_parallel_waypoint.station_type != 7 or built_parallel_waypoint.rail_track_bits != straight_rail.rail_track_bits:
                    raise RuntimeError("Native multi-track waypoint did not include its second parallel track")
                waypoint_id = built_waypoint.entity_id
                waypoint_rows = [row for row in state.entities[:state.entity_count]
                                 if row.kind == 4 and row.id == waypoint_id]
                if (built_parallel_waypoint.entity_id != waypoint_id or len(waypoint_rows) != 1 or
                    (waypoint_rows[0].tile_x, waypoint_rows[0].tile_y) not in (single_rail_tile, parallel_tile)):
                    raise RuntimeError("The two native waypoint tracks did not share one authoritative label and anchor")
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
            if args.mode == "singleplayer":
                request_snapshot(road_start[0], road_start[1])
                road_before_quote = {
                    (tile.x, tile.y): (tile.road_bits, tile.road_type)
                    for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) in (road_pair[0], road_pair[1])
                }
                cash_before_quote = state.company_money
                quote_result, quote_error, quote_cost, _ = request_command(
                    4, 1 << 16, road_start[0], road_start[1], road_end[0], road_end[1])  # BuildRoadLong QueryCost-only flag.
                if quote_result != 1 or quote_cost <= 0:
                    raise RuntimeError(f"Native road quote failed: result={quote_result}, error={quote_error:#x}, cost={quote_cost}")
                request_snapshot(road_start[0], road_start[1])
                road_after_quote = {
                    (tile.x, tile.y): (tile.road_bits, tile.road_type)
                    for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) in (road_pair[0], road_pair[1])
                }
                if road_after_quote != road_before_quote or state.company_money != cash_before_quote:
                    raise RuntimeError("Road QueryCost quote changed native tile state or company cash")
                print(f"PASS: OpenTTD road QueryCost quote={quote_cost} returned with no tile or cash mutation")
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
            if args.mode == "singleplayer":
                request_snapshot()
                station_quote_tiles_before = {(item.x, item.y): TileRecord.from_buffer_copy(bytes(item))
                    for item in state.tiles[:state.tile_count]}
                station_quote_cash_before = state.company_money
                station_quote_result, station_quote_error, station_quote_cost, _ = request_command(
                    10, 4 | (1 << 16), station_rectangle[0][0], station_rectangle[0][1],
                    station_rectangle[5][0], station_rectangle[5][1]
                )
                if station_quote_result != 1 or station_quote_cost <= 0 or station_quote_error not in (0, 65535):
                    raise RuntimeError(f"OpenTTD rejected native 2-platform rail station quote: {station_quote_result}/{station_quote_error}/{station_quote_cost}")
                request_snapshot()
                station_quote_tiles_after = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                station_footprint = station_rectangle
                # QueryCost can refresh the read-only town catchment overlay in
                # the snapshot. It does not represent a native tile mutation.
                station_quote_changes = []
                for point in station_footprint:
                    before = station_quote_tiles_before.get(point)
                    after = station_quote_tiles_after.get(point)
                    if before is None or after is None:
                        station_quote_changes.append((point, "missing tile", before is not None, after is not None))
                    else:
                        if tile_record_fields_differ(before, after): station_quote_changes.append((point, "native fields"))
                if state.company_money != station_quote_cash_before or station_quote_changes:
                    raise RuntimeError(f"Rail station QueryCost quote changed its footprint or company cash: cash {station_quote_cash_before}->{state.company_money}; tiles={station_quote_changes[:4]}")
                print(f"PASS: native 2-platform x 3-tile rail station QueryCost quote={station_quote_cost} returned without footprint or cash changes")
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
                station_map_generation = state.map_generation

                # The join picker must expose the exact native nearby/spread candidate set,
                # and its quote/probe path must remain read-only.
                setting_on, setting_error, _, _ = request_command(
                    67, 4, 1, 0, setting_name="station.distant_join_stations")
                if setting_on != 1:
                    raise RuntimeError(f"Could not enable distant station joining in the native fixture: {setting_error}")
                join_probe_argument = 2 | (1 << 17)  # one platform, X axis, Ctrl/adjacent semantics
                rectangle_center = station_rectangle[0]
                nearby_clear_tiles = [tile for tile in state.tiles[:state.tile_count]
                    if tile.tile_type == 0 and tile.slope == 0 and
                    (tile.x, tile.y) not in station_rectangle and
                    max(abs(tile.x - rectangle_center[0]), abs(tile.y - rectangle_center[1])) <= 10]
                nearby_clear_tiles.sort(key=lambda tile: (abs(tile.x - rectangle_center[0]) + abs(tile.y - rectangle_center[1]), tile.y, tile.x))
                join_site = None
                join_candidate_ids = []
                for tile in nearby_clear_tiles:
                    candidate_result, candidate_error, _, _ = request_command(
                        135, join_probe_argument, tile.x, tile.y, tile.x, tile.y, expected_status=23,
                        expected_map_generation=station_map_generation)
                    candidate_rows = [row for row in state.entities[:state.entity_count]
                        if row.kind == 1]
                    candidate_ids = [row.id for row in candidate_rows]
                    if candidate_result == 1 and built_station_id in candidate_ids:
                        join_site = (tile.x, tile.y)
                        join_candidate_ids = candidate_ids
                        break
                if join_site is None:
                    raise RuntimeError("Native rail-station picker did not return the nearby owned station within classic station spread")
                if any(row.owner != state.local_company for row in candidate_rows):
                    raise RuntimeError("Native rail-station picker returned a station not owned by the local company")
                create_new_result, create_new_error, _, _ = request_command(
                    10, join_probe_argument, *join_site, *join_site, station_id=0xFFFFFFFE,
                    expected_map_generation=station_map_generation)
                if create_new_result != 1:
                    raise RuntimeError(f"Native picker Create new station choice failed: {create_new_result}/{create_new_error}")
                request_snapshot()
                create_new_tile = next((item for item in state.tiles[:state.tile_count]
                    if (item.x, item.y) == join_site), None)
                if create_new_tile is None or create_new_tile.tile_type != 5 or create_new_tile.entity_id == built_station_id:
                    raise RuntimeError("Explicit Create new station choice appended to or reused the existing StationID")
                remove_create_new_result, remove_create_new_error, _, _ = request_command(
                    11, 2, *join_site, *join_site)
                if remove_create_new_result != 1:
                    raise RuntimeError(f"Could not clean explicit Create new station fixture: {remove_create_new_error}")
                request_snapshot()
                if next((item for item in state.tiles[:state.tile_count]
                    if (item.x, item.y) == join_site), None).tile_type != 0:
                    raise RuntimeError("Create new station fixture removal did not restore its clear tile")
                station_quote_tiles_before = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                station_quote_cash_before = state.company_money
                join_quote_result, join_quote_error, join_quote_cost, _ = request_command(
                    10, join_probe_argument | (1 << 16), *join_site, *join_site,
                    station_id=built_station_id, expected_map_generation=station_map_generation)
                if join_quote_result != 1 or join_quote_cost <= 0:
                    raise RuntimeError(f"Native explicit station-join quote failed: {join_quote_result}/{join_quote_error}/{join_quote_cost}")
                request_snapshot()
                join_site_after_quote = next((item for item in state.tiles[:state.tile_count]
                    if (item.x, item.y) == join_site), None)
                if state.company_money != station_quote_cash_before or join_site_after_quote is None or join_site_after_quote.tile_type != 0:
                    raise RuntimeError("Explicit station-join QueryCost mutated map tiles or company cash")
                invalid_join_result, _, _, _ = request_command(
                    10, join_probe_argument, *join_site, *join_site, station_id=0xFFFF,
                    expected_map_generation=station_map_generation)
                if invalid_join_result != 0:
                    raise RuntimeError("Native rail-station build accepted an invalid selected StationID")
                request_snapshot()
                unchanged_join_site = next((item for item in state.tiles[:state.tile_count]
                    if (item.x, item.y) == join_site), None)
                if unchanged_join_site is None or unchanged_join_site.tile_type != 0 or state.company_money != station_quote_cash_before:
                    raise RuntimeError("Rejected invalid StationID changed map tiles or company cash")

                for reserved_station_id in (0xFFFC, 0xFFFD, 0xFFFE, 0x10000):
                    reserved_result, reserved_error, _, _ = request_command(
                        10, join_probe_argument, *join_site, *join_site, station_id=reserved_station_id,
                        expected_map_generation=station_map_generation)
                    if reserved_result != 0 or reserved_error != INVALID_REQUEST:
                        raise RuntimeError(
                            f"Native rail-station bridge accepted reserved/invalid StationID "
                            f"{reserved_station_id:#x}: result={reserved_result}, error={reserved_error:#x}"
                        )
                    request_snapshot()
                    unchanged_reserved_site = next((item for item in state.tiles[:state.tile_count]
                        if (item.x, item.y) == join_site), None)
                    if (unchanged_reserved_site is None or unchanged_reserved_site.tile_type != 0 or
                            state.company_money != station_quote_cash_before):
                        raise RuntimeError(
                            f"Rejected reserved/invalid StationID {reserved_station_id:#x} mutated map or cash"
                        )

                distant_tile = next((tile for tile in state.tiles[:state.tile_count]
                    if (tile.x, tile.y) == second_station_pair[0] and tile.tile_type == 0 and tile.slope == 0), None)
                if distant_tile is None:
                    raise RuntimeError("Spread-limit fixture tile was not clear before station joining checks")
                distant_candidates_result, _, _, _ = request_command(
                    135, join_probe_argument, distant_tile.x, distant_tile.y, distant_tile.x, distant_tile.y,
                    expected_status=23, expected_map_generation=station_map_generation)
                distant_candidate_ids = [row.id for row in state.entities[:state.entity_count] if row.kind == 1]
                if distant_candidates_result != 1 or built_station_id in distant_candidate_ids:
                    raise RuntimeError("Native station picker exposed a target outside classic station spread")
                spread_reject_result, _, _, _ = request_command(
                    10, join_probe_argument, distant_tile.x, distant_tile.y, distant_tile.x, distant_tile.y,
                    station_id=built_station_id, expected_map_generation=station_map_generation)
                if spread_reject_result != 0:
                    raise RuntimeError("Native rail-station command accepted a distant join beyond station spread")

                join_build_argument = 2 | (1 << 17)
                join_build_result, join_build_error, join_build_cost, _ = request_command(
                    10, join_build_argument, *join_site, *join_site, station_id=built_station_id,
                    expected_map_generation=station_map_generation)
                if join_build_result != 1 or join_build_cost <= 0:
                    raise RuntimeError(f"OpenTTD rejected native selected-station join: {join_build_result}/{join_build_error}/{join_build_cost}")
                request_snapshot()
                joined_tile = next((item for item in state.tiles[:state.tile_count]
                    if (item.x, item.y) == join_site), None)
                if joined_tile is None or joined_tile.tile_type != 5 or joined_tile.entity_id != built_station_id:
                    raise RuntimeError("Joined station tile did not retain the selected native StationID")

                adjacent_site = next(((tile.x, tile.y) for tile in state.tiles[:state.tile_count]
                    if tile.tile_type == 0 and tile.slope == 0 and
                    abs(tile.x - join_site[0]) + abs(tile.y - join_site[1]) == 1 and
                    (tile.x, tile.y) not in station_rectangle), None)
                if adjacent_site is None:
                    raise RuntimeError("Native adjacent-join fixture did not find a clear neighboring tile")
                adjacent_join_result, adjacent_join_error, _, _ = request_command(
                    10, 2, *adjacent_site, *adjacent_site)  # No Ctrl: classic automatic adjacent join.
                if adjacent_join_result != 1:
                    raise RuntimeError(f"OpenTTD rejected automatic adjacent rail-station join: {adjacent_join_result}/{adjacent_join_error}")
                request_snapshot()
                adjacent_joined = next((item for item in state.tiles[:state.tile_count]
                    if (item.x, item.y) == adjacent_site), None)
                if adjacent_joined is None or adjacent_joined.entity_id != built_station_id:
                    raise RuntimeError("Automatic adjacent rail-station build did not merge into the existing StationID")

                # Classic disables the picker when distant joins are off. The Ctrl action
                # creates a separate station, while explicit existing targets are rejected.
                setting_off, setting_error, _, _ = request_command(
                    67, 4, 0, 0, setting_name="station.distant_join_stations")
                if setting_off != 1:
                    raise RuntimeError(f"Could not disable distant station joining in the native fixture: {setting_error}")
                merged_station_tiles = set(station_rectangle) | {join_site, adjacent_site}
                fallback_sites = [tile for tile in state.tiles[:state.tile_count]
                    if tile.tile_type == 0 and tile.slope == 0 and
                    (tile.x, tile.y) not in merged_station_tiles and
                    any(abs(tile.x - sx) + abs(tile.y - sy) == 1 for sx, sy in merged_station_tiles)]
                fallback_sites.sort(key=lambda tile: (tile.y, tile.x))
                fallback_site = None
                for tile in fallback_sites:
                    candidate_result, _, _, _ = request_command(
                        135, join_probe_argument, tile.x, tile.y, tile.x, tile.y, expected_status=23,
                        expected_map_generation=station_map_generation)
                    if candidate_result == 0:
                        fallback_site = (tile.x, tile.y)
                        break
                if fallback_site is None:
                    raise RuntimeError("Disabled distant station joining did not select classic no-picker fallback")
                disabled_target_result, _, _, _ = request_command(
                    10, join_build_argument, *fallback_site, *fallback_site, station_id=built_station_id,
                    expected_map_generation=station_map_generation)
                if disabled_target_result != 0:
                    raise RuntimeError("Native rail-station command accepted an explicit StationID with distant joining disabled")
                new_station_result, new_station_error, _, _ = request_command(
                    10, join_build_argument, *fallback_site, *fallback_site,
                    expected_map_generation=station_map_generation)
                if new_station_result != 1:
                    raise RuntimeError(f"Ctrl build with distant joining disabled failed classic new-station fallback: {new_station_error}")
                request_snapshot()
                disabled_fallback_tile = next((item for item in state.tiles[:state.tile_count]
                    if (item.x, item.y) == fallback_site), None)
                if disabled_fallback_tile is None or disabled_fallback_tile.entity_id == built_station_id:
                    raise RuntimeError("Ctrl build with distant joining disabled merged into an adjacent station")
                request_command(67, 4, 1, 0, setting_name="station.distant_join_stations")

                for removal_tile in (join_site, adjacent_site, fallback_site):
                    remove_join_piece, remove_join_error, _, _ = request_command(
                        11, 2, *removal_tile, *removal_tile)
                    if remove_join_piece != 1:
                        raise RuntimeError(f"Could not clean rail-station join fixture tile {removal_tile}: {remove_join_error}")
                print(f"PASS: native join picker returned {len(join_candidate_ids)} spread/ownership-filtered candidate(s); quote=${join_quote_cost} had no mutation; selected and adjacent joins retained StationID {built_station_id}; invalid/spread/disabled targets were rejected")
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
                reservation_rail_result, reservation_rail_error, _, _ = request_command(
                    6, 0, rail_pair[0][0], rail_pair[0][1], rail_pair[1][0], rail_pair[1][1]
                )
                if reservation_rail_result != 1:
                    raise RuntimeError(f"Could not build the deterministic path-reservation route: {reservation_rail_result}/{reservation_rail_error}")
                verify_native_quote(22, 0, depot_tile[0], depot_tile[1], [depot_tile], "train depot")
                depot_result, depot_error, _, _ = request_command(22, 0, depot_tile[0], depot_tile[1])
                if depot_result != 1:
                    raise RuntimeError(f"OpenTTD rejected a clear flat train depot: {depot_result}/{depot_error}")
                reservation_station_result, reservation_station_error, _, _ = request_command(
                    10, 2, rail_pair[0][0], rail_pair[0][1], rail_pair[0][0], rail_pair[0][1]
                )  # Build a one-tile native rail station at the far end of the route.
                if reservation_station_result != 1:
                    raise RuntimeError(f"Could not build the path-reservation destination station: {reservation_station_result}/{reservation_station_error}")
                reservation_signal_result, reservation_signal_error, _, _ = request_command(
                    8, (4 << 3), rail_pair[1][0], rail_pair[1][1]
                )  # Two-way path signal on the track immediately outside the depot.
                if reservation_signal_result != 1:
                    raise RuntimeError(f"Could not build the path-reservation signal: {reservation_signal_result}/{reservation_signal_error}")
                request_snapshot(rail_pair[0][0], rail_pair[0][1])
                reservation_station_tile = next(
                    (item for item in state.tiles[:state.tile_count]
                     if (item.x, item.y) == rail_pair[0] and item.tile_type == 5 and item.station_type == 0),
                    None,
                )
                if reservation_station_tile is None:
                    raise RuntimeError("OpenTTD did not publish the reservation destination station tile")
                reservation_station_id = int(reservation_station_tile.entity_id)
                if not any(entity.kind == 1 and entity.id == reservation_station_id
                           for entity in state.entities[:state.entity_count]):
                    raise RuntimeError(
                        f"Reservation destination lacks a native Station record: tile={rail_pair[0]}, "
                        f"station_id={reservation_station_id}, entities={[(entity.kind, entity.id) for entity in state.entities[:state.entity_count] if entity.kind == 1]}"
                    )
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
                train_engine = EngineRecord.from_buffer_copy(train_engine)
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
                verify_native_quote(41, 0, ship_depot_tile[0], ship_depot_tile[1],
                                    [ship_depot_tile, (ship_depot_tile[0] + 1, ship_depot_tile[1])], "ship depot")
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
                        dock_quote = verify_native_quote(40, 0, candidate[0], candidate[1], [candidate], "dock", allow_rejected=True)
                        if dock_quote is None:
                            continue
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
                if depot_record is None or (depot_record.feature_flags & 0x08) == 0 or depot_record.reserved != 0:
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
                train_engines = [EngineRecord.from_buffer_copy(engine)
                                 for engine in state.engines[:state.engine_count]
                                 if engine.vehicle_type == 0 and bool(engine.flags & 0x01) == bool(train_engine.flags & 0x01)]
                train_engines_by_id = {engine.id: engine for engine in train_engines}
                autoreplace_pair = None
                for old_engine in train_engines:
                    candidates, candidates_truncated, source_name = request_autoreplace_candidates(old_engine.id)
                    candidate_set = set(candidates)
                    if candidates_truncated:
                        raise RuntimeError("Native autoreplace candidate list unexpectedly truncated")
                    if not source_name:
                        raise RuntimeError("OpenTTD did not return a localized name for the autoreplace source engine")
                    if any(candidate not in train_engines_by_id or
                           bool(train_engines_by_id[candidate].flags & 0x01) != bool(old_engine.flags & 0x01)
                           for candidate in candidates):
                        raise RuntimeError("OpenTTD returned an autoreplace candidate with an invalid engine/wagon class")
                    new_engine = next((engine for engine in train_engines
                                       if engine.id in candidate_set and engine.id != old_engine.id), None)
                    if new_engine is not None:
                        autoreplace_pair = (old_engine.id, new_engine.id)
                        break
                    if autoreplace_pair is not None:
                        break
                if autoreplace_pair is None:
                    raise RuntimeError("Native candidate query did not return a compatible train engine pair")
                print(f"PASS: OpenTTD returned {len(candidates)} valid autoreplace target(s) for engine {old_engine.id}; candidate IDs exclude self and incompatible vehicle classes")
                replace_result, _, _, _ = request_command(
                    76, 0, group_id, autoreplace_pair[0], command_width=autoreplace_pair[1])
                if replace_result != 1:
                    raise RuntimeError("OpenTTD rejected a target selected from its native autoreplace candidate list")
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
                before_wagon_ids = {v.id for v in state.vehicles[:state.vehicle_count]}
                buy_wagon_result, buy_wagon_error, _, _ = request_command(23, wagon_engine.id, depot_tile[0], depot_tile[1])
                if buy_wagon_result != 1:
                    raise RuntimeError(f"OpenTTD rejected purchasing a train wagon: {buy_wagon_result}/{buy_wagon_error}")
                request_fleet_snapshot()
                new_wagons = [v for v in state.vehicles[:state.vehicle_count] if v.id not in before_wagon_ids and v.vehicle_type == 0]
                if len(new_wagons) != 1:
                    raise RuntimeError(f"Expected one newly purchased wagon, got {len(new_wagons)}")
                wagon = new_wagons[0]
                first_wagon_id = wagon.id
                if not (wagon.role_flags & 0x08):
                    if wagon.consist_head_id != first_train_id:
                        raise RuntimeError("Purchased wagon joined an unexpected consist")
                    result, error, _, _ = request_command(33, 2, first_wagon_id, 0)
                    if result != 1:
                        raise RuntimeError(f"Failed to detach auto-coupled wagon: {result}/{error}")
                    request_fleet_snapshot()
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
                before_wagon_ids = {v.id for v in state.vehicles[:state.vehicle_count]}
                buy_second_wagon_result, buy_second_wagon_error, _, _ = request_command(
                    23, wagon_engine.id, depot_tile[0], depot_tile[1]
                )
                if buy_second_wagon_result != 1:
                    raise RuntimeError(f"OpenTTD rejected purchasing a second train wagon: {buy_second_wagon_result}/{buy_second_wagon_error}")
                request_fleet_snapshot()
                new_wagons = [v for v in state.vehicles[:state.vehicle_count] if v.id not in before_wagon_ids and v.vehicle_type == 0]
                if len(new_wagons) != 1:
                    raise RuntimeError(f"Expected one second purchased wagon, got {len(new_wagons)}")
                wagon = new_wagons[0]
                second_wagon_id = wagon.id
                if not (wagon.role_flags & 0x08):
                    if wagon.consist_head_id != first_train_id:
                        raise RuntimeError("Second purchased wagon joined an unexpected consist")
                    result, error, _, _ = request_command(33, 2, second_wagon_id, 0)
                    if result != 1:
                        raise RuntimeError(f"Failed to detach second auto-coupled wagon: {result}/{error}")
                    request_fleet_snapshot()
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
                verify_native_quote(28, 1, road_depot_tile[0], road_depot_tile[1], [road_depot_tile], "road depot")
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
                verify_native_quote(
                    30, road_stop_type, road_stop_tile[0], road_stop_tile[1], [road_stop_tile], "road stop",
                )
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
                reservation_order_result, reservation_order_error, _, _ = request_command(
                    24, 0, train.id, reservation_station_id
                )
                if reservation_order_result != 1:
                    raise RuntimeError(
                        f"Could not route the train to native station {reservation_station_id}: "
                        f"{reservation_order_result}/{reservation_order_error}, train={train.id}, "
                        f"tile={rail_pair[0]}, state_station={reservation_station_tile.station_type}"
                    )
                reservation_start_result, reservation_start_error, _, _ = request_command(25, 0, train.id, 0)
                if reservation_start_result != 1:
                    raise RuntimeError(f"Could not start the train on the path-reservation route: {reservation_start_result}/{reservation_start_error}")
                request_command(13, 1, 0, 0)  # Fast-forward while waiting for the OpenTTD pathfinder.
                reservation_tiles = []
                reservation_deadline = time.monotonic() + 12
                while time.monotonic() < reservation_deadline:
                    request_snapshot(rail_pair[0][0], rail_pair[0][1])
                    reservation_tiles = [
                        item for item in state.tiles[:state.tile_count]
                        if (item.x, item.y) in rail_pair and ((item.signal_reserved >> 8) & 0x3F)
                    ]
                    if reservation_tiles:
                        break
                    time.sleep(0.2)
                request_command(13, 0, 0, 0)  # Restore normal game speed.
                if not reservation_tiles:
                    vehicle_state = next((item for item in state.vehicles[:state.vehicle_count] if item.id == train.id), None)
                    raise RuntimeError(
                        "OpenTTD did not publish a live path reservation on the route; "
                        f"depot={depot_tile}, route={rail_pair}, signal={rail_pair[1]}, "
                        f"station={rail_pair[0]}, train={None if vehicle_state is None else (vehicle_state.x, vehicle_state.y, vehicle_state.speed)}, "
                        f"tile_reservations={[(item.x, item.y, item.signal_reserved >> 8) for item in state.tiles[:state.tile_count] if item.signal_reserved >> 8]}"
                    )
                reserved_track_mask = 0
                for item in reservation_tiles:
                    native_reserved = (item.signal_reserved >> 8) & 0x3F
                    reserved_track_mask |= native_reserved
                    b_rail_depot = item.tile_type == 1 and bool(item.feature_flags & 0x08)
                    b_has_standard_track_data = item.tile_type in (1, 2) and not b_rail_depot
                    if b_has_standard_track_data and native_reserved & ~item.rail_track_bits:
                        raise RuntimeError(
                            f"Live reservation bits do not match rail geometry at {item.x},{item.y}: "
                            f"reserved={native_reserved:#04x}, tracks={item.rail_track_bits:#04x}, "
                            f"tile_type={item.tile_type}, flags={item.feature_flags:#04x}"
                        )
                print(
                    f"PASS: live OpenTTD path reservations reached the native tile snapshot on "
                    f"{[(item.x, item.y, (item.signal_reserved >> 8) & 0x3F) for item in reservation_tiles]}; "
                    f"reserved TrackBits mask={reserved_track_mask:#04x}"
                )
            else:
                depot_result, depot_error, _, _ = request_command(22, 0, depot_tile[0], depot_tile[1])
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
                rail_depot_quote_result, rail_depot_quote_error, _, _ = request_command(22, 3 | (1 << 16), depot_tile[0], depot_tile[1])
                road_depot_result, road_depot_error, _, _ = request_command(28, 1, road_depot_tile[0], road_depot_tile[1])
                road_depot_quote_result, road_depot_quote_error, _, _ = request_command(28, 1 | (1 << 16), road_depot_tile[0], road_depot_tile[1])
                buy_road_result, buy_road_error, _, _ = request_command(29, 0xFFFFFFFF, road_depot_tile[0], road_depot_tile[1])
                road_stop_result, road_stop_error, _, _ = request_command(30, 0, road_start[0], road_start[1])
                road_stop_quote_result, road_stop_quote_error, _, _ = request_command(30, 1 << 16, road_start[0], road_start[1])
                dock_quote_result, dock_quote_error, _, _ = request_command(40, 1 << 16, road_start[0], road_start[1])
                ship_depot_quote_result, ship_depot_quote_error, _, _ = request_command(41, 1 << 16, road_start[0], road_start[1])
                sell_road_result, sell_road_error, _, _ = request_command(31, 0, 0, 0)
                if any(result != 0 or error != NETWORK_COMMAND_NOT_SUPPORTED for result, error in (
                    (rail_depot_quote_result, rail_depot_quote_error),
                    (road_depot_result, road_depot_error), (road_depot_quote_result, road_depot_quote_error),
                    (buy_road_result, buy_road_error), (road_stop_result, road_stop_error),
                    (road_stop_quote_result, road_stop_quote_error), (dock_quote_result, dock_quote_error),
                    (ship_depot_quote_result, ship_depot_quote_error), (sell_road_result, sell_road_error)
                )):
                    raise RuntimeError("Dedicated mode did not reject road infrastructure and vehicle commands via native network authority")
                airport_result, airport_error, _, _ = request_command(47, 0, 0, 0)
                airport_quote_result, airport_quote_error, _, _ = request_command(47, 1 << 16, 0, 0)
                aircraft_result, aircraft_error, _, _ = request_command(48, 0xFFFFFFFF, 0, 0)
                if any(result != 0 or error != NETWORK_COMMAND_NOT_SUPPORTED for result, error in (
                    (airport_result, airport_error), (airport_quote_result, airport_quote_error), (aircraft_result, aircraft_error)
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
                clear_result, clear_error, _, _ = request_command(55, 0, *tree_to_clear_position)
                if clear_result != 1:
                    raise RuntimeError(f"OpenTTD rejected native single-tile tree demolition: {clear_result}/{clear_error}")
                request_snapshot()
                cleared_native_tile = next((item for item in state.tiles[:state.tile_count]
                                            if (item.x, item.y) == tree_to_clear_position), None)
                if cleared_native_tile is None or cleared_native_tile.tile_type != 0:
                    raise RuntimeError(
                        f"Native ClearArea command did not replace selected tree tile {tree_to_clear_position} "
                        f"with clear terrain: observed={None if cleared_native_tile is None else cleared_native_tile.tile_type}"
                    )
                request_snapshot()
                land_candidate = next(
                    (item for item in state.tiles[:state.tile_count]
                     if item.tile_type == 0 and item.slope == 0 and item.owner == 16
                     and (item.x, item.y) != tree_to_clear_position),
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
                    footprint = [(candidate[0] + dx, candidate[1] + dy) for dx in range(4) for dy in range(3)]
                    quote_cost = verify_native_quote(
                        47, 0, candidate[0], candidate[1], footprint, "small-airport",
                        allow_rejected=True,
                    )
                    if quote_cost is None:
                        continue
                    airport_result, airport_error, _, _ = request_command(47, 0, candidate[0], candidate[1])
                    if airport_result == 1:
                        airport_site = candidate
                        break
                if airport_site is None:
                    raise RuntimeError(f"OpenTTD rejected all candidate small-airport sites: {airport_candidates[:8]}")
                request_snapshot(airport_site[0], airport_site[1])
                airport_tile_records = [TileRecord.from_buffer_copy(item)
                                        for item in state.tiles[:state.tile_count]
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
                            aircraft_engine = EngineRecord.from_buffer_copy(aircraft_candidate)
                            airport_site = (airport_tile.x, airport_tile.y)
                            airport_station_id = airport_tile.entity_id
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
                aircraft_id = aircraft.id
                aircraft_cargo_type = aircraft.cargo_type
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft_id), None)
                aircraft_start_result, aircraft_start_error, _, _ = request_command(25, 0, aircraft_id, 0)
                if aircraft_start_result != 1:
                    raise RuntimeError(f"OpenTTD rejected starting the aircraft from its hangar: {aircraft_start_result}/{aircraft_start_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft_id), None)
                if aircraft_detail is None or aircraft_detail.state_flags & 0x01:
                    raise RuntimeError("Starting the aircraft did not clear OpenTTD's native stopped state")
                aircraft_stop_result, aircraft_stop_error, _, _ = request_command(25, 0, aircraft_id, 0)
                if aircraft_stop_result != 1:
                    raise RuntimeError(f"OpenTTD rejected stopping the aircraft from its hangar: {aircraft_stop_result}/{aircraft_stop_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft_id), None)
                if aircraft_detail is None or not (aircraft_detail.state_flags & 0x01):
                    raise RuntimeError("Stopping the aircraft did not restore OpenTTD's native stopped state")
                aircraft_rename_result, aircraft_rename_error, _, _ = request_command(
                    38, 0, aircraft_id, 0, filename="TTD3D Air Test")
                if aircraft_rename_result != 1:
                    raise RuntimeError(f"OpenTTD rejected renaming the aircraft: {aircraft_rename_result}/{aircraft_rename_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft_id), None)
                if aircraft_detail is None or bytes(aircraft_detail.name).split(bytes([0]), 1)[0].decode("utf-8") != "TTD3D Air Test":
                    raise RuntimeError("Aircraft rename succeeded but its authoritative native name did not update")
                aircraft_reset_name_result, aircraft_reset_name_error, _, _ = request_command(
                    38, 0, aircraft_id, 0, filename="")
                if aircraft_reset_name_result != 1:
                    raise RuntimeError(f"OpenTTD rejected resetting the aircraft name: {aircraft_reset_name_result}/{aircraft_reset_name_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft_id), None)
                if aircraft_detail is None or bytes(aircraft_detail.name).split(bytes([0]), 1)[0]:
                    raise RuntimeError("Resetting the aircraft name did not restore the default native name")
                aircraft_refit_cargo = next((cargo.cargo_type for cargo in state.cargos[:state.cargo_count]
                                            if cargo.cargo_type != aircraft_cargo_type and
                                            aircraft_detail is not None and
                                            (aircraft_detail.refit_mask & (1 << cargo.cargo_type))), None)
                if aircraft_detail is None or aircraft_detail.refit_mask != aircraft_engine.refit_mask:
                    raise RuntimeError("Aircraft detail refit mask did not match its OpenTTD engine catalog mask")
                aircraft_refit_options = request_refit_options(aircraft_id)
                if aircraft_refit_cargo is not None:
                    aircraft_refit_option = next((option for option in aircraft_refit_options
                                                  if option.cargo_type == aircraft_refit_cargo), None)
                    if aircraft_refit_option is None:
                        raise RuntimeError("OpenTTD aircraft refit query omitted a cargo accepted by its native mask")
                    aircraft_refit_result, aircraft_refit_error, _, _ = request_command(
                        44, aircraft_refit_option.subtype, aircraft_id, aircraft_refit_option.cargo_type)
                    if aircraft_refit_result != 1:
                        raise RuntimeError(f"OpenTTD rejected the aircraft refit in its hangar: {aircraft_refit_result}/{aircraft_refit_error}")
                    request_fleet_snapshot()
                    aircraft = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                     if vehicle.id == aircraft_id), None)
                    if aircraft is None or aircraft.cargo_type != aircraft_refit_cargo:
                        raise RuntimeError("Aircraft refit command succeeded but authoritative cargo type did not update")
                    aircraft_cargo_type = aircraft.cargo_type
                    aircraft_refit_verified = aircraft_cargo_type
                else:
                    aircraft_refit_verified = "no alternate vanilla cargo"

                def describe_aircraft_orders() -> str:
                    observed = [(order.order_index, order.order_type, order.destination,
                                 order.refit_cargo, order.flags)
                                for order in state.vehicle_orders[:state.vehicle_order_count]
                                if order.vehicle_id == aircraft_id]
                    present = any(vehicle.id == aircraft_id for vehicle in state.vehicles[:state.vehicle_count])
                    return (f"aircraft={aircraft_id}, engine={aircraft_engine.id}, airport={airport_station_id}, "
                            f"present={present}, orders(index/type/destination/refit/flags)={observed}, "
                            f"orders_truncated={state.vehicle_orders_truncated}, "
                            f"date={(state.calendar_year, state.calendar_month, state.calendar_day)}")

                aircraft_order_result, aircraft_order_error, _, _ = request_command(
                    24, 0, aircraft_id, airport_station_id)
                if aircraft_order_result != 1:
                    native_error = bytes(state.command_error_text).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                    request_fleet_snapshot()
                    raise RuntimeError(
                        f"OpenTTD rejected an aircraft order to its airport: "
                        f"{aircraft_order_result}/{aircraft_order_error}, {native_error!r}, {describe_aircraft_orders()}"
                    )
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft_id), None)
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft_id and order.destination == airport_station_id), None)
                if aircraft_detail is None or aircraft_detail.manual_order_count != 1 or aircraft_order is None:
                    raise RuntimeError(f"Aircraft airport order was not published: {describe_aircraft_orders()}")
                aircraft_load_result, aircraft_load_error, _, _ = request_command(
                    50, 3 | (2 << 8), aircraft_id, 0)
                aircraft_unload_result, aircraft_unload_error, _, _ = request_command(
                    50, 2 | (1 << 8), aircraft_id, 0)
                if aircraft_load_result != 1 or aircraft_unload_result != 1:
                    raise RuntimeError(f"OpenTTD rejected aircraft load/unload order settings: {aircraft_load_result}/{aircraft_load_error}, {aircraft_unload_result}/{aircraft_unload_error}")
                request_fleet_snapshot()
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft_id and order.order_index == 0), None)
                if aircraft_order is None or aircraft_order.load_type != 2 or aircraft_order.unload_type != 1:
                    raise RuntimeError("Aircraft load/unload settings did not match their authoritative OpenTTD order state")
                order_refit_cargo = aircraft_refit_option.cargo_type if aircraft_refit_cargo is not None else aircraft_cargo_type
                invalid_order_refit_result, _, _, _ = request_command(52, 0xFC, aircraft_id, 0)
                if invalid_order_refit_result != 0:
                    raise RuntimeError("Bridge accepted an invalid aircraft order-refit cargo instead of preserving OpenTTD validation")
                aircraft_order_refit_result, aircraft_order_refit_error, _, _ = request_command(
                    52, order_refit_cargo, aircraft_id, 0)
                if aircraft_order_refit_result != 1:
                    raise RuntimeError(f"OpenTTD rejected aircraft station-order refit cargo: {aircraft_order_refit_result}/{aircraft_order_refit_error}")
                request_fleet_snapshot()
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft_id and order.order_index == 0), None)
                if aircraft_order is None or aircraft_order.refit_cargo != order_refit_cargo or not (aircraft_order.flags & 0x04):
                    raise RuntimeError(f"Aircraft order 0 cargo refit expected cargo {order_refit_cargo} and refit flag: {describe_aircraft_orders()}")
                aircraft_auto_refit_result, aircraft_auto_refit_error, _, _ = request_command(
                    52, 0xFD, aircraft_id, 0)
                if aircraft_auto_refit_result != 1:
                    raise RuntimeError(f"OpenTTD rejected aircraft automatic station refit: {aircraft_auto_refit_result}/{aircraft_auto_refit_error}")
                request_fleet_snapshot()
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft_id and order.order_index == 0), None)
                if aircraft_order is None or aircraft_order.refit_cargo != 0xFD or not (aircraft_order.flags & 0x08):
                    raise RuntimeError(f"Aircraft order 0 automatic refit expected cargo 253 and auto-refit flag: {describe_aircraft_orders()}")
                aircraft_no_refit_result, aircraft_no_refit_error, _, _ = request_command(
                    52, 0xFE, aircraft_id, 0)
                if aircraft_no_refit_result != 1:
                    raise RuntimeError(f"OpenTTD rejected clearing aircraft order refit: {aircraft_no_refit_result}/{aircraft_no_refit_error}")
                request_fleet_snapshot()
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft_id and order.order_index == 0), None)
                if aircraft_order is None or aircraft_order.refit_cargo != 0xFE or aircraft_order.flags & 0x0C:
                    raise RuntimeError("Cleared aircraft order refit was not reflected in OpenTTD's native order record")
                aircraft_order_refit_commands = (aircraft_order_refit_result, aircraft_auto_refit_result, aircraft_no_refit_result)
                aircraft_wait_result, aircraft_wait_error, _, _ = request_command(
                    51, 5 << 8, aircraft_id, 0)
                aircraft_travel_result, aircraft_travel_error, _, _ = request_command(
                    51, 1 | (7 << 8), aircraft_id, 0)
                if aircraft_wait_result != 1 or aircraft_travel_result != 1:
                    raise RuntimeError(f"OpenTTD rejected aircraft timetable edits: {aircraft_wait_result}/{aircraft_wait_error}, {aircraft_travel_result}/{aircraft_travel_error}")
                timetable_mode_used = state.native_timetable_mode
                ticks_per_unit = 74 if timetable_mode_used == 0 else 37 if timetable_mode_used == 1 else 1
                wait_for_fleet_state(lambda: any(
                    order.vehicle_id == aircraft_id and order.order_index == 0 and
                    order.wait_time == 5 * ticks_per_unit and order.travel_time == 7 * ticks_per_unit and
                    (order.flags & 0x03) == 0x03
                    for order in state.vehicle_orders[:state.vehicle_order_count]), "aircraft timetable edits")
                aircraft_order = next((order for order in state.vehicle_orders[:state.vehicle_order_count]
                                       if order.vehicle_id == aircraft_id and order.order_index == 0), None)
                print(f"Timetable verification mode={timetable_mode_used}; stored wait/travel={aircraft_order.wait_time if aircraft_order else -1}/{aircraft_order.travel_time if aircraft_order else -1}; scale={ticks_per_unit}")
                if (aircraft_order is None or aircraft_order.wait_time != 5 * ticks_per_unit or
                        aircraft_order.travel_time != 7 * ticks_per_unit or (aircraft_order.flags & 0x03) != 0x03):
                    raise RuntimeError("Aircraft timetable edits did not match OpenTTD's authoritative native units and flags")
                aircraft_second_order_result, aircraft_second_order_error, _, _ = request_command(
                    24, 1, aircraft_id, airport_station_id)
                if aircraft_second_order_result != 1:
                    raise RuntimeError(f"OpenTTD rejected a second aircraft airport order: {aircraft_second_order_result}/{aircraft_second_order_error}")
                bulk_wait_result, bulk_wait_error, _, _ = request_command(
                    88, 4 << 8, aircraft_id, 0)
                bulk_travel_result, bulk_travel_error, _, _ = request_command(
                    88, 1 | (6 << 8), aircraft_id, 0)
                if bulk_wait_result != 1 or bulk_travel_result != 1:
                    raise RuntimeError(f"OpenTTD rejected bulk aircraft timetable edits: {bulk_wait_result}/{bulk_wait_error}, {bulk_travel_result}/{bulk_travel_error}")
                wait_for_fleet_state(lambda: all(
                    any(order.vehicle_id == aircraft_id and order.order_index == index and
                        order.wait_time == 4 * ticks_per_unit and order.travel_time == 6 * ticks_per_unit and
                        (order.flags & 0x03) == 0x03
                        for order in state.vehicle_orders[:state.vehicle_order_count])
                    for index in range(2)), "bulk aircraft timetable edits")
                aircraft_bulk_orders = [order for order in state.vehicle_orders[:state.vehicle_order_count]
                                         if order.vehicle_id == aircraft_id and order.order_index < 2]
                aircraft_bulk_orders.sort(key=lambda order: order.order_index)
                if (len(aircraft_bulk_orders) != 2 or
                        any(order.wait_time != 4 * ticks_per_unit or order.travel_time != 6 * ticks_per_unit or
                            (order.flags & 0x03) != 0x03 for order in aircraft_bulk_orders)):
                    raise RuntimeError("Bulk timetable values did not converge to both native aircraft order records")
                autofill_result, autofill_error, _, _ = request_command(89, 3, aircraft_id, 0)
                if autofill_result != 1:
                    raise RuntimeError(f"OpenTTD rejected enabling wait-preserving timetable autofill: {autofill_result}/{autofill_error}")
                wait_for_fleet_state(lambda: any(
                    detail.id == aircraft_id and (detail.state_flags & 0x40) != 0 and
                    (detail.state_flags & 0x80) == 0
                    for detail in state.vehicle_details[:state.vehicle_detail_count]), "timetable autofill enable")
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                         if detail.id == aircraft_id), None)
                if aircraft_detail is None or (aircraft_detail.state_flags & 0x40) == 0 or (aircraft_detail.state_flags & 0x80) != 0:
                    raise RuntimeError("Native timetable autofill state did not appear in the fleet snapshot")
                stop_autofill_result, stop_autofill_error, _, _ = request_command(89, 0, aircraft_id, 0)
                if stop_autofill_result != 1:
                    raise RuntimeError(f"OpenTTD rejected stopping timetable autofill: {stop_autofill_result}/{stop_autofill_error}")
                wait_for_fleet_state(lambda: any(
                    detail.id == aircraft_id and (detail.state_flags & 0x40) == 0
                    for detail in state.vehicle_details[:state.vehicle_detail_count]), "timetable autofill disable")
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                         if detail.id == aircraft_id), None)
                if aircraft_detail is None or (aircraft_detail.state_flags & 0x40) != 0:
                    raise RuntimeError("Stopped timetable autofill remained set in the native fleet snapshot")
                aircraft_autofill_results = (autofill_result, stop_autofill_result)
                timetable_start_result, timetable_start_error, _, _ = request_command(
                    91, 1 | (1 << 8) | (1 << 16), aircraft_id, 1950)
                if timetable_start_result != 1:
                    raise RuntimeError(f"OpenTTD rejected the native shared timetable start date: {timetable_start_result}/{timetable_start_error}")
                request_fleet_snapshot()
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                         if detail.id == aircraft_id), None)
                if (aircraft_detail is None or aircraft_detail.timetable_start_year != 1950 or
                        aircraft_detail.timetable_start_month != 1 or aircraft_detail.timetable_start_day != 1 or
                        (aircraft_detail.state_flags & 0x80) != 0):
                    raise RuntimeError("Native timetable start date did not converge to February 1, 1950 or incorrectly started the timetable")
                print("PASS: native timetable start date set and read back as 1950-02-01 with shared-order scope")
                on_time_result, on_time_error, _, _ = request_command(90, 1, aircraft_id, 0)
                if on_time_result != 1:
                    raise RuntimeError(f"OpenTTD rejected the shared-vehicle on-time request: {on_time_result}/{on_time_error}")
                print("PASS: OpenTTD accepted SetVehicleOnTime with shared-order scope after native timetable setup")
                aircraft_move_result, aircraft_move_error, _, _ = request_command(
                    35, 1 << 16, aircraft_id, 0)
                if aircraft_move_result != 1:
                    raise RuntimeError(f"OpenTTD rejected moving an aircraft order: {aircraft_move_result}/{aircraft_move_error}")
                aircraft_delete_result, aircraft_delete_error, _, _ = request_command(
                    36, 0, aircraft_id, 1)
                if aircraft_delete_result != 1:
                    raise RuntimeError(f"OpenTTD rejected deleting an aircraft order: {aircraft_delete_result}/{aircraft_delete_error}")
                wait_for_fleet_state(lambda: any(
                    detail.id == aircraft_id and detail.manual_order_count == 1
                    for detail in state.vehicle_details[:state.vehicle_detail_count]), "aircraft order deletion")
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft_id), None)
                if aircraft_detail is None or aircraft_detail.manual_order_count != 1:
                    raise RuntimeError("Aircraft order deletion did not update its authoritative manual-order count")
                aircraft_clear_result, aircraft_clear_error, _, _ = request_command(
                    27, 0, aircraft_id, 0)
                if aircraft_clear_result != 1:
                    raise RuntimeError(f"OpenTTD rejected clearing aircraft orders: {aircraft_clear_result}/{aircraft_clear_error}")
                wait_for_fleet_state(lambda: any(
                    detail.id == aircraft_id and detail.manual_order_count == 0
                    for detail in state.vehicle_details[:state.vehicle_detail_count]), "aircraft clear orders")
                aircraft_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                        if detail.id == aircraft_id), None)
                if aircraft_detail is None or aircraft_detail.manual_order_count != 0:
                    raise RuntimeError("Clearing aircraft orders did not update its authoritative manual-order count")
                sell_aircraft_result, sell_aircraft_error, _, _ = request_command(49, 0, aircraft_id, 0)
                if sell_aircraft_result != 1:
                    raise RuntimeError(f"OpenTTD rejected selling its newly purchased aircraft in the hangar: {sell_aircraft_result}/{sell_aircraft_error}")
                wait_for_vehicle_absent(aircraft_id)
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
                before_level = [(item.x, item.y, item.corner_north_height, item.corner_east_height,
                                 item.corner_south_height, item.corner_west_height)
                                for item in state.tiles[:state.tile_count]]
                before_cash = state.company_money
                quote_result, quote_error, quote_cost, _ = request_command(158, 0, *level_start, *level_end)
                if quote_result != 1:
                    raise RuntimeError(f"LevelLand estimate failed: {quote_result}/{quote_error}")
                request_snapshot()
                after_quote = [(item.x, item.y, item.corner_north_height, item.corner_east_height,
                                item.corner_south_height, item.corner_west_height)
                               for item in state.tiles[:state.tile_count]]
                if before_level != after_quote or state.company_money != before_cash:
                    raise RuntimeError("LevelLand estimate changed terrain or cash")
                invalid_result, _, _, _ = request_command(158, 0, -1, -1, *level_end)
                if invalid_result != 0:
                    raise RuntimeError("Invalid LevelLand estimate succeeded")
                request_snapshot()
                if state.company_money != before_cash or before_level != [(item.x, item.y, item.corner_north_height,
                        item.corner_east_height, item.corner_south_height, item.corner_west_height)
                        for item in state.tiles[:state.tile_count]]:
                    raise RuntimeError("Invalid LevelLand estimate changed terrain or cash")
                level_result, level_error, level_cost, _ = request_command(53, 0, *level_start, *level_end)
                if level_result == 1 and level_cost != quote_cost:
                    raise RuntimeError(f"LevelLand cost differed from estimate: {level_cost} != {quote_cost}")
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
                named_load_name, named_load_directory = select_fios_file(0, "ttd3d_bridge_named.sav")
                named_load_result, named_load_error, _, _ = request_command(18, 0, 0, 0, filename=named_load_name, directory=named_load_directory)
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
                previous_server_epoch = state.server_epoch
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
                replacement_source_engine_id = train_engine.id
                replacement_candidates = set(request_autoreplace_candidates(replacement_source_engine_id)[0])
                replacement_target_id = next((engine.id for engine in train_engines
                                              if engine.id in replacement_candidates and
                                              engine.id != replacement_source_engine_id), None)
                if replacement_target_id is None:
                    raise RuntimeError("OpenTTD offered no compatible replacement target for the train purchase fixture")
                scope_replace_result, scope_replace_error, _, _ = request_command(
                    76, 0, 0xFFFD, replacement_source_engine_id, command_width=replacement_target_id)
                if scope_replace_result != 1:
                    raise RuntimeError(f"OpenTTD rejected temporary all-vehicle autoreplace rule: {scope_replace_result}/{scope_replace_error}")
                request_fleet_snapshot()
                before_replacement_ids = {vehicle.id for vehicle in state.vehicles[:state.vehicle_count]}
                replacement_purchase_result, replacement_purchase_error, _, _ = request_command(
                    23, replacement_source_engine_id, depot_tile[0], depot_tile[1])
                if replacement_purchase_result != 1:
                    raise RuntimeError(f"OpenTTD rejected replacement fixture train purchase: {replacement_purchase_result}/{replacement_purchase_error}")
                request_fleet_snapshot()
                replacement_fixture = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                             if vehicle.owner == state.local_company and vehicle.vehicle_type == 0 and
                                             vehicle.role_flags & 0x01 and vehicle.id not in before_replacement_ids), None)
                if replacement_fixture is None:
                    raise RuntimeError("Replacement fixture train was not published after purchase")
                replacement_fixture_id = replacement_fixture.id
                replacement_fixture_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                                    if detail.id == replacement_fixture_id), None)
                if replacement_fixture_detail is None or not (replacement_fixture_detail.state_flags & 0x10):
                    raise RuntimeError("Replacement fixture train was not reported stopped in its depot")
                replacement_quote_result, replacement_quote_error, replacement_quote_cost, _ = request_command(
                    108, 1 << 16, replacement_fixture_id, 0)
                if replacement_quote_result != 1:
                    raise RuntimeError(f"OpenTTD rejected a replacement QueryCost preview: {replacement_quote_result}/{replacement_quote_error}")
                request_fleet_snapshot()
                unchanged_fixture = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                          if vehicle.id == replacement_fixture_id), None)
                if unchanged_fixture is None or unchanged_fixture.engine_id != replacement_source_engine_id:
                    raise RuntimeError("Replacement QueryCost changed or removed the source train")
                replacement_result, replacement_error, replacement_cost, _ = request_command(
                    108, 0, replacement_fixture_id, 0)
                if replacement_result != 1:
                    native_error = bytes(state.command_error_text).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                    raise RuntimeError(f"OpenTTD rejected native in-depot autoreplace: {replacement_result}/{replacement_error}, {native_error!r}")
                wait_for_vehicle_absent(replacement_fixture_id)
                request_fleet_snapshot()
                replacement_output = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                           if vehicle.owner == state.local_company and vehicle.vehicle_type == 0 and
                                           vehicle.role_flags & 0x01 and vehicle.engine_id == replacement_target_id and
                                           vehicle.id not in before_replacement_ids), None)
                if replacement_output is None:
                    published_trains = [(vehicle.id, vehicle.engine_id)
                                        for vehicle in state.vehicles[:state.vehicle_count]
                                        if vehicle.owner == state.local_company and vehicle.vehicle_type == 0 and
                                        vehicle.role_flags & 0x01]
                    raise RuntimeError(
                        f"Native in-depot autoreplace did not publish the selected engine: source={replacement_fixture_id}, "
                        f"target_engine={replacement_target_id}, before_ids={sorted(before_replacement_ids)}, "
                        f"observed_trains(id/engine)={published_trains}, vehicles_truncated={state.vehicles_truncated}"
                    )
                print(f"PASS: native autoreplace quote={replacement_quote_cost}; in-depot command replaced train {replacement_fixture_id} with engine {replacement_target_id} at cost={replacement_cost}")
                before_mass_purchase_ids = {vehicle.id for vehicle in state.vehicles[:state.vehicle_count]}
                mass_source_ids: list[int] = []
                for _ in range(2):
                    mass_purchase_result, mass_purchase_error, _, _ = request_command(
                        23, replacement_source_engine_id, depot_tile[0], depot_tile[1])
                    if mass_purchase_result != 1:
                        raise RuntimeError(f"OpenTTD rejected a depot mass-replacement fixture train purchase: {mass_purchase_result}/{mass_purchase_error}")
                    request_fleet_snapshot()
                    fixture = next((vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                    if vehicle.owner == state.local_company and vehicle.vehicle_type == 0 and
                                    vehicle.role_flags & 0x01 and vehicle.engine_id == replacement_source_engine_id and
                                    vehicle.id not in before_mass_purchase_ids and vehicle.id not in mass_source_ids), None)
                    if fixture is None:
                        raise RuntimeError("A source train for the depot mass-replacement fixture was not published")
                    fixture_detail = next((detail for detail in state.vehicle_details[:state.vehicle_detail_count]
                                           if detail.id == fixture.id), None)
                    if fixture_detail is None or not (fixture_detail.state_flags & 0x10):
                        raise RuntimeError("A depot mass-replacement fixture train was not stopped in the depot")
                    mass_source_ids.append(fixture.id)
                depot_mass_source_ids = [vehicle.id for vehicle in state.vehicles[:state.vehicle_count]
                                         if vehicle.owner == state.local_company and vehicle.vehicle_type == 0 and
                                         vehicle.role_flags & 0x01 and vehicle.engine_id == replacement_source_engine_id and
                                         vehicle.x // 16 == depot_tile[0] and vehicle.y // 16 == depot_tile[1] and
                                         any(detail.id == vehicle.id and detail.state_flags & 0x10
                                             for detail in state.vehicle_details[:state.vehicle_detail_count])]
                if not set(mass_source_ids).issubset(depot_mass_source_ids):
                    raise RuntimeError(f"Mass-replacement source vehicles were not all found in the depot cohort: fixtures={mass_source_ids}, cohort={depot_mass_source_ids}")
                individual_quote_costs = []
                for vehicle_id in depot_mass_source_ids:
                    quote_result, quote_error, quote_cost, _ = request_command(108, 1 << 16, vehicle_id, 0)
                    if quote_result != 1:
                        raise RuntimeError(f"OpenTTD rejected an individual replacement cost probe: {quote_result}/{quote_error}")
                    individual_quote_costs.append(quote_cost)
                mass_quote_result, mass_quote_error, mass_quote_cost, _ = request_command(
                    109, 1 << 16, mass_source_ids[0], 0)
                if mass_quote_result != 1 or mass_quote_cost != sum(individual_quote_costs):
                    raise RuntimeError(f"Depot mass-autoreplace quote did not equal the individual native quotes: mass={mass_quote_result}/{mass_quote_error}/{mass_quote_cost}, individual={individual_quote_costs}")
                request_fleet_snapshot()
                if any(not any(vehicle.id == vehicle_id and vehicle.engine_id == replacement_source_engine_id
                               for vehicle in state.vehicles[:state.vehicle_count]) for vehicle_id in depot_mass_source_ids):
                    raise RuntimeError("Depot mass-autoreplace QueryCost changed one of its source trains")
                target_count_before_mass = sum(1 for vehicle in state.vehicles[:state.vehicle_count]
                                               if vehicle.owner == state.local_company and vehicle.vehicle_type == 0 and
                                               vehicle.role_flags & 0x01 and vehicle.engine_id == replacement_target_id and
                                               vehicle.x // 16 == depot_tile[0] and vehicle.y // 16 == depot_tile[1])
                mass_result, mass_error, mass_cost, _ = request_command(109, 0, mass_source_ids[0], 0)
                if mass_result != 1 or mass_cost != mass_quote_cost:
                    raise RuntimeError(f"OpenTTD depot mass-autoreplace failed or diverged from its quote: {mass_result}/{mass_error}, cost={mass_cost}, quote={mass_quote_cost}")
                wait_for_fleet_state(
                    lambda: all(not any(vehicle.id == vehicle_id and vehicle.engine_id == replacement_source_engine_id
                                        for vehicle in state.vehicles[:state.vehicle_count])
                                for vehicle_id in depot_mass_source_ids),
                    f"depot mass-autoreplace changed all source engines {depot_mass_source_ids}")
                request_fleet_snapshot()
                mass_outputs = [vehicle for vehicle in state.vehicles[:state.vehicle_count]
                                if vehicle.owner == state.local_company and vehicle.vehicle_type == 0 and
                                vehicle.role_flags & 0x01 and vehicle.engine_id == replacement_target_id and
                                vehicle.x // 16 == depot_tile[0] and vehicle.y // 16 == depot_tile[1]]
                if len(mass_outputs) < target_count_before_mass + len(depot_mass_source_ids):
                    raise RuntimeError(f"OpenTTD mass replacement did not publish replacements for every source: sources={depot_mass_source_ids}, target_count_before={target_count_before_mass}, outputs={[vehicle.id for vehicle in mass_outputs]}")
                print(f"PASS: native depot mass-autoreplace quote={mass_quote_cost} matched individual quotes {individual_quote_costs}; replaced {len(depot_mass_source_ids)} trains at aggregate cost={mass_cost}")
                remove_scope_rule_result, remove_scope_rule_error, _, _ = request_command(
                    76, 0, 0xFFFD, replacement_source_engine_id, command_width=0xFFFF)
                if remove_scope_rule_result != 1:
                    raise RuntimeError(f"OpenTTD rejected removal of temporary autoreplace rule: {remove_scope_rule_result}/{remove_scope_rule_error}")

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
                if state.server_epoch != previous_server_epoch:
                    raise RuntimeError("Map replacement unexpectedly changed the helper server epoch in the replay fixture")
                if state.calendar_year < 1900 or state.company_valid == 0:
                    raise RuntimeError("New random game did not publish its native date/company state")
                if (state.map_width, state.map_height, state.native_landscape) != (128, 128, 1):
                    raise RuntimeError(
                        f"Native new-game settings were not applied: map={state.map_width}x{state.map_height}, "
                        f"landscape={state.native_landscape}"
                    )
                stale_station_site = next((tile for tile in state.tiles[:state.tile_count]
                    if tile.tile_type == 0 and tile.slope == 0), None)
                if stale_station_site is None:
                    raise RuntimeError("Stale picker replay fixture could not find clear flat terrain after map replacement")
                stale_station_point = (stale_station_site.x, stale_station_site.y)
                stale_station_before = TileRecord.from_buffer_copy(bytes(stale_station_site))
                stale_station_cash = state.company_money
                stale_station_generation = previous_generation
                current_station_generation = state.map_generation
                stale_picker_argument = 2 | (1 << 17)
                stale_picker_result, stale_picker_error, _, _ = request_command(
                    135, stale_picker_argument, *stale_station_point, *stale_station_point,
                    expected_status=23, expected_map_generation=stale_station_generation)
                if (stale_picker_result != 0 or stale_picker_error != RAIL_STATION_MAP_CHANGED or
                        state.entity_count != 0 or state.map_generation != current_station_generation or
                        state.server_epoch != previous_server_epoch):
                    raise RuntimeError(
                        "Native station candidate probe accepted a generation captured before map replacement "
                        f"or lost its same-epoch fence: result={stale_picker_result}, error={stale_picker_error:#x}, "
                        f"generation={state.map_generation}, epoch={state.server_epoch}"
                    )
                for stale_quote_only in (True, False):
                    stale_argument = stale_picker_argument | ((1 << 16) if stale_quote_only else 0)
                    stale_result, stale_error, _, _ = request_command(
                        10, stale_argument, *stale_station_point, *stale_station_point,
                        station_id=0xFFFFFFFE, expected_map_generation=stale_station_generation)
                    if stale_result != 0 or stale_error != RAIL_STATION_MAP_CHANGED:
                        raise RuntimeError(
                            f"Native station {'quote' if stale_quote_only else 'build'} replay was not fenced "
                            f"after map replacement: result={stale_result}, error={stale_error:#x}"
                        )
                    request_snapshot(*stale_station_point)
                    stale_station_after = next((tile for tile in state.tiles[:state.tile_count]
                        if (tile.x, tile.y) == stale_station_point), None)
                    if (stale_station_after is None or tile_record_fields_differ(stale_station_before, stale_station_after) or
                            state.company_money != stale_station_cash or state.map_generation != current_station_generation or
                            state.server_epoch != previous_server_epoch):
                        raise RuntimeError(
                            f"Rejected stale station {'quote' if stale_quote_only else 'build'} mutated map/cash "
                            "or changed the same helper epoch"
                        )
                print(
                    f"PASS: stale native station probe/quote/build captured at map generation {stale_station_generation} "
                    f"were rejected after replacement to {current_station_generation} without changing helper epoch {previous_server_epoch}"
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
                request_file_page(1)
                scenario_load_result, scenario_load_error, _, _ = request_command(18, 1, 0, 0, filename="not_allowed.scn", directory=last_file_page_directory)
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
                clear_result, clear_error, _, _ = request_command(55, 0, *tree_to_clear_position)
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
                station_quote_result, station_quote_error, _, _ = request_command(
                    10, 4 | (1 << 16), station_rectangle[0][0], station_rectangle[0][1],
                    station_rectangle[5][0], station_rectangle[5][1]
                )
                if station_quote_result != 0 or station_quote_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local quote-only station request")
                tunnel_quote_result, tunnel_quote_error, _, _ = request_command(57, (1 << 16), terraform_tile[0], terraform_tile[1])
                if tunnel_quote_result != 0 or tunnel_quote_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local quote-only tunnel request")
                bridge_quote_result, bridge_quote_error, _, _ = request_command(58, (1 << 16), terraform_tile[0], terraform_tile[1], terraform_tile[0] + 1, terraform_tile[1])
                if bridge_quote_result != 0 or bridge_quote_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local quote-only bridge request")
                hq_result, hq_error, _, _ = request_command(54, 0, *hq_rectangle[0])
                if hq_result != 0 or hq_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local company HQ construction")
                loan_result, loan_error, _, _ = request_command(20, 0, 0, 0)
                repay_result, repay_error, _, _ = request_command(21, 0, 0, 0)
                if (loan_result != 0 or loan_error != NETWORK_COMMAND_NOT_SUPPORTED or
                        repay_result != 0 or repay_error != NETWORK_COMMAND_NOT_SUPPORTED):
                    raise RuntimeError("Dedicated mode accepted local loan command")
                rename_result, rename_error, _, _ = request_command(38, 0, 0, 0, filename="not allowed")
                if rename_result != 0 or rename_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local vehicle rename")
                company_rename_result, company_rename_error, _, _ = request_command(112, 0, 0, 0, filename="not allowed")
                president_rename_result, president_rename_error, _, _ = request_command(113, 0, 0, 0, filename="not allowed")
                if (company_rename_result != 0 or company_rename_error != NETWORK_COMMAND_NOT_SUPPORTED or
                        president_rename_result != 0 or president_rename_error != NETWORK_COMMAND_NOT_SUPPORTED):
                    raise RuntimeError("Dedicated mode accepted local company or president rename")
                new_game_result, new_game_error, _, _ = request_command(56, 0, 8, 8)  # StartNewGame
                if new_game_result != 0 or new_game_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local new-game request")
                company_option_result, company_option_error, _, _ = request_command(
                    67, 4, company_setting.value, 0, setting_name="company.engine_renew")
                if company_option_result != 0 or company_option_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a company setting without a local company")
                editor_result, editor_error, _, _ = request_command(
                    61, 0, 8, 8, command_width=1,
                    command_new_game_options={"landscape": 0, "starting_year": 1950})  # StartScenarioEditor
                if editor_result != 0 or editor_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local Scenario Editor request")
                autoreplace_result, autoreplace_error, _, _ = request_command(76, 0, 0, 0, command_width=1)
                group_flag_result, group_flag_error, _, _ = request_command(77, 1, 0, 0, command_width=1)
                if (autoreplace_result != 0 or autoreplace_error != NETWORK_COMMAND_NOT_SUPPORTED or
                        group_flag_result != 0 or group_flag_error != NETWORK_COMMAND_NOT_SUPPORTED):
                    raise RuntimeError("Dedicated mode accepted local autoreplace or vehicle-group settings")
                replace_quote_result, replace_quote_error, _, _ = request_command(108, 1 << 16, 0, 0)
                replace_now_result, replace_now_error, _, _ = request_command(108, 0, 0, 0)
                mass_quote_result, mass_quote_error, _, _ = request_command(109, 1 << 16, 0, 0)
                mass_replace_result, mass_replace_error, _, _ = request_command(109, 0, 0, 0)
                signal_line_quote_result, signal_line_quote_error, _, _ = request_command(
                    110, 1 << 16, 1, 1, 2, 1
                )
                signal_line_remove_result, signal_line_remove_error, _, _ = request_command(
                    111, 0, 1, 1, 2, 1
                )
                if (replace_quote_result != 0 or replace_quote_error != NETWORK_COMMAND_NOT_SUPPORTED or
                        replace_now_result != 0 or replace_now_error != NETWORK_COMMAND_NOT_SUPPORTED or
                        mass_quote_result != 0 or mass_quote_error != NETWORK_COMMAND_NOT_SUPPORTED or
                        mass_replace_result != 0 or mass_replace_error != NETWORK_COMMAND_NOT_SUPPORTED or
                        signal_line_quote_result != 0 or signal_line_quote_error != NETWORK_COMMAND_NOT_SUPPORTED or
                        signal_line_remove_result != 0 or signal_line_remove_error != NETWORK_COMMAND_NOT_SUPPORTED):
                    raise RuntimeError("Dedicated mode accepted a local autoreplace or signal-line request")
                group_parent_result, group_parent_error, _, _ = request_command(78, 0, 0, 0xFFFF)
                if group_parent_result != 0 or group_parent_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted local vehicle-group reparenting")
                newgrf_result, newgrf_error, _, _ = request_command(98, 0, 5, 0)
                if newgrf_result != 0 or newgrf_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local NewGRF configuration change")
                connect_result, connect_error, _, _ = request_command(105, 0, 0, 0, filename="127.0.0.1:3979")
                if connect_result != 0 or connect_error != NETWORK_COMMAND_NOT_SUPPORTED:
                    raise RuntimeError("Dedicated mode accepted a local multiplayer client join request")
                print("PASS: dedicated authority rejected local company/president/vehicle rename, StartNewGame, Scenario Editor, quote-only depots/docks/stops/stations/airports/tunnels/bridges, autoreplace setup/single/depot-mass quote and execution, signal-line quote/removal, group settings, reparenting and NewGRF edits")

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
                        cash_before_quote = state.company_money
                        quote_result, quote_error, quote_cost, _ = request_command(57, transport | (1 << 16), candidate.x, candidate.y)
                        if quote_result != 1 or quote_cost <= 0 or quote_error not in (0, 65535):
                            continue
                        request_snapshot(0, 0)
                        quote_tile = next((item for item in state.tiles[:state.tile_count]
                                           if (item.x, item.y) == (candidate.x, candidate.y)), None)
                        if quote_tile is None or quote_tile.tile_type != candidate.tile_type or state.company_money != cash_before_quote:
                            raise RuntimeError(f"Native {label} tunnel quote changed map or cash at {candidate.x},{candidate.y}")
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
                    print(f"PASS: native {label} tunnel QueryCost quote={quote_cost} returned without map/cash changes; built from {tunnel_start.x},{tunnel_start.y}, published {len(tunnel_portals)} portal tiles in-region, then removed through OpenTTD")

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
                        cash_before_quote = state.company_money
                        quote_result, quote_error, quote_cost, _ = request_command(58, packed | (1 << 16), *start, *end)
                        if quote_result != 1 or quote_cost <= 0 or quote_error not in (0, 65535):
                            continue
                        request_snapshot(0, 0)
                        quoted_tiles = {(item.x, item.y): item for item in state.tiles[:state.tile_count]}
                        bridge_span = [(x, y)
                                       for x in range(min(start[0], end[0]), max(start[0], end[0]) + 1)
                                       for y in range(min(start[1], end[1]), max(start[1], end[1]) + 1)]
                        changed_positions = [position for position in bridge_span
                                             if (position not in quoted_tiles or position not in current_tiles or
                                                 tile_record_fields_differ(current_tiles[position], quoted_tiles[position]))]
                        if changed_positions:
                            raise RuntimeError(f"Native {label} bridge quote changed map tiles {changed_positions[:4]}")
                        if state.company_money != cash_before_quote:
                            raise RuntimeError(f"Native {label} bridge quote changed company cash")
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
            for host_fixture_socket in (
                host_fixture_occupier,
                host_fixture_occupier_v6,
                host_fixture_admin_occupier,
                host_fixture_admin_occupier_v6,
            ):
                if host_fixture_socket is not None:
                    host_fixture_socket.close()
            if multiplayer_server_process is not None and multiplayer_server_process.poll() is None:
                multiplayer_server_process.terminate()
                try:
                    multiplayer_server_process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    multiplayer_server_process.kill()
                    multiplayer_server_process.wait()
            if multiplayer_server_stdout is not None:
                multiplayer_server_stdout.close()
            if multiplayer_server_stderr is not None:
                multiplayer_server_stderr.close()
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
            if args.online_content_only and not online_content_completed:
                stdout_tail = (temp_path / "stdout.log").read_bytes()[-12000:].decode("utf-8", errors="replace")
                stderr_tail = (temp_path / "stderr.log").read_bytes()[-12000:].decode("utf-8", errors="replace")
                staged_downloads = [f"{item.relative_to(temp_path)} ({item.stat().st_size} bytes, "
                                    f"sha256={hashlib.sha256(item.read_bytes()).hexdigest()})"
                                    for item in (temp_path / "content_download").rglob("*") if item.is_file()]
                if staged_downloads:
                    print("OpenTTD temporary downloads on failure: " + ", ".join(staged_downloads), file=sys.stderr)
                if stdout_tail:
                    print(f"OpenTTD stdout tail on online-content failure:\n{stdout_tail}", file=sys.stderr)
                if stderr_tail:
                    print(f"OpenTTD stderr tail on online-content failure:\n{stderr_tail}", file=sys.stderr)
            if args.file_catalogs_only and not file_catalogs_completed:
                stdout_tail = (temp_path / "stdout.log").read_bytes()[-8192:].decode("utf-8", errors="replace")
                stderr_tail = (temp_path / "stderr.log").read_bytes()[-8192:].decode("utf-8", errors="replace")
                print(f"OpenTTD stdout tail on file-catalog failure:\n{stdout_tail}", file=sys.stderr)
                print(f"OpenTTD stderr tail on file-catalog failure:\n{stderr_tail}", file=sys.stderr)
            if args.file_catalogs_only:
                fixture_path.unlink(missing_ok=True)
                nested_fixture_path.unlink(missing_ok=True)
                if heightmap_export_path is not None:
                    heightmap_export_path.unlink(missing_ok=True)
                for exported_heightmap in nested_heightmap_dir.glob(heightmap_export_name + ".*"):
                    exported_heightmap.unlink(missing_ok=True)
                nested_heightmap_dir.rmdir() if nested_heightmap_dir.exists() else None
                empty_scenario_fixture_path.unlink(missing_ok=True)
                scenario_fixture_path.unlink(missing_ok=True)
                nested_scenario_dir.rmdir() if nested_scenario_dir.exists() else None
    return 0


if __name__ == "__main__" and os.name == "nt":
    raise SystemExit(main())
