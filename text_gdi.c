/* text_gdi.c - Real Windows TrueType text rendering via GDI CreateFontA + CreateDIBSection.
 * Renders white antialiased text onto a black 32-bpp scratch DIB so the grayscale channel
 * gives exact per-pixel coverage for clean alpha-over compositing without ClearType fringes. */
#include "text_gdi.h"
#include <string.h>

static HDC       g_dc;
static HBITMAP   g_dib;
static HBITMAP   g_old_bmp;
static uint32_t *g_bits;
static int       g_sw, g_sh;
static HFONT     g_fonts[PLEX_FONT_COUNT];

static int ensure_scratch(int w, int h)
{
    BITMAPINFO bi;
    void *bits = NULL;
    if (w < 64) w = 64;
    if (h < 32) h = 32;
    if (g_dc && g_dib && w <= g_sw && h <= g_sh) return 1;

    if (w < g_sw) w = g_sw;
    if (h < g_sh) h = g_sh;
    if (w > 2048) w = 2048;
    if (h > 128)  h = 128;

    if (g_dc && g_old_bmp) { SelectObject(g_dc, g_old_bmp); g_old_bmp = NULL; }
    if (g_dib) { DeleteObject(g_dib); g_dib = NULL; }
    if (!g_dc) g_dc = CreateCompatibleDC(NULL);
    if (!g_dc) return 0;

    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h; /* top-down */
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    g_dib = CreateDIBSection(g_dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!g_dib || !bits) {
        if (g_dib) { DeleteObject(g_dib); g_dib = NULL; }
        g_bits = NULL; g_sw = g_sh = 0;
        return 0;
    }
    g_old_bmp = (HBITMAP)SelectObject(g_dc, g_dib);
    g_bits = (uint32_t *)bits;
    g_sw = w; g_sh = h;
    return 1;
}

void text_gdi_init(void)
{
    if (g_fonts[0]) return;
    /* Exact NORMALBLUE fonts: Tahoma for caption/taskbar/HUD, Franklin Gothic Italic for Start */
    g_fonts[PLEX_FONT_CAPTION] = CreateFontA(
        -13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    g_fonts[PLEX_FONT_TASKBAR] = CreateFontA(
        -11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    g_fonts[PLEX_FONT_START] = CreateFontA(
        -18, 0, 0, 0, FW_BOLD, TRUE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Franklin Gothic Medium");
    g_fonts[PLEX_FONT_HUD] = CreateFontA(
        -12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    g_fonts[PLEX_FONT_USERPANE] = CreateFontA(
        -21, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    g_fonts[PLEX_FONT_BOLD11] = CreateFontA(
        -11, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    ensure_scratch(512, 40);
}

void text_gdi_shutdown(void)
{
    int i;
    if (g_dc && g_old_bmp) { SelectObject(g_dc, g_old_bmp); g_old_bmp = NULL; }
    if (g_dib) { DeleteObject(g_dib); g_dib = NULL; }
    if (g_dc)  { DeleteDC(g_dc); g_dc = NULL; }
    g_bits = NULL; g_sw = g_sh = 0;
    for (i = 0; i < PLEX_FONT_COUNT; i++) {
        if (g_fonts[i]) { DeleteObject(g_fonts[i]); g_fonts[i] = NULL; }
    }
}

static inline void blend_cov(uint32_t *dst, int dw, int dh,
                             int dx, int dy, uint32_t cov, uint32_t rgb)
{
    uint32_t d, ia, sr, sg, sb, dr, dg, db, da, oa;
    if ((unsigned)dx >= (unsigned)dw || (unsigned)dy >= (unsigned)dh || cov == 0) return;
    sr = (rgb >> 16) & 255;
    sg = (rgb >>  8) & 255;
    sb =  rgb        & 255;
    d  = dst[dy * dw + dx];
    if (cov == 255) {
        dst[dy * dw + dx] = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
        return;
    }
    da = (d >> 24) & 255;
    dr = (d >> 16) & 255;
    dg = (d >>  8) & 255;
    db =  d        & 255;
    ia = 255 - cov;
    oa = cov + ((da * ia + 127) / 255);
    if (oa > 255) oa = 255;
    dst[dy * dw + dx] = (oa << 24) |
        (((sr * cov + dr * ia + 127) / 255) << 16) |
        (((sg * cov + dg * ia + 127) / 255) <<  8) |
        (((sb * cov + db * ia + 127) / 255));
}

void text_gdi_draw_w(uint32_t *dst, int dw, int dh,
                     int x, int y, int max_w, int max_h,
                     const wchar_t *text, int font_id,
                     uint32_t rgb, int align_center,
                     int shadow_dx, int shadow_dy, uint32_t shadow_rgb)
{
    RECT rc;
    HFONT old_f;
    UINT fmt;
    int rw, rh, py, px;

    if (!dst || !text || !text[0] || max_w <= 2 || max_h <= 2) return;
    if (font_id < 0 || font_id >= PLEX_FONT_COUNT) font_id = PLEX_FONT_TASKBAR;
    if (!g_fonts[0]) text_gdi_init();

    rw = max_w;
    rh = max_h;
    if (rw > 2048) rw = 2048;
    if (rh > 128)  rh = 128;
    if (!ensure_scratch(rw, rh)) return;

    /* Clear only the active region to black (0x00000000) */
    for (py = 0; py < rh; py++)
        memset(g_bits + py * g_sw, 0, (size_t)rw * 4);

    old_f = (HFONT)SelectObject(g_dc, g_fonts[font_id]);
    SetBkMode(g_dc, TRANSPARENT);
    SetTextColor(g_dc, RGB(255, 255, 255));
    rc.left = 0; rc.top = 0; rc.right = rw; rc.bottom = rh;
    fmt = DT_SINGLELINE | DT_NOPREFIX | DT_VCENTER | DT_END_ELLIPSIS |
          (align_center ? DT_CENTER : DT_LEFT);
    DrawTextW(g_dc, text, -1, &rc, fmt);
    GdiFlush();
    if (old_f) SelectObject(g_dc, old_f);

    /* Optional shadow pass */
    if (shadow_dx != 0 || shadow_dy != 0) {
        for (py = 0; py < rh; py++) {
            const uint32_t *row = g_bits + py * g_sw;
            for (px = 0; px < rw; px++) {
                uint32_t cov = (row[px] >> 16) & 255;
                if (cov) {
                    uint32_t scov = (cov * 190) / 255;
                    blend_cov(dst, dw, dh, x + px + shadow_dx, y + py + shadow_dy, scov, shadow_rgb);
                }
            }
        }
    }

    /* Foreground text pass */
    for (py = 0; py < rh; py++) {
        const uint32_t *row = g_bits + py * g_sw;
        for (px = 0; px < rw; px++) {
            uint32_t cov = (row[px] >> 16) & 255;
            if (cov) blend_cov(dst, dw, dh, x + px, y + py, cov, rgb);
        }
    }
}

void text_gdi_draw_a(uint32_t *dst, int dw, int dh,
                     int x, int y, int max_w, int max_h,
                     const char *text, int font_id,
                     uint32_t rgb, int align_center,
                     int shadow_dx, int shadow_dy, uint32_t shadow_rgb)
{
    wchar_t wbuf[256];
    int n;
    if (!text || !text[0]) return;
    n = MultiByteToWideChar(CP_UTF8, 0, text, -1, wbuf, 256);
    if (n <= 0) MultiByteToWideChar(CP_ACP, 0, text, -1, wbuf, 256);
    wbuf[255] = 0;
    text_gdi_draw_w(dst, dw, dh, x, y, max_w, max_h, wbuf, font_id,
                    rgb, align_center, shadow_dx, shadow_dy, shadow_rgb);
}
