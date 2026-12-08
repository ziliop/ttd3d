import json
import os
import re
import struct
import tarfile
import zlib

TAR_PATH = r"C:\Users\marce\OneDrive\Documentos\OpenTTD\content_download\baseset\6f676678-OpenGFX2_Classic-0.9.tar"
OPENTTD_GRF_PATH = r"D:\Program Files\OpenTTD\baseset\openttd.grf"
OPENTTD_CFG_PATH = r"C:\Users\marce\OneDrive\Documentos\OpenTTD\openttd.cfg"
ENGLISH_LNG_PATH = r"D:\Program Files\OpenTTD\lang\english.lng"
OUT_DIR = r"d:\Projects\ttd3d\tools\extracted_openttd_ref"


def build_ttd_palette():
    """Generates a standard 256-entry TTD-compatible RGBA palette for 8bpp sprite preview."""
    pal = [(0, 0, 0, 0)]  # index 0 = transparent
    # Approximate standard TTD / OpenGFX2 8bpp palette bands for crisp visual inspection
    for i in range(1, 256):
        if i < 16:
            # Dark greys / blacks
            v = int((i / 15.0) * 235)
            pal.append((v, v, v, 255))
        elif i < 32:
            # Browns / earth
            t = (i - 16) / 15.0
            pal.append((int(70 + 130 * t), int(45 + 95 * t), int(25 + 55 * t), 255))
        elif i < 48:
            # Blues (water / sky)
            t = (i - 32) / 15.0
            pal.append((int(30 + 140 * t), int(60 + 150 * t), int(130 + 125 * t), 255))
        elif i < 64:
            # Greens (grass / trees)
            t = (i - 48) / 15.0
            pal.append((int(25 + 115 * t), int(75 + 155 * t), int(25 + 95 * t), 255))
        elif i < 80:
            # Olive / yellows
            t = (i - 64) / 15.0
            pal.append((int(90 + 155 * t), int(95 + 145 * t), int(30 + 80 * t), 255))
        elif i < 96:
            # Reds / bricks
            t = (i - 80) / 15.0
            pal.append((int(100 + 150 * t), int(30 + 100 * t), int(25 + 80 * t), 255))
        elif i < 112:
            # Cream / stone / tan
            t = (i - 96) / 15.0
            pal.append((int(130 + 120 * t), int(120 + 120 * t), int(100 + 120 * t), 255))
        elif i < 128:
            # Oranges / gold
            t = (i - 112) / 15.0
            pal.append((int(150 + 105 * t), int(80 + 140 * t), int(20 + 70 * t), 255))
        elif i < 198:
            # Mid tones & company colors
            band = (i - 128) // 12
            t = ((i - 128) % 12) / 11.0
            if band == 0:
                pal.append((int(40 + 180 * t), int(80 + 140 * t), int(160 + 90 * t), 255))
            elif band == 1:
                pal.append((int(160 + 90 * t), int(40 + 150 * t), int(40 + 150 * t), 255))
            elif band == 2:
                pal.append((int(50 + 160 * t), int(140 + 100 * t), int(60 + 140 * t), 255))
            elif band == 3:
                pal.append((int(150 + 100 * t), int(130 + 110 * t), int(40 + 130 * t), 255))
            elif band == 4:
                pal.append((int(110 + 120 * t), int(60 + 140 * t), int(140 + 100 * t), 255))
            else:
                v = int(60 + 185 * t)
                pal.append((v, v, v, 255))
        elif i < 206:
            # Company color 1 (blue)
            t = (i - 198) / 7.0
            pal.append((int(30 + 130 * t), int(70 + 140 * t), int(160 + 95 * t), 255))
        elif i < 214:
            # Company color 2 (yellow/orange)
            t = (i - 206) / 7.0
            pal.append((int(170 + 85 * t), int(110 + 125 * t), int(20 + 90 * t), 255))
        else:
            # Animated / bright / white
            v = min(255, int(140 + ((i - 214) / 41.0) * 115))
            pal.append((v, v, v, 255))
    return pal


PALETTE = build_ttd_palette()


def write_png_rgba(path, width, height, pixels):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)
        raw.extend(pixels[y * stride:(y + 1) * stride])

    def chunk(tag, data):
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack("!I", len(data)) + tag + data + struct.pack("!I", crc)

    ihdr = struct.pack("!IIBBBBB", width, height, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def decode_lz77_ttd(buf, expected_len):
    out = bytearray()
    i = 0
    n = len(buf)
    while i < n and len(out) < expected_len:
        code = buf[i]
        i += 1
        if code < 128:
            lit_len = code + 1
            out.extend(buf[i:i + lit_len])
            i += lit_len
        else:
            if i >= n:
                break
            b2 = buf[i]
            i += 1
            length = 16 - (code >> 3)
            offset = ((code & 0x07) << 8) | b2
            if offset == 0:
                offset = 1
            for _ in range(length):
                if len(out) >= expected_len:
                    break
                if offset <= len(out):
                    out.append(out[-offset])
                else:
                    out.append(0)
    return bytes(out)


def decode_tile_sprite(raw, width, height):
    """Decodes TTD chunked/tile 8bpp sprite (each row has uint16/uint32 offsets to transparent/opaque runs)."""
    rgba = bytearray(width * height * 4)
    if width <= 0 or height <= 0 or len(raw) < height * 2:
        return bytes(rgba)
    large = len(raw) > 65535
    hdr_sz = 4 if large else 2
    for y in range(height):
        off_pos = y * hdr_sz
        if off_pos + hdr_sz > len(raw):
            break
        row_off = struct.unpack_from("<I" if large else "<H", raw, off_pos)[0]
        p = row_off
        while p + 2 <= len(raw):
            if large:
                if p + 4 > len(raw):
                    break
                info_val = struct.unpack_from("<I", raw, p)[0]
                p += 4
                last = (info_val & 0x80000000) != 0
                count = info_val & 0xFFFF
                x_start = (info_val >> 16) & 0x7FFF
            else:
                count = raw[p]
                x_start = raw[p + 1]
                p += 2
                last = (count & 0x80) != 0
                count = count & 0x7F
            if p + count > len(raw):
                break
            for k in range(count):
                x = x_start + k
                if 0 <= x < width:
                    c = raw[p + k]
                    r, g, b, a = PALETTE[c]
                    idx = (y * width + x) * 4
                    rgba[idx:idx + 4] = bytes((r, g, b, a))
            p += count
            if last:
                break
    return bytes(rgba)


def decode_flat_sprite(raw, width, height, channels=1):
    rgba = bytearray(width * height * 4)
    for y in range(height):
        for x in range(width):
            pos = (y * width + x) * channels
            if pos + channels > len(raw):
                break
            idx = (y * width + x) * 4
            if channels == 1:
                r, g, b, a = PALETTE[raw[pos]]
                rgba[idx:idx + 4] = bytes((r, g, b, a))
            elif channels == 4:
                rgba[idx:idx + 4] = raw[pos:pos + 4]
    return bytes(rgba)


def parse_grf_v2(data):
    if data[:10] != b"\x00\x00GRF\x82\r\n\x1a\n":
        return {"error": "Not GRF v2"}
    off = struct.unpack_from("<I", data, 10)[0]
    comp_flag = data[14]
    data_start = 14 + off

    # 1. Parse sprite index table (before data_start) to map logical sprite -> data_id
    p = 15
    logical_sprites = {}
    logical_idx = 0
    while p < data_start:
        if p + 4 > data_start:
            break
        size = struct.unpack_from("<I", data, p)[0]
        p += 4
        if size == 0:
            break
        if p >= data_start:
            break
        stype = data[p]
        if stype == 0xFD:
            # Real sprite reference: uint32 data_id
            if p + 5 <= data_start:
                data_id = struct.unpack_from("<I", data, p + 1)[0]
                logical_sprites[logical_idx] = data_id
                logical_idx += 1
            p += size
        elif stype == 0xFF:
            # Pseudo-sprite
            logical_idx += 1
            p += size
        else:
            p += size

    # 2. Parse sprite data records starting at data_start
    sprites_by_id = {}
    p = data_start
    while p + 8 <= len(data):
        sid, sz = struct.unpack_from("<II", data, p)
        p += 8
        if sid == 0:
            break
        rec_end = p + sz
        if rec_end > len(data) or sz < 14:
            break
        info = data[p]
        zoom = data[p + 1]
        height, width, x_offs, y_offs = struct.unpack_from("<HHhh", data, p + 2)
        decomp_size = struct.unpack_from("<I", data, p + 10)[0]
        payload = data[p + 14:rec_end]
        if sid not in sprites_by_id or zoom == 0:
            sprites_by_id[sid] = {
                "sid": sid,
                "info": info,
                "zoom": zoom,
                "width": width,
                "height": height,
                "x_offs": x_offs,
                "y_offs": y_offs,
                "decomp_size": decomp_size,
                "payload": payload,
            }
        p = rec_end

    return {
        "comp_flag": comp_flag,
        "logical_count": logical_idx,
        "logical_to_data": logical_sprites,
        "data_records": sprites_by_id,
    }


def render_sprite_rgba(rec):
    w, h = rec["width"], rec["height"]
    if w == 0 or h == 0 or w > 512 or h > 512:
        return None
    raw = rec["payload"]
    info = rec["info"]
    # Try LZ77 if decomp_size > len(payload)
    if rec["decomp_size"] > len(raw) and rec["decomp_size"] < 4000000:
        raw = decode_lz77_ttd(raw, rec["decomp_size"])
    if info & 0x08:
        return decode_tile_sprite(raw, w, h)
    elif info & 0x04:
        return decode_flat_sprite(raw, w, h, 1)
    elif (info & 0x01) and (info & 0x02):
        return decode_flat_sprite(raw, w, h, 4)
    return None


def make_contact_sheet(sprites, indices, out_path, cols=16, cell=48):
    valid = []
    for idx in indices:
        rec = sprites.get(idx)
        if rec and rec["width"] > 0 and rec["height"] > 0:
            rgba = render_sprite_rgba(rec)
            if rgba:
                valid.append((idx, rec["width"], rec["height"], rgba))
    if not valid:
        return 0
    rows = (len(valid) + cols - 1) // cols
    sheet_w = cols * cell
    sheet_h = rows * cell
    canvas = bytearray([28, 34, 42, 255] * (sheet_w * sheet_h))
    for i, (idx, sw, sh, rgba) in enumerate(valid):
        r_idx = i // cols
        c_idx = i % cols
        ox = c_idx * cell + max(0, (cell - min(sw, cell)) // 2)
        oy = r_idx * cell + max(0, (cell - min(sh, cell)) // 2)
        copy_w = min(sw, cell)
        copy_h = min(sh, cell)
        for y in range(copy_h):
            for x in range(copy_w):
                src_i = (y * sw + x) * 4
                a = rgba[src_i + 3]
                if a > 0:
                    dst_i = ((oy + y) * sheet_w + (ox + x)) * 4
                    canvas[dst_i:dst_i + 4] = rgba[src_i:src_i + 4]
    write_png_rgba(out_path, sheet_w, sheet_h, canvas)
    return len(valid)


def extract_english_strings(lng_path):
    with open(lng_path, "rb") as f:
        data = f.read()
    # Extract readable ASCII phrases from OpenTTD compiled .lng
    strings = re.findall(rb"[A-Za-z0-9][A-Za-z0-9 \-\(\)\./,&':]{3,60}", data)
    decoded = [s.decode("ascii", errors="ignore") for s in strings]
    # Filter interesting categories
    keywords = ("Toolbar", "Rail", "Road", "Depot", "Station", "Signal", "Headquarters",
                "Stadium", "Church", "Office", "Coal", "Power", "Sawmill", "Forest",
                "Factory", "Farm", "Steel", "Iron", "Bus", "Truck", "Locomotive",
                "Wagon", "Finances", "Options", "Landscape", "Save", "Load", "Menu")
    hits = []
    seen = set()
    for s in decoded:
        if any(k.lower() in s.lower() for k in keywords) and s not in seen:
            seen.add(s)
            hits.append(s)
    return hits[:180]


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    summary = {}

    with tarfile.open(TAR_PATH, "r") as tf:
        for grf_name in [
            "OpenGFX2_Classic-0.9/ogfx21_base_8.grf",
            "OpenGFX2_Classic-0.9/ogfx2e_extra_8.grf",
            "OpenGFX2_Classic-0.9/ogfx2i_logos_8.grf",
        ]:
            parsed = parse_grf_v2(tf.extractfile(grf_name).read())
            summary[os.path.basename(grf_name)] = {
                "logical_sprites": parsed.get("logical_count", 0),
                "data_records": len(parsed.get("data_records", {})),
            }
            if grf_name.endswith("ogfx21_base_8.grf"):
                base_records = parsed["data_records"]
                # Build logical -> data record lookup
                logical_recs = {}
                for lidx, did in parsed["logical_to_data"].items():
                    if did in base_records:
                        logical_recs[lidx] = base_records[did]

                # Sample key sprite sheets by data_id / logical index
                sheets = {
                    "ui_toolbar_icons.png": make_contact_sheet(
                        base_records, list(range(650, 760)), os.path.join(OUT_DIR, "ui_toolbar_icons.png"), cols=16, cell=40),
                    "temperate_buildings_sample.png": make_contact_sheet(
                        base_records, list(range(1420, 1580)), os.path.join(OUT_DIR, "temperate_buildings_sample.png"), cols=12, cell=64),
                    "temperate_industries_sample.png": make_contact_sheet(
                        base_records, list(range(2010, 2170)), os.path.join(OUT_DIR, "temperate_industries_sample.png"), cols=12, cell=64),
                    "temperate_vehicles_sample.png": make_contact_sheet(
                        base_records, list(range(2800, 3160, 2)), os.path.join(OUT_DIR, "temperate_vehicles_sample.png"), cols=16, cell=48),
                }
                summary["contact_sheets_rendered"] = sheets

    with open(OPENTTD_GRF_PATH, "rb") as f:
        ottd_parsed = parse_grf_v2(f.read())
    summary["openttd.grf"] = {
        "logical_sprites": ottd_parsed.get("logical_count", 0),
        "data_records": len(ottd_parsed.get("data_records", {})),
    }

    summary["english_lng_sample"] = extract_english_strings(ENGLISH_LNG_PATH)[:60]
    with open(os.path.join(OUT_DIR, "openttd_inspection_summary.json"), "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)
    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
