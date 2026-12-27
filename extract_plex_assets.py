#!/usr/bin/env python3
"""
extract_plex_assets.py (Phase 3)
Extracts authentic original Windows Longhorn Build 4011 (6.0.4011.0) assets:
  - Plex visual style bitmaps (Window, TaskBar, StartPanel) directly from plex.msstyles (PE RT_BITMAP)
  - Plex Sidebar RSF1 BLOB PNGs directly from plex.msstyles (PE named resource "BLOB")
  - Authentic Bliss.bmp wallpaper (WIM 0x418A), cursors (.cur), and system sounds (.wav)
    directly from INSTALL.WIM
and generates plex_assets_meta.h with verified NORMALBLUE SIZINGMARGINS & IMAGECOUNT.
"""
import io
import os
import struct
import subprocess
import tempfile
from PIL import Image

BASE = "/workspace/longhorn4011"
MSSTYLES = f"{BASE}/plex/plex.msstyles"
WIM = f"{BASE}/dl/rar/Windows Longhorn build 4011/SOURCES/INSTALL.WIM"
OUT_DIR = f"{BASE}/lh_compositor/assets"
META_H = f"{BASE}/lh_compositor/plex_assets_meta.h"

# Verified against /workspace/longhorn4011/plex/ini/NORMALBLUE.ini
# Tuple: (name, res_id, states, ml, mr, mt, mb, key_rgb_or_None)
PLEX_ASSETS = [
    ("caption",           230, 2, 31, 34, 23,  6, (255, 0, 255)),  # Window.CAPTION
    ("frame_left",        239, 2,  3,  0,  0,  0, None),           # Window.FRAMELEFT
    ("frame_right",       240, 2,  0,  3,  0,  0, None),           # Window.FRAMERIGHT
    ("frame_bottom",      238, 2,  8,  8,  0,  3, None),           # Window.FRAMEBOTTOM
    ("btn_close",         232, 8,  3,  3,  3,  3, (255, 0, 255)),  # Window.CLOSEBUTTON
    ("btn_close_glyph",   235, 8,  0,  0,  0,  0, (255, 0, 255)),  # Window.CLOSEBUTTON IMAGEFILE3
    ("btn_min",           258, 8,  5,  2,  5,  2, (255, 0, 255)),  # Window.MINBUTTON
    ("btn_min_glyph",     261, 8,  0,  0,  0,  0, (255, 0, 255)),  # Window.MINBUTTON IMAGEFILE3
    ("btn_max",           247, 8,  2,  2,  2,  2, (255, 0, 255)),  # Window.MAXBUTTON
    ("btn_max_glyph",     250, 8,  0,  0,  0,  0, (255, 0, 255)),  # Window.MAXBUTTON IMAGEFILE3
    ("btn_restore",       247, 8,  2,  2,  2,  2, (255, 0, 255)),  # Window.RESTOREBUTTON
    ("btn_restore_glyph", 267, 8,  0,  0,  0,  0, (255, 0, 255)),  # Window.RESTOREBUTTON IMAGEFILE3
    ("taskbar_bg",        202, 1,  0,  0, 16, 12, None),           # TaskBar.BACKGROUNDBOTTOM
    ("taskbar_btn",       301, 6,  4,  4, 16, 12, None),           # TaskBand::Toolbar.BUTTON
    ("start_btn",         289, 3,  6, 13,  4,  2, None),           # Start::Button
    ("tray_bg",           312, 1,  2,  0, 16, 12, (255, 0, 0)),    # TrayNotifyHoriz::TrayNotify.BACKGROUND
    # Phase 3: Authentic StartPanel bitmaps (NORMALBLUE.ini lines 654-766)
    ("start_userpane",    185, 1, 59, 60, 62,  0, (255, 0, 255)),  # StartPanel.USERPANE
    ("start_proglist",    183, 1,  2, 153, 3,  0, None),           # StartPanel.PROGLIST
    ("start_placeslist",  181, 1, 172, 7,  3,  1, None),           # StartPanel.PLACESLIST
    ("start_logoff",      175, 1, 49, 47,  0, 38, (255, 0, 255)),  # StartPanel.LOGOFF
    ("start_moreprog",    178, 1,  3,  0,  0,  1, None),           # StartPanel.MOREPROGRAMS
    ("start_progsep",     184, 1,  0,  0,  0,  0, None),           # StartPanel.PROGLISTSEPARATOR
    ("start_placessep",   182, 1,  0,  0,  0,  0, None),           # StartPanel.PLACESLISTSEPARATOR
]

# Phase 3: Authentic Sidebar RSF1 BLOB PNGs (NORMALBLUE.ini lines 2298-2465)
# Tuple: (name, blob_res_id, ml, mr, mt, mb)
SIDEBAR_RSF_ASSETS = [
    ("sidebar_back",        316,  0,  0,  0,  0),  # Sidebar.BACK (169x1 RGBA)
    ("sidebar_titleback",   315,  4,  4,  2,  2),  # Sidebar.TITLEBACK (109x27 RGBA)
    ("sidebar_tilehdr",     332,  1,  1,  1,  1),  # Sidebar.TILEHEADERBACK.NORMAL (4x4 RGB)
    ("sidebar_tilesizer",   339,  4,  4,  0,  0),  # Sidebar.TILESIZER.NORMAL (107x7 RGBA)
    ("sidebar_task_normal", 328,  4,  4,  4,  4),  # Sidebar.TASKBACK.NORMAL (109x24 RGBA)
    ("sidebar_task_sel",    330,  4,  4,  4,  4),  # Sidebar.TASKBACK.SELECTED (109x24 RGBA)
    ("sidebar_clock_bg",    353,  0,  0,  0,  0),  # Sidebar.CLOCKBACKGROUND (142x116 RGBA)
    ("sidebar_clock_glass", 354,  0,  0,  0,  0),  # Sidebar.CLOCKGLASS (142x116 RGBA)
    ("sidebar_btn",         370,  6,  6,  6,  6),  # Sidebar.BUTTON.NORMAL (107x41 RGBA)
]

# Phase 3: Authentic Build 4011 Cursors from INSTALL.WIM (meta1.txt)
WIM_CURSORS = [
    ("arrow.cur",    0x09D2, "arrow_r.cur"),
    ("sizewe.cur",   0x0A57, "size4_r.cur"),
    ("sizens.cur",   0x0A4F, "size3_r.cur"),
    ("sizenwse.cur", 0x0A3F, "size1_r.cur"),
    ("sizenesw.cur", 0x0A47, "size2_r.cur"),
]

# Phase 3: Authentic Build 4011 System Sounds from INSTALL.WIM (meta1.txt)
WIM_SOUNDS = [
    ("startup.wav",  0x27BB, "Windows XP Startup.wav"),
    ("menu.wav",     0x27B1, "Windows XP Menu Command.wav"),
    ("minimize.wav", 0x27B2, "Windows XP Minimize.wav"),
    ("restore.wav",  0x27B6, "Windows XP Restore.wav"),
    ("ding.wav",     0x27A9, "Windows XP Ding.wav"),
]

def load_pe_resources(pe_path):
    """Parse PE RT_BITMAP (type 2) and named 'BLOB' resources directly."""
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
        entries = []
        p = off + 16
        for _ in range(n_named + n_id):
            name_id, sub = struct.unpack_from("<II", data, p)
            p += 8
            entries.append((name_id, sub))
        return entries

    def read_rsrc_name(name_id):
        if not (name_id & 0x80000000):
            return name_id
        off = rsrc_base + (name_id & 0x7FFFFFFF)
        clen = struct.unpack_from("<H", data, off)[0]
        return data[off + 2 : off + 2 + clen * 2].decode("utf-16le", errors="replace")

    bitmaps = {}
    blobs = {}
    for type_id, sub1 in read_dir(rsrc_base):
        if not (sub1 & 0x80000000):
            continue
        tname = read_rsrc_name(type_id)
        if tname not in (2, "BLOB"):
            continue
        target = bitmaps if tname == 2 else blobs
        for res_id, sub2 in read_dir(rsrc_base + (sub1 & 0x7FFFFFFF)):
            if not (sub2 & 0x80000000):
                continue
            for _, sub3 in read_dir(rsrc_base + (sub2 & 0x7FFFFFFF)):
                if sub3 & 0x80000000:
                    continue
                d_rva, d_sz = struct.unpack_from("<II", data, rsrc_base + sub3)
                d_off = rva_to_off(d_rva)
                target[res_id] = data[d_off:d_off + d_sz]
                break
    return bitmaps, blobs

def dib_to_bgra32(dib_bytes, key_rgb):
    hdr_sz = struct.unpack_from("<I", dib_bytes, 0)[0]
    w, h = struct.unpack_from("<ii", dib_bytes, 4)
    _, bpp, comp = struct.unpack_from("<HHI", dib_bytes, 12)
    assert comp == 0 and bpp in (24, 32), f"Unsupported DIB: bpp={bpp} comp={comp}"
    topdown = h < 0
    ah = abs(h)
    src_stride = ((w * bpp + 31) // 32) * 4
    px_off = hdr_sz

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
        if bpp == 24:
            for x in range(w):
                b = dib_bytes[srow + x*3]
                g = dib_bytes[srow + x*3 + 1]
                r = dib_bytes[srow + x*3 + 2]
                a = 0 if (key_rgb and (r, g, b) == key_rgb) else 255
                if a == 0:
                    b = g = r = 0
                out[drow + x*4 : drow + x*4 + 4] = bytes((b, g, r, a))
        else:
            for x in range(w):
                b = dib_bytes[srow + x*4]
                g = dib_bytes[srow + x*4 + 1]
                r = dib_bytes[srow + x*4 + 2]
                a = dib_bytes[srow + x*4 + 3] if has_real_alpha else 255
                if key_rgb and (r, g, b) == key_rgb:
                    a = 0
                    b = g = r = 0
                out[drow + x*4 : drow + x*4 + 4] = bytes((b, g, r, a))
    return w, ah, bytes(out)

def rsf_blob_to_bgra32(blob_bytes):
    """Strip RSF1 header to embedded PNG signature and decode to top-down BGRA32 preserving real alpha."""
    png_off = blob_bytes.find(b"\x89PNG\r\n\x1a\n")
    assert png_off >= 0, "RSF1 BLOB has no PNG signature"
    im = Image.open(io.BytesIO(blob_bytes[png_off:])).convert("RGBA")
    w, h = im.size
    rgba = im.tobytes()
    out = bytearray(w * h * 4)
    for i in range(0, len(rgba), 4):
        out[i]     = rgba[i + 2]  # B
        out[i + 1] = rgba[i + 1]  # G
        out[i + 2] = rgba[i]      # R
        out[i + 3] = rgba[i + 3]  # A
    return w, h, bytes(out)

def write_bgra32_bmp(path, w, h, topdown_bgra):
    row_sz = w * 4
    img_sz = row_sz * h
    bf = struct.pack("<2sIHHI", b"BM", 54 + img_sz, 0, 0, 54)
    bi = struct.pack("<IiiHHIIiiII", 40, w, h, 1, 32, 0, img_sz, 2835, 2835, 0, 0)
    with open(path, "wb") as f:
        f.write(bf)
        f.write(bi)
        for y in range(h - 1, -1, -1):
            f.write(topdown_bgra[y * row_sz : (y + 1) * row_sz])

def load_wim_lookup(wim_path):
    with open(wim_path, "rb") as f:
        f.seek(0x1E4FFB28)
        lt = f.read(0x07191D)
    table = {}
    for i in range(0, len(lt), 53):
        fl, sz, off, rid, refcnt, orig = struct.unpack_from("<BQQIIQ", lt, i)
        if rid not in table:
            table[rid] = (fl, sz, off, orig)
    return table

def carve_wim_raw(wim_path, table, target_rid, dst_path):
    if target_rid not in table:
        raise RuntimeError(f"WIM resource 0x{target_rid:X} not found")
    fl, sz, off, orig = table[target_rid]
    with open(wim_path, "rb") as f:
        f.seek(off)
        raw = f.read(sz)
    if raw[:4] == b"MSCF":
        with tempfile.TemporaryDirectory() as td:
            cab = os.path.join(td, "res.cab")
            exd = os.path.join(td, "ex")
            os.makedirs(exd, exist_ok=True)
            open(cab, "wb").write(raw)
            r = subprocess.run(["7z", "x", "-y", cab, f"-o{exd}"], capture_output=True, text=True)
            if r.returncode != 0:
                raise RuntimeError(f"7z failed: {r.stderr}")
            files = os.listdir(exd)
            data = open(os.path.join(exd, files[0]), "rb").read()
    else:
        data = raw
    os.makedirs(os.path.dirname(dst_path), exist_ok=True)
    open(dst_path, "wb").write(data)
    return data

def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    bitmaps, blobs = load_pe_resources(MSSTYLES)
    meta_rows = []

    for name, res_id, states, ml, mr, mt, mb, key in PLEX_ASSETS:
        dib = bitmaps[res_id]
        w, h, bgra = dib_to_bgra32(dib, key)
        out_path = os.path.join(OUT_DIR, f"{name}.bmp")
        write_bgra32_bmp(out_path, w, h, bgra)
        assert h % states == 0, f"{name}: height {h} not divisible by states {states}"
        sh = h // states
        meta_rows.append((name, res_id, w, h, states, sh, ml, mr, mt, mb))
        print(f"[PLEX] res {res_id:3d} -> assets/{name}.bmp  ({w}x{h}, {states} states of {w}x{sh}, margins={ml},{mr},{mt},{mb})")

    for name, res_id, ml, mr, mt, mb in SIDEBAR_RSF_ASSETS:
        blob = blobs[res_id]
        w, h, bgra = rsf_blob_to_bgra32(blob)
        out_path = os.path.join(OUT_DIR, f"{name}.bmp")
        write_bgra32_bmp(out_path, w, h, bgra)
        meta_rows.append((name, res_id, w, h, 1, h, ml, mr, mt, mb))
        print(f"[RSF1] blob {res_id:3d} -> assets/{name}.bmp  ({w}x{h}, RGBA->BGRA32, margins={ml},{mr},{mt},{mb})")

    wim_table = load_wim_lookup(WIM)
    wp_path = os.path.join(OUT_DIR, "wallpaper.bmp")
    wp_data = carve_wim_raw(WIM, wim_table, 0x418A, wp_path)
    ww, wh = struct.unpack_from("<ii", wp_data, 18)
    wh = abs(wh)
    wbpp = struct.unpack_from("<H", wp_data, 28)[0]
    print(f"[WIM ] 0x418A (Bliss.bmp) -> assets/wallpaper.bmp  ({ww}x{wh}, {wbpp}-bpp, {len(wp_data)} bytes)")

    for fname, rid, orig_name in WIM_CURSORS:
        dst = os.path.join(OUT_DIR, "cursors", fname)
        d = carve_wim_raw(WIM, wim_table, rid, dst)
        assert d[:4] == b"\x00\x00\x02\x00", f"{fname}: invalid CUR header {d[:4]!r}"
        print(f"[CUR ] 0x{rid:04X} ({orig_name}) -> assets/cursors/{fname}  ({len(d)} bytes)")

    for fname, rid, orig_name in WIM_SOUNDS:
        dst = os.path.join(OUT_DIR, "sounds", fname)
        d = carve_wim_raw(WIM, wim_table, rid, dst)
        assert d[:4] == b"RIFF" and d[8:12] == b"WAVE", f"{fname}: invalid WAV header {d[:12]!r}"
        print(f"[WAV ] 0x{rid:04X} ({orig_name}) -> assets/sounds/{fname}  ({len(d)} bytes)")

    with open(META_H, "w", newline="\n") as f:
        f.write("/* plex_assets_meta.h - AUTO-GENERATED by extract_plex_assets.py from Longhorn 4011 plex.msstyles (NORMALBLUE). */\n")
        f.write("#ifndef LH_PLEX_ASSETS_META_H\n#define LH_PLEX_ASSETS_META_H\n\n")
        f.write("typedef struct PlexAssetMeta {\n")
        f.write("    const char *filename;\n")
        f.write("    int res_id;\n")
        f.write("    int w, h;\n")
        f.write("    int states, state_h;\n")
        f.write("    int ml, mr, mt, mb;\n")
        f.write("} PlexAssetMeta;\n\n")
        f.write("enum PlexAssetId {\n")
        for idx, (name, *_) in enumerate(meta_rows):
            f.write(f"    PLEX_ASSET_{name.upper()} = {idx},\n")
        f.write(f"    PLEX_ASSET_COUNT = {len(meta_rows)}\n")
        f.write("};\n\n")
        f.write("static const PlexAssetMeta g_plex_asset_meta[PLEX_ASSET_COUNT] = {\n")
        for name, res_id, w, h, states, sh, ml, mr, mt, mb in meta_rows:
            f.write(f'    {{ "assets/{name}.bmp", {res_id}, {w}, {h}, {states}, {sh}, {ml}, {mr}, {mt}, {mb} }},\n')
        f.write("};\n\n")
        f.write('#define PLEX_WALLPAPER_FILE "assets/wallpaper.bmp"\n')
        f.write(f"#define PLEX_WALLPAPER_W {ww}\n")
        f.write(f"#define PLEX_WALLPAPER_H {wh}\n")
        f.write("\n#endif\n")
    print(f"[GEN ] {META_H} ({len(meta_rows)} assets)")

if __name__ == "__main__":
    main()
