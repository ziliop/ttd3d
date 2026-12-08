"""Regenerate and import only the terrain textures used by M_TtdTerrain."""
import importlib.util
import os

import unreal


SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
GENERATOR_PATH = os.path.join(SCRIPT_DIR, "create_materials.py")
OUTPUT_DIR = os.path.join(os.path.dirname(SCRIPT_DIR), "Intermediate", "GeneratedTextures")

spec = importlib.util.spec_from_file_location("ttd3d_material_generator", GENERATOR_PATH)
generator = importlib.util.module_from_spec(spec)
spec.loader.exec_module(generator)
generated = generator.build_textures(OUTPUT_DIR)

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
for name in ("T_TerrainDetail_D", "T_TerrainDetail_N", "T_MacroNoise"):
    source_path, is_normal = generated[name]
    task = unreal.AssetImportTask()
    task.filename = source_path
    task.destination_path = "/Game/Textures"
    task.destination_name = name
    task.replace_existing = True
    task.automated = True
    task.save = True
    asset_tools.import_asset_tasks([task])

    asset_path = "/Game/Textures/" + name
    texture = unreal.EditorAssetLibrary.load_asset(asset_path)
    if not texture:
        raise RuntimeError("Terrain texture import did not produce " + asset_path)
    if is_normal:
        texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        texture.set_editor_property("srgb", False)
    else:
        texture.set_editor_property("srgb", True)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
        raise RuntimeError("Could not save " + asset_path)
    unreal.log_warning("TTD3D_TERRAIN_TEXTURE_UPDATED=" + asset_path)

unreal.log_warning("TTD3D_TERRAIN_TEXTURE_REBUILD_COMPLETE")
