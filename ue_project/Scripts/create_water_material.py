"""Create the dedicated OpenTTD water surface material without touching other assets."""
import unreal


ASSET_PATH = "/Game/Materials/M_TtdWater"
if unreal.EditorAssetLibrary.does_asset_exist(ASSET_PATH):
    unreal.log_warning("TTD3D_WATER_MATERIAL_EXISTS=" + ASSET_PATH)
else:
    unreal.EditorAssetLibrary.make_directory("/Game/Materials")
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    material = tools.create_asset(
        "M_TtdWater", "/Game/Materials", unreal.Material, unreal.MaterialFactoryNew())
    if not material:
        raise RuntimeError("Could not create " + ASSET_PATH)

    material.set_editor_property("two_sided", False)
    editing = unreal.MaterialEditingLibrary
    vertex_color = editing.create_material_expression(
        material, unreal.MaterialExpressionVertexColor, -500, 0)
    roughness = editing.create_material_expression(
        material, unreal.MaterialExpressionConstant, -240, 180)
    roughness.set_editor_property("r", 0.22)
    specular = editing.create_material_expression(
        material, unreal.MaterialExpressionConstant, -240, 260)
    specular.set_editor_property("r", 0.82)

    normal = unreal.load_asset("/Game/Textures/T_TerrainDetail_N")
    if not normal:
        raise RuntimeError("Missing terrain normal texture")
    uv = editing.create_material_expression(
        material, unreal.MaterialExpressionTextureCoordinate, -720, 160)
    uv.set_editor_property("u_tiling", 8.0)
    uv.set_editor_property("v_tiling", 8.0)
    normal_sample = editing.create_material_expression(
        material, unreal.MaterialExpressionTextureSample, -470, 360)
    normal_sample.set_editor_property("texture", normal)
    normal_sample.set_editor_property(
        "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)

    editing.connect_material_expressions(uv, "", normal_sample, "UVs")
    editing.connect_material_property(
        vertex_color, "", unreal.MaterialProperty.MP_BASE_COLOR)
    editing.connect_material_property(
        normal_sample, "RGB", unreal.MaterialProperty.MP_NORMAL)
    editing.connect_material_property(
        roughness, "", unreal.MaterialProperty.MP_ROUGHNESS)
    editing.connect_material_property(
        specular, "", unreal.MaterialProperty.MP_SPECULAR)
    editing.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(material):
        raise RuntimeError("Could not save " + ASSET_PATH)
    unreal.log_warning("TTD3D_WATER_MATERIAL_CREATED=" + ASSET_PATH)
