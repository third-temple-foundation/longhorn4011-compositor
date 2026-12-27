/* plex_chrome.c - Authentic Longhorn 4011 Plex asset loader & 9-slice blitter. */
#include "plex_chrome.h"
#include "plex_theme.h"
#include "text_gdi.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static PlexImage g_imgs[PLEX_ASSET_COUNT];
static PlexImage g_wallpaper;
static PlexImage g_shell_icons[LH_ICON_SHELL_COUNT];
static PlexImage g_userpic;
static const char *g_shell_icon_files[LH_ICON_SHELL_COUNT] = {
    "assets/icons/computer.bmp",
    "assets/icons/documents.bmp",
    "assets/icons/network.bmp",
    "assets/icons/recycle_empty.bmp",
    "assets/icons/recycle_full.bmp",
    "assets/icons/control_panel.bmp",
    "assets/icons/folder.bmp",
    "assets/icons/document.bmp",
    "assets/icons/search.bmp",
    "assets/icons/run.bmp",
    "assets/icons/shutdown.bmp",
    "assets/icons/logoff.bmp",
    "assets/icons/settings.bmp",
    "assets/icons/desktop.bmp"
};

static int       g_loaded_count;
static char      g_base_dir[MAX_PATH];

static int file_exists(const char *path)
{
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static void resolve_base_dir(void)
{
    char exe[MAX_PATH], probe[MAX_PATH];
    char *slash;
    g_base_dir[0] = 0;

    /* 1. Current working directory */
    if (file_exists("assets\\caption.bmp")) {
        strcpy(g_base_dir, ".");
        return;
    }
    if (file_exists("..\\assets\\caption.bmp")) {
        strcpy(g_base_dir, "..");
        return;
    }

    /* 2. Relative to executable path (handles launching bin\lh_compositor.exe from anywhere) */
    if (GetModuleFileNameA(NULL, exe, MAX_PATH) > 0) {
        slash = strrchr(exe, '\\');
        if (!slash) slash = strrchr(exe, '/');
        if (slash) {
            *slash = 0;
            snprintf(probe, sizeof(probe), "%s\\assets\\caption.bmp", exe);
            if (file_exists(probe)) { strcpy(g_base_dir, exe); return; }
            snprintf(probe, sizeof(probe), "%s\\..\\assets\\caption.bmp", exe);
            if (file_exists(probe)) {
                snprintf(g_base_dir, sizeof(g_base_dir), "%s\\..", exe);
                return;
            }
        }
    }
    strcpy(g_base_dir, ".");
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int load_bmp(const char *rel_path, PlexImage *out)
{
    char full[MAX_PATH * 2];
    FILE *fp;
    uint8_t hdr[54];
    uint32_t px_off, comp;
    int32_t w, h;
    uint16_t bpp;
    int topdown, ah, stride, y, x;
    uint8_t *row;
    uint32_t *px;

    memset(out, 0, sizeof(*out));
    snprintf(full, sizeof(full), "%s\\%s", g_base_dir, rel_path);
    fp = fopen(full, "rb");
    if (!fp) return 0;

    if (fread(hdr, 1, 54, fp) != 54 || hdr[0] != 'B' || hdr[1] != 'M') {
        fclose(fp);
        return 0;
    }
    px_off = rd32(hdr + 10);
    w      = (int32_t)rd32(hdr + 18);
    h      = (int32_t)rd32(hdr + 22);
    bpp    = rd16(hdr + 28);
    comp   = rd32(hdr + 30);
    if (w <= 0 || h == 0 || (bpp != 24 && bpp != 32) || comp != 0) {
        fclose(fp);
        return 0;
    }
    topdown = (h < 0);
    ah = topdown ? -h : h;
    stride = ((w * (int)bpp + 31) / 32) * 4;

    px = (uint32_t *)malloc((size_t)w * (size_t)ah * 4);
    row = (uint8_t *)malloc((size_t)stride);
    if (!px || !row) {
        free(px); free(row); fclose(fp);
        return 0;
    }

    fseek(fp, (long)px_off, SEEK_SET);
    for (y = 0; y < ah; y++) {
        int dy = topdown ? y : (ah - 1 - y);
        uint32_t *dst_row = px + dy * w;
        if (fread(row, 1, (size_t)stride, fp) != (size_t)stride) {
            free(px); free(row); fclose(fp);
            return 0;
        }
        if (bpp == 32) {
            memcpy(dst_row, row, (size_t)w * 4);
        } else {
            for (x = 0; x < w; x++) {
                uint32_t b = row[x * 3 + 0];
                uint32_t g = row[x * 3 + 1];
                uint32_t r = row[x * 3 + 2];
                dst_row[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
    free(row);
    fclose(fp);
    out->px = px;
    out->w  = w;
    out->h  = ah;
    return 1;
}

int plex_assets_init(void)
{
    int i;
    resolve_base_dir();
    g_loaded_count = 0;
    for (i = 0; i < PLEX_ASSET_COUNT; i++) {
        if (load_bmp(g_plex_asset_meta[i].filename, &g_imgs[i]))
            g_loaded_count++;
    }
    load_bmp(PLEX_WALLPAPER_FILE, &g_wallpaper);
    for (i = 0; i < LH_ICON_SHELL_COUNT; i++)
        load_bmp(g_shell_icon_files[i], &g_shell_icons[i]);
    load_bmp("assets/userpics/astronaut.bmp", &g_userpic);
    return g_loaded_count;
}

void plex_assets_shutdown(void)
{
    int i;
    for (i = 0; i < PLEX_ASSET_COUNT; i++) {
        free(g_imgs[i].px);
        memset(&g_imgs[i], 0, sizeof(g_imgs[i]));
    }
    free(g_wallpaper.px);
    memset(&g_wallpaper, 0, sizeof(g_wallpaper));
    for (i = 0; i < LH_ICON_SHELL_COUNT; i++) {
        free(g_shell_icons[i].px);
        memset(&g_shell_icons[i], 0, sizeof(g_shell_icons[i]));
    }
    free(g_userpic.px);
    memset(&g_userpic, 0, sizeof(g_userpic));
    g_loaded_count = 0;
}

int plex_assets_loaded_count(void) { return g_loaded_count; }
int plex_wallpaper_loaded(void)    { return g_wallpaper.px != NULL; }
const char *plex_get_base_dir(void) { return g_base_dir[0] ? g_base_dir : "."; }


static inline void blend_pixel(uint32_t *dst, uint32_t s)
{
    uint32_t sa = s >> 24;
    if (sa == 0) return;
    if (sa == 255) { *dst = s; return; }
    {
        uint32_t d  = *dst;
        uint32_t da = d >> 24;
        uint32_t ia = 255 - sa;
        uint32_t sr = (s >> 16) & 255, sg = (s >> 8) & 255, sb = s & 255;
        uint32_t dr = (d >> 16) & 255, dg = (d >> 8) & 255, db = d & 255;
        uint32_t oa = sa + ((da * ia + 127) / 255);
        if (oa > 255) oa = 255;
        *dst = (oa << 24) |
               (((sr * sa + dr * ia + 127) / 255) << 16) |
               (((sg * sa + dg * ia + 127) / 255) <<  8) |
               (((sb * sa + db * ia + 127) / 255));
    }
}


void plex_blit_icon16(uint32_t *dst, int dw, int dh, int dx, int dy, const uint32_t *icon16)
{
    int y, x;
    if (!dst || !icon16) return;
    for (y = 0; y < 16; y++) {
        int py = dy + y;
        if (py < 0 || py >= dh) continue;
        for (x = 0; x < 16; x++) {
            int px = dx + x;
            if (px < 0 || px >= dw) continue;
            blend_pixel(&dst[py * dw + px], icon16[y * 16 + x]);
        }
    }
}

/* Stretch-blit a sub-rectangle of src into a sub-rectangle of dst with alpha-over. */
static void blit_region(uint32_t *dst, int dw, int dh,
                        int dx, int dy, int drw, int drh,
                        const uint32_t *src, int sw,
                        int sx, int sy, int srw, int srh)
{
    int x0, y0, x1, y1, y, x;
    if (drw <= 0 || drh <= 0 || srw <= 0 || srh <= 0) return;
    x0 = dx < 0 ? 0 : dx;
    y0 = dy < 0 ? 0 : dy;
    x1 = dx + drw; if (x1 > dw) x1 = dw;
    y1 = dy + drh; if (y1 > dh) y1 = dh;
    if (x0 >= x1 || y0 >= y1) return;

    if (drw == srw && drh == srh) {
        for (y = y0; y < y1; y++) {
            const uint32_t *srow = src + (sy + (y - dy)) * sw + sx;
            uint32_t *drow = dst + y * dw;
            for (x = x0; x < x1; x++)
                blend_pixel(&drow[x], srow[x - dx]);
        }
        return;
    }

    for (y = y0; y < y1; y++) {
        int ly = sy + ((y - dy) * srh) / drh;
        const uint32_t *srow = src + ly * sw + sx;
        uint32_t *drow = dst + y * dw;
        for (x = x0; x < x1; x++) {
            int lx = ((x - dx) * srw) / drw;
            blend_pixel(&drow[x], srow[lx]);
        }
    }
}

void plex_blit_9slice(uint32_t *dst, int dw, int dh,
                      int asset_id, int state,
                      int dx, int dy, int rw, int rh)
{
    const PlexAssetMeta *m;
    const PlexImage *img;
    int sy, sw, sh, ml, mr, mt, mb;
    int smid_w, smid_h, dmid_w, dmid_h;
    int d_ml, d_mr, d_mt, d_mb;

    if (!dst || rw <= 0 || rh <= 0) return;
    if (asset_id < 0 || asset_id >= PLEX_ASSET_COUNT) return;
    m   = &g_plex_asset_meta[asset_id];
    img = &g_imgs[asset_id];
    if (!img->px) return;

    if (state < 0) state = 0;
    if (state >= m->states) state = m->states - 1;
    sy = state * m->state_h;
    sw = img->w;
    sh = m->state_h;
    if (sy + sh > img->h) return;

    ml = m->ml; mr = m->mr; mt = m->mt; mb = m->mb;
    if (ml + mr > sw) { ml = sw / 2; mr = sw - ml; }
    if (mt + mb > sh) { mt = sh / 2; mb = sh - mt; }

    /* Destination margins shrink proportionally only if dest rect is smaller than sum of margins */
    d_ml = ml; d_mr = mr; d_mt = mt; d_mb = mb;
    if (d_ml + d_mr > rw) {
        int tot = d_ml + d_mr;
        d_ml = tot ? (rw * d_ml) / tot : 0;
        d_mr = rw - d_ml;
    }
    if (d_mt + d_mb > rh) {
        int tot = d_mt + d_mb;
        d_mt = tot ? (rh * d_mt) / tot : 0;
        d_mb = rh - d_mt;
    }

    smid_w = sw - ml - mr;
    smid_h = sh - mt - mb;
    dmid_w = rw - d_ml - d_mr;
    dmid_h = rh - d_mt - d_mb;

    /* Top row: TL, T, TR */
    blit_region(dst, dw, dh, dx,              dy, d_ml,   d_mt, img->px, sw, 0,       sy, ml,     mt);
    blit_region(dst, dw, dh, dx + d_ml,       dy, dmid_w, d_mt, img->px, sw, ml,      sy, smid_w, mt);
    blit_region(dst, dw, dh, dx + rw - d_mr,  dy, d_mr,   d_mt, img->px, sw, sw - mr, sy, mr,     mt);

    /* Middle row: L, C, R */
    blit_region(dst, dw, dh, dx,              dy + d_mt, d_ml,   dmid_h, img->px, sw, 0,       sy + mt, ml,     smid_h);
    blit_region(dst, dw, dh, dx + d_ml,       dy + d_mt, dmid_w, dmid_h, img->px, sw, ml,      sy + mt, smid_w, smid_h);
    blit_region(dst, dw, dh, dx + rw - d_mr,  dy + d_mt, d_mr,   dmid_h, img->px, sw, sw - mr, sy + mt, mr,     smid_h);

    /* Bottom row: BL, B, BR */
    blit_region(dst, dw, dh, dx,              dy + rh - d_mb, d_ml,   d_mb, img->px, sw, 0,       sy + sh - mb, ml,     mb);
    blit_region(dst, dw, dh, dx + d_ml,       dy + rh - d_mb, dmid_w, d_mb, img->px, sw, ml,      sy + sh - mb, smid_w, mb);
    blit_region(dst, dw, dh, dx + rw - d_mr,  dy + rh - d_mb, d_mr,   d_mb, img->px, sw, sw - mr, sy + sh - mb, mr,     mb);
}

void plex_blit_centered(uint32_t *dst, int dw, int dh,
                        int asset_id, int state,
                        int dx, int dy, int rw, int rh)
{
    const PlexAssetMeta *m;
    const PlexImage *img;
    int sy, sw, sh, ox, oy;
    if (!dst || asset_id < 0 || asset_id >= PLEX_ASSET_COUNT) return;
    m   = &g_plex_asset_meta[asset_id];
    img = &g_imgs[asset_id];
    if (!img->px) return;
    if (state < 0) state = 0;
    if (state >= m->states) state = m->states - 1;
    sy = state * m->state_h;
    sw = img->w;
    sh = m->state_h;
    ox = dx + (rw - sw) / 2;
    oy = dy + (rh - sh) / 2;
    blit_region(dst, dw, dh, ox, oy, sw, sh, img->px, sw, 0, sy, sw, sh);
}

void plex_render_wallpaper(uint32_t *dst, int dw, int dh)
{
    int sw, sh, y, x;
    double scale, sx0, sy0, src_w, src_h;
    if (!dst || dw <= 0 || dh <= 0) return;

    if (!g_wallpaper.px) {
        uint32_t bg = 0xFF000000u | (uint32_t)PLEX_BACKGROUND;
        for (x = 0; x < dw * dh; x++) dst[x] = bg;
        return;
    }

    sw = g_wallpaper.w;
    sh = g_wallpaper.h;
    /* Aspect-fill (cover) centered so Bliss fills 16:9 1080p cleanly without distortion */
    {
        double rx = (double)dw / (double)sw;
        double ry = (double)dh / (double)sh;
        scale = rx > ry ? rx : ry;
    }
    src_w = (double)dw / scale;
    src_h = (double)dh / scale;
    sx0 = ((double)sw - src_w) * 0.5;
    sy0 = ((double)sh - src_h) * 0.5;

    for (y = 0; y < dh; y++) {
        double fy = sy0 + ((double)y + 0.5) / scale - 0.5;
        int iy0 = (int)fy;
        int iy1 = iy0 + 1;
        int wy;
        uint32_t *drow = dst + y * dw;
        if (iy0 < 0) { iy0 = 0; iy1 = 0; wy = 0; }
        else if (iy0 >= sh - 1) { iy0 = sh - 1; iy1 = sh - 1; wy = 0; }
        else { wy = (int)((fy - (double)iy0) * 256.0); if (wy < 0) wy = 0; if (wy > 255) wy = 255; }

        const uint32_t *r0 = g_wallpaper.px + iy0 * sw;
        const uint32_t *r1 = g_wallpaper.px + iy1 * sw;

        for (x = 0; x < dw; x++) {
            double fx = sx0 + ((double)x + 0.5) / scale - 0.5;
            int ix0 = (int)fx;
            int ix1 = ix0 + 1;
            int wx;
            uint32_t c00, c10, c01, c11;
            uint32_t r, g, b;
            if (ix0 < 0) { ix0 = 0; ix1 = 0; wx = 0; }
            else if (ix0 >= sw - 1) { ix0 = sw - 1; ix1 = sw - 1; wx = 0; }
            else { wx = (int)((fx - (double)ix0) * 256.0); if (wx < 0) wx = 0; if (wx > 255) wx = 255; }

            c00 = r0[ix0]; c10 = r0[ix1];
            c01 = r1[ix0]; c11 = r1[ix1];

            {
                uint32_t iwx = (uint32_t)(256 - wx), iwy = (uint32_t)(256 - wy);
                uint32_t w00 = iwx * iwy, w10 = (uint32_t)wx * iwy;
                uint32_t w01 = iwx * (uint32_t)wy, w11 = (uint32_t)wx * (uint32_t)wy;
                r = (((c00 >> 16) & 255) * w00 + ((c10 >> 16) & 255) * w10 +
                     ((c01 >> 16) & 255) * w01 + ((c11 >> 16) & 255) * w11) >> 16;
                g = (((c00 >>  8) & 255) * w00 + ((c10 >>  8) & 255) * w10 +
                     ((c01 >>  8) & 255) * w01 + ((c11 >>  8) & 255) * w11) >> 16;
                b = (( c00        & 255) * w00 + ( c10        & 255) * w10 +
                     ( c01        & 255) * w01 + ( c11        & 255) * w11) >> 16;
            }
            drow[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}

void plex_paint_window_chrome(uint32_t *dst, int fw, int fh,
                              const wchar_t *title,
                              const uint32_t *icon16,
                              int active, int maximized,
                              int min_vis, int max_vis, int close_vis)
{
    int st_frame = active ? 0 : 1;
    int base_btn = active ? 0 : 4;
    int bx_close = fw - PLEX_BTN_RMARGIN - PLEX_BTN_W;
    int bx_max   = bx_close - PLEX_BTN_GAP - PLEX_BTN_W;
    int bx_min   = bx_max   - PLEX_BTN_GAP - PLEX_BTN_W;
    int title_x  = icon16 ? 28 : 10;
    int title_w  = bx_min - title_x - 6;
    int body_h   = fh - PLEX_CAPTION_H - PLEX_BORDER_B;

    /* Clear caption top strip to transparent so authentic rounded Plex corners sit over wallpaper */
    memset(dst, 0, (size_t)fw * (size_t)PLEX_CAPTION_H * 4);

    /* 1. Authentic 9-sliced Window.CAPTION (res 230, SIZINGMARGINS 31,34,23,6) */
    plex_blit_9slice(dst, fw, fh, PLEX_ASSET_CAPTION, st_frame, 0, 0, fw, PLEX_CAPTION_H);

    /* 2. Authentic 9-sliced Window.FRAMELEFT / FRAMERIGHT / FRAMEBOTTOM */
    if (body_h > 0) {
        plex_blit_9slice(dst, fw, fh, PLEX_ASSET_FRAME_LEFT,  st_frame,
                         0, PLEX_CAPTION_H, PLEX_BORDER_W, body_h);
        plex_blit_9slice(dst, fw, fh, PLEX_ASSET_FRAME_RIGHT, st_frame,
                         fw - PLEX_BORDER_W, PLEX_CAPTION_H, PLEX_BORDER_W, body_h);
    }
    plex_blit_9slice(dst, fw, fh, PLEX_ASSET_FRAME_BOTTOM, st_frame,
                     0, fh - PLEX_BORDER_B, fw, PLEX_BORDER_B);

    /* 3. Authentic multi-state Caption Buttons + 13x13 Glyphs */
    plex_blit_9slice(dst, fw, fh, PLEX_ASSET_BTN_MIN, base_btn + min_vis,
                     bx_min, PLEX_BTN_Y, PLEX_BTN_W, PLEX_BTN_H);
    plex_blit_centered(dst, fw, fh, PLEX_ASSET_BTN_MIN_GLYPH, base_btn + min_vis,
                       bx_min, PLEX_BTN_Y, PLEX_BTN_W, PLEX_BTN_H);

    plex_blit_9slice(dst, fw, fh,
                     maximized ? PLEX_ASSET_BTN_RESTORE : PLEX_ASSET_BTN_MAX,
                     base_btn + max_vis,
                     bx_max, PLEX_BTN_Y, PLEX_BTN_W, PLEX_BTN_H);
    plex_blit_centered(dst, fw, fh,
                       maximized ? PLEX_ASSET_BTN_RESTORE_GLYPH : PLEX_ASSET_BTN_MAX_GLYPH,
                       base_btn + max_vis,
                       bx_max, PLEX_BTN_Y, PLEX_BTN_W, PLEX_BTN_H);

    plex_blit_9slice(dst, fw, fh, PLEX_ASSET_BTN_CLOSE, base_btn + close_vis,
                     bx_close, PLEX_BTN_Y, PLEX_BTN_W, PLEX_BTN_H);
    plex_blit_centered(dst, fw, fh, PLEX_ASSET_BTN_CLOSE_GLYPH, base_btn + close_vis,
                       bx_close, PLEX_BTN_Y, PLEX_BTN_W, PLEX_BTN_H);

    /* 4. Real 16x16 Win32 app icon + TrueType Tahoma title with authentic NORMALBLUE shadow */
    if (icon16) {
        plex_blit_icon16(dst, fw, fh, 8, 6, icon16);
    }
    if (title && title[0] && title_w > 16) {
        text_gdi_draw_w(dst, fw, fh,
                        title_x, 4, title_w, PLEX_CAPTION_H - 6,
                        title, PLEX_FONT_CAPTION,
                        active ? PLEX_CAPTIONTEXT : PLEX_INACTIVETEXT,
                        0,
                        active ? 2 : 1, active ? 2 : 1,
                        active ? PLEX_CAPSHADOW_ACTIVE : PLEX_CAPSHADOW_DEFAULT);
    }
}


int plex_load_bmp_rel(const char *rel_path, PlexImage *out)
{
    return load_bmp(rel_path, out);
}

int plex_set_wallpaper_file(const char *rel_path)
{
    PlexImage tmp;
    if (!rel_path || !rel_path[0]) return 0;
    if (!load_bmp(rel_path, &tmp)) return 0;
    free(g_wallpaper.px);
    g_wallpaper = tmp;
    return 1;
}

int plex_set_userpic_file(const char *rel_path)
{
    PlexImage tmp;
    if (!rel_path || !rel_path[0]) return 0;
    if (!load_bmp(rel_path, &tmp)) return 0;
    free(g_userpic.px);
    g_userpic = tmp;
    return 1;
}

void plex_blit_bgra_scaled(uint32_t *dst, int dw, int dh,
                           const uint32_t *src, int sw, int sh,
                           int dx, int dy, int rw, int rh)
{
    int y, x;
    if (!dst || !src || sw <= 0 || sh <= 0 || rw <= 0 || rh <= 0) return;
    for (y = 0; y < rh; y++) {
        int py = dy + y;
        int sy;
        if (py < 0 || py >= dh) continue;
        sy = (y * sh) / rh;
        if (sy >= sh) sy = sh - 1;
        for (x = 0; x < rw; x++) {
            int px = dx + x;
            int sx;
            if (px < 0 || px >= dw) continue;
            sx = (x * sw) / rw;
            if (sx >= sw) sx = sw - 1;
            blend_pixel(&dst[py * dw + px], src[sy * sw + sx]);
        }
    }
}

void plex_blit_shell_icon(uint32_t *dst, int dw, int dh, int icon_id, int dx, int dy, int sz)
{
    if (icon_id < 0 || icon_id >= LH_ICON_SHELL_COUNT) return;
    if (!g_shell_icons[icon_id].px) return;
    plex_blit_bgra_scaled(dst, dw, dh,
                          g_shell_icons[icon_id].px,
                          g_shell_icons[icon_id].w,
                          g_shell_icons[icon_id].h,
                          dx, dy, sz, sz);
}

void plex_blit_userpic(uint32_t *dst, int dw, int dh, int dx, int dy, int sz)
{
    if (!g_userpic.px) return;
    plex_blit_bgra_scaled(dst, dw, dh, g_userpic.px, g_userpic.w, g_userpic.h, dx, dy, sz, sz);
}
