"""Rebuild the cooked material used by native scene transparency controls."""

import unreal


PACKAGE = "/Game/Materials"
NAME = "M_TtdTransparency"


def main():
    asset_path = f"{PACKAGE}/{NAME}"
    if not unreal.EditorAssetLibrary.does_directory_exist(PACKAGE):
        unreal.EditorAssetLibrary.make_directory(PACKAGE)
    material = (unreal.EditorAssetLibrary.load_asset(asset_path)
                if unreal.EditorAssetLibrary.does_asset_exist(asset_path) else None)
    if not material:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME, PACKAGE, unreal.Material, unreal.MaterialFactoryNew()
        )
    if not material:
        raise RuntimeError(f"Could not create {asset_path}")

    material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    material.set_editor_property("translucency_lighting_mode", unreal.TranslucencyLightingMode.TLM_SURFACE)
    material.set_editor_property("used_with_instanced_static_meshes", True)

    editing = unreal.MaterialEditingLibrary
    editing.delete_all_material_expressions(material)
    color = editing.create_material_expression(material, unreal.MaterialExpressionVertexColor, -400, -80)
    opacity = editing.create_material_expression(material, unreal.MaterialExpressionScalarParameter, -400, 40)
    opacity.set_editor_property("parameter_name", "SceneOpacity")
    opacity.set_editor_property("default_value", 0.35)
    roughness = editing.create_material_expression(material, unreal.MaterialExpressionConstant, -400, 140)
    roughness.set_editor_property("r", 0.75)
    editing.connect_material_property(color, "", unreal.MaterialProperty.MP_BASE_COLOR)
    editing.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY)
    editing.connect_material_property(roughness, "", unreal.MaterialProperty.MP_ROUGHNESS)
    editing.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_asset(asset_path, only_if_is_dirty=False):
        raise RuntimeError(f"Could not save {asset_path}")
    print(f"Saved {asset_path}")


if __name__ == "__main__":
    main()
