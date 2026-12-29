#!/usr/bin/env python3
"""
extract_plex_assets.py (Phase 4 & 5)
Extracts authentic original Windows Longhorn Build 4011 (6.0.4011.0) assets directly from:
  - plex.msstyles (PE RT_BITMAP + RSF1 BLOB PNGs)
  - msgina.dll (WIM 0x49A: Turn Off / Log Off dialog BITMAP 20142 & 20150)
  - SHELL32.DLL (0x50F), explorer.exe (0xA7C), mydocs.dll (0x1C96) 48x48 32-bpp shell icons
  - INSTALL.WIM wallpapers, 48x48 User Account Pictures, cursor schemes (.cur), and system sounds (.wav)
and generates plex_assets_meta.h with verified NORMALBLUE SIZINGMARGINS & IMAGECOUNT.
"""
import io
import os
import shutil
import struct
import subprocess
import tempfile
from PIL import Image

BASE = "/workspace/longhorn4011"
MSSTYLES = f"{BASE}/plex/plex.msstyles"
WIM = f"{BASE}/dl/rar/Windows Longhorn build 4011/SOURCES/INSTALL.WIM"
AUDIT_WIM = f"{BASE}/phase4_audit/wim"
AUDIT_DEEP = f"{BASE}/phase4_audit/deep"
AUDIT_ICONS = f"{BASE}/phase4_audit/shell32_icons"
OUT_DIR = f"{BASE}/lh_compositor/assets"
META_H = f"{BASE}/lh_compositor/plex_assets_meta.h"

# Verified against /workspace/longhorn4011/plex/ini/NORMALBLUE.ini
PLEX_ASSETS = [
    ("caption",                230, 2, 31, 34, 23,  6, (255, 0, 255)),
    ("frame_left",             239, 2,  3,  0,  0,  0, None),
    ("frame_right",            240, 2,  0,  3,  0,  0, None),
    ("frame_bottom",           238, 2,  8,  8,  0,  3, None),
    ("btn_close",              232, 8,  3,  3,  3,  3, (255, 0, 255)),
    ("btn_close_glyph",        235, 8,  0,  0,  0,  0, (255, 0, 255)),
    ("btn_min",                258, 8,  5,  2,  5,  2, (255, 0, 255)),
    ("btn_min_glyph",          261, 8,  0,  0,  0,  0, (255, 0, 255)),
    ("btn_max",                247, 8,  2,  2,  2,  2, (255, 0, 255)),
    ("btn_max_glyph",          250, 8,  0,  0,  0,  0, (255, 0, 255)),
    ("btn_restore",            247, 8,  2,  2,  2,  2, (255, 0, 255)),
    ("btn_restore_glyph",      267, 8,  0,  0,  0,  0, (255, 0, 255)),
    ("taskbar_bg",             202, 1,  0,  0, 16, 12, None),
    ("taskbar_btn",            301, 6,  4,  4, 16, 12, None),
    ("start_btn",              289, 3,  6, 13,  4,  2, None),
    ("tray_bg",                312, 1,  2,  0, 16, 12, (255, 0, 0)),
    # StartPanel
    ("start_userpane",         185, 1, 59, 60, 62,  0, (255, 0, 255)),
    ("start_proglist",         183, 1,  2,153,  3,  0, None),
    ("start_placeslist",       181, 1,172,  7,  3,  1, None),
    ("start_logoff",           175, 1, 49, 47,  0, 38, (255, 0, 255)),
    ("start_moreprog",         178, 1,  3,  0,  0,  1, None),
    ("start_progsep",          184, 1,  0,  0,  0,  0, None),
    ("start_placessep",        182, 1,  0,  0,  0,  0, None),
    # Phase 4: StartPanel extras & Menu (Popup Context Menu)
    ("start_userpic_frame",    186, 1,  6, 10,  6, 10, (255, 0, 255)),
    ("start_logoff_btn",       176, 1,  0,  0,  0,  0, (255, 0, 255)),
    ("start_logoff_btn_hot",   177, 1,  0,  0,  0,  0, (255, 0, 255)),
    ("start_moreprog_arrow",   179, 1,  0,  0,  0,  0, (255, 0, 255)),
    ("start_moreprog_arrow_hot",180,1,  0,  0,  0,  0, (255, 0, 255)),
    ("menu_bg",                276, 1,  0,  0,  0,  0, None),
    ("menu_border",            277, 1,  3,  3,  3,  3, None),
    ("menu_item",              278, 5,  5,  5,  5,  5, (255, 0, 255)),
    ("menu_sep",               279, 1,  0,  0,  0,  0, (255, 0, 255)),
    ("menu_check",             280, 2,  0,  0,  0,  0, (255, 0, 255)),
]

SIDEBAR_RSF_ASSETS = [
    ("sidebar_back",           316,  0,  0,  0,  0),
    ("sidebar_titleback",      315,  4,  4,  2,  2),
    ("sidebar_tilehdr",        332,  1,  1,  1,  1),
    ("sidebar_tilesizer",      339,  4,  4,  0,  0),
    ("sidebar_task_normal",    328,  4,  4,  4,  4),
    ("sidebar_task_hot",       329,  4,  4,  4,  4),
    ("sidebar_task_sel",       330,  4,  4,  4,  4),
    ("sidebar_clock_bg",       353,  0,  0,  0,  0),
    ("sidebar_clock_glass",    354,  0,  0,  0,  0),
    ("sidebar_btn",            370,  6,  6,  6,  6),
    ("sidebar_btn_hot",        371,  6,  6,  6,  6),
    ("sidebar_chevron_up",     337,  0,  0,  0,  0),
    ("sidebar_chevron_down",   338,  0,  0,  0,  0),
    ("sidebar_flyout_top",     342,  6,  6,  4,  4),
    ("sidebar_flyout_bot",     344,  6,  6,  4,  4),
]

def load_pe_resources(pe_path):
    data = open(pe_path, "rb").read()
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[pe_off:pe_off+4] == b"PE\x00\x00"
    nsec = struct.unpack_from("<H", data, pe_off + 6)[0]
    opt_sz = struct.unpack_from("<H", data, pe_off + 20)[0]
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]
    dd_off = opt_off + (96 if magic == 0x10B else 112)
    rsrc_rva, _ = struct.unpack_from("<II", data, dd_off + 2 * 8)
    sec_off = opt_off + opt_sz
    secs = []
    for i in range(nsec):
        s = sec_off + i * 40
        vsz, va, rsz, ra = struct.unpack_from("<IIII", data, s + 8)
        secs.append((va, max(vsz, rsz), ra))
    def rva_to_off(rva):
        for va, sz, ra in secs:
            if va <= rva < va + sz:
                return ra + (rva - va)
        raise ValueError(f"RVA 0x{rva:X} not found")
    rsrc_base = rva_to_off(rsrc_rva)
    def read_dir(off):
        n_named, n_id = struct.unpack_from("<HH", data, off + 12)
        p = off + 16
        return [struct.unpack_from("<II", data, p + i*8) for i in range(n_named + n_id)]
    def read_rsrc_name(name_id):
        if not (name_id & 0x80000000): return name_id
        off = rsrc_base + (name_id & 0x7FFFFFFF)
        clen = struct.unpack_from("<H", data, off)[0]
        return data[off+2:off+2+clen*2].decode("utf-16le", errors="replace")
    bitmaps, blobs = {}, {}
    for type_id, sub1 in read_dir(rsrc_base):
        if not (sub1 & 0x80000000): continue
        tname = read_rsrc_name(type_id)
        if tname not in (2, "BLOB"): continue
        target = bitmaps if tname == 2 else blobs
        for res_id, sub2 in read_dir(rsrc_base + (sub1 & 0x7FFFFFFF)):
            if not (sub2 & 0x80000000): continue
            for _, sub3 in read_dir(rsrc_base + (sub2 & 0x7FFFFFFF)):
                if sub3 & 0x80000000: continue
                d_rva, d_sz = struct.unpack_from("<II", data, rsrc_base + sub3)
                d_off = rva_to_off(d_rva)
                target[res_id] = data[d_off:d_off+d_sz]
                break
    return bitmaps, blobs

def dib_to_bgra32(dib_bytes, key_rgb):
    hdr_sz = struct.unpack_from("<I", dib_bytes, 0)[0]
    w, h = struct.unpack_from("<ii", dib_bytes, 4)
    _, bpp, comp = struct.unpack_from("<HHI", dib_bytes, 12)
    if comp != 0 or bpp <= 8:
        clr_used = struct.unpack_from("<I", dib_bytes, 32)[0]
        pal_cnt = clr_used if clr_used else (1 << bpp)
        bf = struct.pack("<2sIHHI", b"BM", 14 + len(dib_bytes), 0, 0, 14 + hdr_sz + pal_cnt * 4)
        im = Image.open(io.BytesIO(bf + dib_bytes)).convert("RGBA")
        w2, h2, bgra = pil_to_bgra32(im)
        if key_rgb:
            ba = bytearray(bgra)
            kr, kg, kb = key_rgb
            for i in range(0, len(ba), 4):
                if ba[i] == kb and ba[i+1] == kg and ba[i+2] == kr:
                    ba[i] = ba[i+1] = ba[i+2] = ba[i+3] = 0
            bgra = bytes(ba)
        return w2, h2, bgra
    assert comp == 0 and bpp in (24, 32), f"Unsupported DIB: bpp={bpp} comp={comp}"
    topdown = h < 0
    ah = abs(h)
    clr_used = struct.unpack_from("<I", dib_bytes, 32)[0]
    pal_count = (clr_used if clr_used else (1 << bpp)) if bpp <= 8 else 0
    pal_off = hdr_sz
    px_off = hdr_sz + pal_count * 4
    src_stride = ((w * bpp + 31) // 32) * 4

    has_real_alpha = False
    if bpp == 32:
        for y in range(ah):
            row = dib_bytes[px_off + y * src_stride : px_off + y * src_stride + w * 4]
            if any(a != 255 for a in row[3::4]):
                has_real_alpha = True
                break

    out = bytearray(w * ah * 4)
    for y in range(ah):
        sy = y if topdown else (ah - 1 - y)
        srow = px_off + sy * src_stride
        drow = y * w * 4
        if bpp == 4:
            for x in range(w):
                byte = dib_bytes[srow + (x >> 1)]
                idx = (byte >> 4) if (x & 1) == 0 else (byte & 0xF)
                b = dib_bytes[pal_off + idx*4]
                g = dib_bytes[pal_off + idx*4 + 1]
                r = dib_bytes[pal_off + idx*4 + 2]
                a = 0 if (key_rgb and (r, g, b) == key_rgb) else 255
                if a == 0: b = g = r = 0
                out[drow + x*4 : drow + x*4 + 4] = bytes((b, g, r, a))
        elif bpp == 8:
            for x in range(w):
                idx = dib_bytes[srow + x]
                b = dib_bytes[pal_off + idx*4]
                g = dib_bytes[pal_off + idx*4 + 1]
                r = dib_bytes[pal_off + idx*4 + 2]
                a = 0 if (key_rgb and (r, g, b) == key_rgb) else 255
                if a == 0: b = g = r = 0
                out[drow + x*4 : drow + x*4 + 4] = bytes((b, g, r, a))
        elif bpp == 24:
            for x in range(w):
                b = dib_bytes[srow + x*3]
                g = dib_bytes[srow + x*3 + 1]
                r = dib_bytes[srow + x*3 + 2]
                a = 0 if (key_rgb and (r, g, b) == key_rgb) else 255
                if a == 0: b = g = r = 0
                out[drow + x*4 : drow + x*4 + 4] = bytes((b, g, r, a))
        else:
            for x in range(w):
                b = dib_bytes[srow + x*4]
                g = dib_bytes[srow + x*4 + 1]
                r = dib_bytes[srow + x*4 + 2]
                a = dib_bytes[srow + x*4 + 3] if has_real_alpha else 255
                if key_rgb and (r, g, b) == key_rgb:
                    a = 0; b = g = r = 0
                out[drow + x*4 : drow + x*4 + 4] = bytes((b, g, r, a))
    return w, ah, bytes(out)

def rsf_blob_to_bgra32(blob_bytes):
    png_off = blob_bytes.find(b"\x89PNG\r\n\x1a\n")
    assert png_off >= 0
    im = Image.open(io.BytesIO(blob_bytes[png_off:])).convert("RGBA")
    return pil_to_bgra32(im)

def pil_to_bgra32(im):
    im = im.convert("RGBA")
    w, h = im.size
    rgba = im.tobytes()
    out = bytearray(w * h * 4)
    out[0::4] = rgba[2::4]
    out[1::4] = rgba[1::4]
    out[2::4] = rgba[0::4]
    out[3::4] = rgba[3::4]
    return w, h, bytes(out)

def write_bgra32_bmp(path, w, h, topdown_bgra):
    row_sz = w * 4
    img_sz = row_sz * h
    bf = struct.pack("<2sIHHI", b"BM", 54 + img_sz, 0, 0, 54)
    bi = struct.pack("<IiiHHIIiiII", 40, w, h, 1, 32, 0, img_sz, 2835, 2835, 0, 0)
    with open(path, "wb") as f:
        f.write(bf); f.write(bi)
        for y in range(h - 1, -1, -1):
            f.write(topdown_bgra[y * row_sz : (y + 1) * row_sz])

def write_rgb24_bmp(path, im):
    im = im.convert("RGB")
    im.save(path, format="BMP")

def main():
    for sub in ["", "cursors", "sounds", "icons", "wallpapers", "userpics"]:
        os.makedirs(os.path.join(OUT_DIR, sub) if sub else OUT_DIR, exist_ok=True)

    bitmaps, blobs = load_pe_resources(MSSTYLES)
    meta_rows = []

    for name, res_id, states, ml, mr, mt, mb, key_rgb in PLEX_ASSETS:
        w, h, bgra = dib_to_bgra32(bitmaps[res_id], key_rgb)
        out_path = os.path.join(OUT_DIR, f"{name}.bmp")
        write_bgra32_bmp(out_path, w, h, bgra)
        meta_rows.append((name, res_id, w, h, states, h // states, ml, mr, mt, mb))

    for name, res_id, ml, mr, mt, mb in SIDEBAR_RSF_ASSETS:
        w, h, bgra = rsf_blob_to_bgra32(blobs[res_id])
        out_path = os.path.join(OUT_DIR, f"{name}.bmp")
        write_bgra32_bmp(out_path, w, h, bgra)
        meta_rows.append((name, res_id, w, h, 1, h, ml, mr, mt, mb))

    # msgina.dll authentic Turn Off / Log Off dialog bitmaps (WIM 0x49A)
    mg_bmps, _ = load_pe_resources(f"{AUDIT_DEEP}/msgina.dll")
    for name, res_id, states, key_rgb in [
        ("msgina_bg",   20142, 1,  None),
        ("msgina_btns", 20150, 10, (255, 0, 255)),
    ]:
        w, h, bgra = dib_to_bgra32(mg_bmps[res_id], key_rgb)
        out_path = os.path.join(OUT_DIR, f"{name}.bmp")
        write_bgra32_bmp(out_path, w, h, bgra)
        meta_rows.append((name, res_id, w, h, states, h // states, 0, 0, 0, 0))

    # Authentic 48x48 32-bpp Shell Icons from SHELL32.DLL / explorer.exe / mydocs.dll
    # Check existing extracted PNGs in phase4_audit/shell32_icons or extract directly
    shell_icon_map = [
        ("computer",      f"{AUDIT_ICONS}/explorer_grp_100.png"),
        ("documents",     f"{AUDIT_ICONS}/mydocs_grp_100.png"),
        ("network",       f"{AUDIT_ICONS}/grp_18.png"),
        ("recycle_empty", f"{AUDIT_ICONS}/grp_32.png"),
        ("recycle_full",  f"{AUDIT_ICONS}/grp_33.png"),
        ("control_panel", f"{AUDIT_ICONS}/grp_137.png"),
        ("folder",        f"{AUDIT_ICONS}/grp_4.png"),
        ("document",      f"{AUDIT_ICONS}/grp_1.png"),
        ("search",        f"{AUDIT_ICONS}/grp_23.png"),
        ("run",           f"{AUDIT_ICONS}/grp_25.png"),
        ("shutdown",      f"{AUDIT_ICONS}/grp_28.png"),
        ("logoff",        f"{AUDIT_ICONS}/grp_45.png"),
        ("settings",      f"{AUDIT_ICONS}/grp_274.png"),
        ("desktop",       f"{AUDIT_ICONS}/grp_16.png"),
    ]
    # Find actual filenames in AUDIT_ICONS
    avail = os.listdir(AUDIT_ICONS)
    def find_icon_file(prefix, gid):
        for fn in avail:
            if fn.startswith(f"{prefix}_g{gid}_") or fn == f"{prefix}_g{gid}.png" or fn == f"g{gid:04d}.png" or fn == f"g{gid}.png":
                return os.path.join(AUDIT_ICONS, fn)
        return None

    icon_count = 0
    for name, direct_path in shell_icon_map:
        src = direct_path if os.path.exists(direct_path) else None
        if not src:
            # try matching g<id>
            gid = direct_path.split("_g")[1].split(".")[0]
            pref = os.path.basename(direct_path).split("_g")[0]
            for fn in avail:
                if (pref == "shell32" and (fn == f"g{gid}.png" or fn.startswith(f"g{int(gid):04d}") or fn == f"shell32_g{gid}.png")) or (pref in fn and f"g{gid}" in fn):
                    src = os.path.join(AUDIT_ICONS, fn); break
        if src and os.path.exists(src):
            im = Image.open(src).convert("RGBA")
            if im.size != (48, 48):
                im = im.resize((48, 48), Image.Resampling.LANCZOS)
            w, h, bgra = pil_to_bgra32(im)
            write_bgra32_bmp(os.path.join(OUT_DIR, "icons", f"{name}.bmp"), w, h, bgra)
            icon_count += 1
        else:
            print("  [WARN] missing icon:", name, direct_path)
    print(f"Extracted {icon_count}/{len(shell_icon_map)} authentic 48x48 shell icons")

    # Authentic Wallpapers from INSTALL.WIM (stored as 24-bpp BMPs in assets/wallpapers/)
    # Bliss.bmp is already assets/wallpaper.bmp (1280x1024)
    wp_list = [
        ("Ascent.bmp",          f"{AUDIT_WIM}/Ascent.jpg"),
        ("Autumn.bmp",          f"{AUDIT_WIM}/Autumn.jpg"),
        ("Azul.bmp",            f"{AUDIT_WIM}/Azul.jpg"),
        ("Crystal.bmp",         f"{AUDIT_WIM}/Crystal.jpg"),
        ("Red_moon_desert.bmp", f"{AUDIT_WIM}/Red_moon_desert.jpg"),
        ("Ripple.bmp",          f"{AUDIT_WIM}/Ripple.jpg"),
        ("Vortec_space.bmp",    f"{AUDIT_WIM}/Vortec_space.jpg"),
    ]
    for dst_name, src in wp_list:
        if os.path.exists(src):
            write_rgb24_bmp(os.path.join(OUT_DIR, "wallpapers", dst_name), Image.open(src))
    print(f"Extracted {len(wp_list)} additional authentic wallpapers (+ Bliss.bmp default)")

    # Authentic 48x48 User Account Pictures from INSTALL.WIM
    up_list = ["astronaut.bmp", "airplane.bmp", "cat.bmp", "chess.bmp", "dog.bmp",
               "frog.bmp", "guitar.bmp", "skater.bmp", "snowflake.bmp", "guest.bmp"]
    up_ok = 0
    for fn in up_list:
        src = os.path.join(AUDIT_WIM, fn)
        if os.path.exists(src):
            w, h, bgra = pil_to_bgra32(Image.open(src))
            write_bgra32_bmp(os.path.join(OUT_DIR, "userpics", fn), w, h, bgra)
            up_ok += 1
    print(f"Extracted {up_ok} authentic 48x48 user account pictures")

    # Authentic Cursor Schemes from INSTALL.WIM (phase4_audit/wim/cur/)
    cur_schemes = {
        "3d_arrow.cur":    "3dwarro.cur",
        "3d_sizewe.cur":   "3dgwe.cur",
        "3d_sizens.cur":   "3dgns.cur",
        "3d_sizenwse.cur": "3dgnwse.cur",
        "3d_sizenesw.cur": "3dgnesw.cur",
        "lg_arrow.cur":    "arrow_l.cur",
        "lg_sizewe.cur":   "size4_l.cur",
        "lg_sizens.cur":   "size3_l.cur",
        "lg_sizenwse.cur": "size1_l.cur",
        "lg_sizenesw.cur": "size2_l.cur",
    }
    cur_ok = 0
    for dst_name, src_name in cur_schemes.items():
        src = os.path.join(AUDIT_WIM, "cur", src_name)
        if os.path.exists(src):
            shutil.copy2(src, os.path.join(OUT_DIR, "cursors", dst_name))
            cur_ok += 1
    print(f"Copied {cur_ok} extra cursor files (3D White + Large schemes)")

    # Authentic Extra Sounds from INSTALL.WIM
    snd_extra = {
        "logoff.wav":   "media_Windows_XP_Logoff_Sound.wav",
        "balloon.wav":  "media_Windows_XP_Balloon.wav",
        "critical.wav": "media_Windows_XP_Critical_Stop.wav",
    }
    snd_ok = 0
    for dst_name, src_name in snd_extra.items():
        src = os.path.join(AUDIT_WIM, src_name)
        if os.path.exists(src):
            shutil.copy2(src, os.path.join(OUT_DIR, "sounds", dst_name))
            snd_ok += 1
    print(f"Copied {snd_ok} extra authentic .wav sounds")

    # Generate plex_assets_meta.h
    lines = [
        "/* plex_assets_meta.h - AUTO-GENERATED by extract_plex_assets.py from Longhorn 4011 plex.msstyles & msgina.dll. */",
        "#ifndef LH_PLEX_ASSETS_META_H",
        "#define LH_PLEX_ASSETS_META_H",
        "",
        "typedef struct PlexAssetMeta {",
        "    const char *filename;",
        "    int res_id;",
        "    int w, h;",
        "    int states, state_h;",
        "    int ml, mr, mt, mb;",
        "} PlexAssetMeta;",
        "",
        "enum PlexAssetId {",
    ]
    for idx, r in enumerate(meta_rows):
        lines.append(f"    PLEX_ASSET_{r[0].upper()} = {idx},")
    lines.append(f"    PLEX_ASSET_COUNT = {len(meta_rows)}")
    lines.append("};")
    lines.append("")
    lines.append("static const PlexAssetMeta g_plex_asset_meta[PLEX_ASSET_COUNT] = {")
    for r in meta_rows:
        name, res_id, w, h, states, sh, ml, mr, mt, mb = r
        lines.append(f'    {{ "assets/{name}.bmp", {res_id}, {w}, {h}, {states}, {sh}, {ml}, {mr}, {mt}, {mb} }},')
    lines.append("};")
    lines.append("")
    lines.append('#define PLEX_WALLPAPER_FILE "assets/wallpaper.bmp"')
    lines.append("#define PLEX_WALLPAPER_W 1280")
    lines.append("#define PLEX_WALLPAPER_H 1024")
    lines.append("")
    lines.append("#endif")
    with open(META_H, "w") as f:
        f.write("\n".join(lines) + "\n")
    print(f"Generated {META_H} with {len(meta_rows)} Plex/RSF1/msgina assets.")

if __name__ == "__main__":
    main()
