import math
import os
import struct
import zlib
import unreal


def write_png_rgba(path, width, height, pixels):
    """Writes an RGBA8 PNG using pure Python stdlib (no PIL required)."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    raw = bytearray()
    row_stride = width * 4
    for y in range(height):
        raw.append(0)  # filter type 0
        start = y * row_stride
        raw.extend(pixels[start:start + row_stride])

    def chunk(tag, data):
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack("!I", len(data)) + tag + data + struct.pack("!I", crc)

    ihdr = struct.pack("!IIBBBBB", width, height, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def hash2d(ix, iy, seed):
    n = (ix * 374761393 + iy * 668265263 + seed * 1442695041) & 0x7FFFFFFF
    n = (n ^ (n >> 13)) * 1274126177 & 0x7FFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFF) / 65535.0


def tileable_noise(u, v, period, seed):
    x = u * period
    y = v * period
    ix = int(math.floor(x))
    iy = int(math.floor(y))
    fx = x - ix
    fy = y - iy
    sx = fx * fx * (3.0 - 2.0 * fx)
    sy = fy * fy * (3.0 - 2.0 * fy)

    ix0 = ix % period
    iy0 = iy % period
    ix1 = (ix0 + 1) % period
    iy1 = (iy0 + 1) % period

    a = hash2d(ix0, iy0, seed)
    b = hash2d(ix1, iy0, seed)
    c = hash2d(ix0, iy1, seed)
    d = hash2d(ix1, iy1, seed)
    return (a * (1.0 - sx) + b * sx) * (1.0 - sy) + (c * (1.0 - sx) + d * sx) * sy


def generate_height_to_normal(height_buf, size, strength):
    out = bytearray(size * size * 4)
    for y in range(size):
        ym = (y - 1) % size
        yp = (y + 1) % size
        for x in range(size):
            xm = (x - 1) % size
            xp = (x + 1) % size
            dx = (height_buf[y * size + xp] - height_buf[y * size + xm]) * strength
            dy = (height_buf[yp * size + x] - height_buf[ym * size + x]) * strength
            nx = -dx
            ny = -dy
            nz = 1.0
            inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
            r = max(0, min(255, int((nx * inv * 0.5 + 0.5) * 255.0)))
            g = max(0, min(255, int((ny * inv * 0.5 + 0.5) * 255.0)))
            b = max(0, min(255, int((nz * inv * 0.5 + 0.5) * 255.0)))
            idx = (y * size + x) * 4
            out[idx] = r
            out[idx + 1] = g
            out[idx + 2] = b
            out[idx + 3] = 255
    return out


def build_textures(out_dir):
    # 1. 512x512 tileable terrain detail. Keep the height field neutral so it
    # remains reusable for the normal map, but give the albedo natural pigment
    # variation instead of nearly-grey sine furrows across the whole map.
    t_size = 512
    terr_h = [0.0] * (t_size * t_size)
    terr_d = bytearray(t_size * t_size * 4)
    for y in range(t_size):
        v = y / float(t_size)
        for x in range(t_size):
            u = x / float(t_size)
            n1 = tileable_noise(u, v, 8, 11)
            n2 = tileable_noise(u, v, 24, 23)
            n3 = tileable_noise(u, v, 72, 37)
            n4 = tileable_noise(u, v, 144, 59)
            h = 0.34 * n1 + 0.29 * n2 + 0.21 * n3 + 0.16 * n4
            terr_h[y * t_size + x] = h
            # A restrained green/ochre bias breaks up the flat gray response
            # while keeping the source close to neutral for native tile tints.
            fine = n4 - 0.5
            soil = max(0.0, min(1.0, 0.52 * n1 + 0.31 * n2 + 0.17 * n3))
            base = 0.73 + 0.22 * h
            red = base + 0.045 * (soil - 0.5) - 0.018 * fine
            green = base + 0.030 * (0.55 - soil) + 0.012 * fine
            blue = base - 0.052 * (soil - 0.5) - 0.010 * fine
            idx = (y * t_size + x) * 4
            terr_d[idx] = max(0, min(255, int(red * 255.0)))
            terr_d[idx + 1] = max(0, min(255, int(green * 255.0)))
            terr_d[idx + 2] = max(0, min(255, int(blue * 255.0)))
            terr_d[idx + 3] = 255

    terr_n = generate_height_to_normal(terr_h, t_size, 1.8)
    p_terr_d = os.path.join(out_dir, "T_TerrainDetail_D.png")
    p_terr_n = os.path.join(out_dir, "T_TerrainDetail_N.png")
    write_png_rgba(p_terr_d, t_size, t_size, terr_d)
    write_png_rgba(p_terr_n, t_size, t_size, terr_n)

    size = 256

    # 1b. 256x256 Macro Landscape Variation Noise
    macro_d = bytearray(size * size * 4)
    for y in range(size):
        v = y / float(size)
        for x in range(size):
            u = x / float(size)
            m1 = tileable_noise(u, v, 4, 101)
            m2 = tileable_noise(u, v, 12, 113)
            h = 0.65 * m1 + 0.35 * m2
            val = max(175, min(255, int((0.82 + 0.18 * h) * 255.0)))
            idx = (y * size + x) * 4
            macro_d[idx] = val
            macro_d[idx + 1] = val
            macro_d[idx + 2] = val
            macro_d[idx + 3] = 255
    p_macro_d = os.path.join(out_dir, "T_MacroNoise.png")
    write_png_rgba(p_macro_d, size, size, macro_d)

    # 2. Asphalt Aggregate
    asp_h = [0.0] * (size * size)
    asp_d = bytearray(size * size * 4)
    for y in range(size):
        v = y / float(size)
        for x in range(size):
            u = x / float(size)
            n1 = tileable_noise(u, v, 16, 41)
            n2 = tileable_noise(u, v, 48, 53)
            n3 = tileable_noise(u, v, 96, 67)
            h = 0.30 * n1 + 0.35 * n2 + 0.35 * n3
            asp_h[y * size + x] = h
            val = max(180, min(255, int((0.82 + 0.18 * h) * 255.0)))
            idx = (y * size + x) * 4
            asp_d[idx] = val
            asp_d[idx + 1] = val
            asp_d[idx + 2] = val
            asp_d[idx + 3] = 255

    asp_n = generate_height_to_normal(asp_h, size, 2.2)
    p_asp_d = os.path.join(out_dir, "T_Asphalt_D.png")
    p_asp_n = os.path.join(out_dir, "T_Asphalt_N.png")
    write_png_rgba(p_asp_d, size, size, asp_d)
    write_png_rgba(p_asp_n, size, size, asp_n)

    # 3. Architectural Masonry / Stucco Micro-Grain
    arch_h = [0.0] * (size * size)
    arch_d = bytearray(size * size * 4)
    for y in range(size):
        v = y / float(size)
        row = int(v * 16.0)
        mortar_y = (v * 16.0) - row
        for x in range(size):
            u = x / float(size)
            u_off = u + (0.5 / 8.0 if (row & 1) else 0.0)
            col_f = (u_off * 8.0) % 1.0
            is_mortar = (mortar_y < 0.08) or (col_f < 0.05)
            grain = tileable_noise(u, v, 32, 79)
            h = (0.25 if is_mortar else 0.72) + 0.25 * grain
            arch_h[y * size + x] = h
            val = max(185, min(255, int((0.84 + 0.16 * h) * 255.0)))
            idx = (y * size + x) * 4
            arch_d[idx] = val
            arch_d[idx + 1] = val
            arch_d[idx + 2] = val
            arch_d[idx + 3] = 255

    arch_n = generate_height_to_normal(arch_h, size, 1.4)
    p_arch_d = os.path.join(out_dir, "T_ArchDetail_D.png")
    p_arch_n = os.path.join(out_dir, "T_ArchDetail_N.png")
    write_png_rgba(p_arch_d, size, size, arch_d)
    write_png_rgba(p_arch_n, size, size, arch_n)

    return {
        "T_TerrainDetail_D": (p_terr_d, False),
        "T_TerrainDetail_N": (p_terr_n, True),
        "T_MacroNoise": (p_macro_d, False),
        "T_Asphalt_D": (p_asp_d, False),
        "T_Asphalt_N": (p_asp_n, True),
        "T_ArchDetail_D": (p_arch_d, False),
        "T_ArchDetail_N": (p_arch_n, True),
    }


def import_textures(tex_files):
    tex_pkg = "/Game/Textures"
    if not unreal.EditorAssetLibrary.does_directory_exist(tex_pkg):
        unreal.EditorAssetLibrary.make_directory(tex_pkg)

    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    imported = {}
    for name, (fpath, is_normal) in tex_files.items():
        task = unreal.AssetImportTask()
        task.filename = fpath
        task.destination_path = tex_pkg
        task.destination_name = name
        task.replace_existing = True
        task.automated = True
        task.save = True
        asset_tools.import_asset_tasks([task])

        asset_path = f"{tex_pkg}/{name}"
        tex = unreal.EditorAssetLibrary.load_asset(asset_path)
        if tex:
            if is_normal:
                tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
                tex.set_editor_property("srgb", False)
            else:
                tex.set_editor_property("srgb", True)
            unreal.EditorAssetLibrary.save_asset(asset_path, only_if_is_dirty=False)
            imported[name] = tex
            print("IMPORTED_TEXTURE:", asset_path, "normal=", is_normal)
    return imported


def create_pbr_material(mat_name, diffuse_tex, normal_tex, roughness_val, specular_val, uv_tile, use_ism, two_sided, ambient_fill=0.0, macro_tex=None):
    pkg = "/Game/Materials"
    full_path = f"{pkg}/{mat_name}"
    if not unreal.EditorAssetLibrary.does_directory_exist(pkg):
        unreal.EditorAssetLibrary.make_directory(pkg)

    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    if unreal.EditorAssetLibrary.does_asset_exist(full_path):
        unreal.EditorAssetLibrary.delete_asset(full_path)
    mat = asset_tools.create_asset(mat_name, pkg, unreal.Material, unreal.MaterialFactoryNew())

    mat.set_editor_property("two_sided", two_sided)
    mat.set_editor_property("used_with_instanced_static_meshes", use_ism)

    mel = unreal.MaterialEditingLibrary

    vcol = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor, -520, -140)
    rough = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -320, 220)
    rough.set_editor_property("r", roughness_val)
    spec = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -320, 300)
    spec.set_editor_property("r", specular_val)

    if diffuse_tex is not None:
        tex_coord = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -820, 20)
        tex_coord.set_editor_property("u_tiling", uv_tile)
        tex_coord.set_editor_property("v_tiling", uv_tile)

        diff_sample = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample, -520, 20)
        diff_sample.set_editor_property("texture", diffuse_tex)
        mel.connect_material_expressions(tex_coord, "", diff_sample, "UVs")

        mul = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -240, -60)
        mel.connect_material_expressions(vcol, "", mul, "A")
        mel.connect_material_expressions(diff_sample, "", mul, "B")
        base_expr = mul
    else:
        base_expr = vcol

    if macro_tex is not None:
        macro_uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -820, -260)
        macro_uv.set_editor_property("u_tiling", 0.12)
        macro_uv.set_editor_property("v_tiling", 0.12)

        macro_sample = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample, -520, -260)
        macro_sample.set_editor_property("texture", macro_tex)
        mel.connect_material_expressions(macro_uv, "", macro_sample, "UVs")

        mul_macro = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -80, -120)
        mel.connect_material_expressions(base_expr, "", mul_macro, "A")
        mel.connect_material_expressions(macro_sample, "", mul_macro, "B")
        base_expr = mul_macro

    mel.connect_material_property(base_expr, "", unreal.MaterialProperty.MP_BASE_COLOR)

    if ambient_fill > 0.0:
        fill_const = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -240, -220)
        fill_const.set_editor_property("r", ambient_fill)
        fill_mul = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -60, -180)
        mel.connect_material_expressions(base_expr, "", fill_mul, "A")
        mel.connect_material_expressions(fill_const, "", fill_mul, "B")
        mel.connect_material_property(fill_mul, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)

    if normal_tex is not None:
        tex_coord_n = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -820, 180)
        tex_coord_n.set_editor_property("u_tiling", uv_tile)
        tex_coord_n.set_editor_property("v_tiling", uv_tile)

        norm_sample = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample, -520, 180)
        norm_sample.set_editor_property("texture", normal_tex)
        norm_sample.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
        mel.connect_material_expressions(tex_coord_n, "", norm_sample, "UVs")
        mel.connect_material_property(norm_sample, "", unreal.MaterialProperty.MP_NORMAL)

    mel.connect_material_property(rough, "", unreal.MaterialProperty.MP_ROUGHNESS)
    mel.connect_material_property(spec, "", unreal.MaterialProperty.MP_SPECULAR)

    mel.recompile_material(mat)
    saved = unreal.EditorAssetLibrary.save_asset(full_path, only_if_is_dirty=False)
    print("SAVED_MATERIAL:", full_path, saved)


def create_ghost_material():
    pkg = "/Game/Materials"
    mat_name = "M_TtdGhost"
    full_path = f"{pkg}/{mat_name}"
    if not unreal.EditorAssetLibrary.does_directory_exist(pkg):
        unreal.EditorAssetLibrary.make_directory(pkg)

    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    if unreal.EditorAssetLibrary.does_asset_exist(full_path):
        unreal.EditorAssetLibrary.delete_asset(full_path)
    mat = asset_tools.create_asset(mat_name, pkg, unreal.Material, unreal.MaterialFactoryNew())

    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    mel = unreal.MaterialEditingLibrary
    ghost_col = mel.create_material_expression(mat, unreal.MaterialExpressionVectorParameter, -420, -100)
    ghost_col.set_editor_property("parameter_name", "GhostColor")
    ghost_col.set_editor_property("default_value", unreal.LinearColor(0.15, 0.95, 0.45, 1.0))

    fill_const = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -420, 40)
    fill_const.set_editor_property("r", 0.55)
    emissive_mul = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -180, -40)
    mel.connect_material_expressions(ghost_col, "", emissive_mul, "A")
    mel.connect_material_expressions(fill_const, "", emissive_mul, "B")

    opacity_param = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, -420, 140)
    opacity_param.set_editor_property("parameter_name", "GhostOpacity")
    opacity_param.set_editor_property("default_value", 0.52)

    mel.connect_material_property(ghost_col, "", unreal.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(emissive_mul, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.connect_material_property(opacity_param, "", unreal.MaterialProperty.MP_OPACITY)

    mel.recompile_material(mat)
    saved = unreal.EditorAssetLibrary.save_asset(full_path, only_if_is_dirty=False)
    print("SAVED_MATERIAL:", full_path, saved)


def main():
    out_dir = r"d:\Projects\ttd3d\ue_project\Intermediate\GeneratedTextures"
    tex_files = build_textures(out_dir)
    textures = import_textures(tex_files)

    create_pbr_material(
        "M_TtdTerrain",
        textures.get("T_TerrainDetail_D"),
        textures.get("T_TerrainDetail_N"),
        roughness_val=0.88,
        specular_val=0.25,
        uv_tile=1.0,
        use_ism=False,
        two_sided=False,
        macro_tex=textures.get("T_MacroNoise"),
    )
    create_pbr_material(
        "M_TtdRoad",
        textures.get("T_Asphalt_D"),
        textures.get("T_Asphalt_N"),
        roughness_val=0.72,
        specular_val=0.35,
        uv_tile=0.5,
        use_ism=False,
        two_sided=False,
    )
    create_pbr_material(
        "M_TtdBuilding",
        textures.get("T_ArchDetail_D"),
        None,
        roughness_val=0.65,
        specular_val=0.40,
        uv_tile=1.0,
        use_ism=True,
        two_sided=False,
        ambient_fill=0.16,
    )
    create_pbr_material(
        "M_TtdVehicle",
        None,
        None,
        roughness_val=0.28,
        specular_val=0.65,
        uv_tile=1.0,
        use_ism=True,
        two_sided=False,
        ambient_fill=0.12,
    )
    create_pbr_material(
        "M_TtdVertexColor",
        textures.get("T_ArchDetail_D"),
        None,
        roughness_val=0.70,
        specular_val=0.35,
        uv_tile=1.0,
        use_ism=True,
        two_sided=False,
        ambient_fill=0.16,
    )
    create_ghost_material()


if __name__ == "__main__":
    main()
