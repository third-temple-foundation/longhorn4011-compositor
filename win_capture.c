/* win_capture.c - Live real Win32 window enumeration & PrintWindow BGRA32 capture.
 * Loads dwmapi.dll dynamically (zero static import) to filter Windows 11 cloaked UWP windows. */
#include "win_capture.h"
#include <stdlib.h>
#include <string.h>

#ifndef PW_CLIENTONLY
#define PW_CLIENTONLY        0x00000001u
#endif
#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002u
#endif
#define LH_DWMWA_CLOAKED     14u

typedef HRESULT (WINAPI *DwmGetWindowAttribute_t)(HWND, DWORD, PVOID, DWORD);

static HMODULE                  g_dwm_dll;
static DwmGetWindowAttribute_t  g_dwm_get_attr;
static HDC                      g_cap_dc;
static HBITMAP                  g_cap_dib;
static HBITMAP                  g_cap_old;
static uint32_t                *g_cap_bits;
static int                      g_cap_w, g_cap_h;

void wincap_init(void)
{
    if (!g_dwm_dll) {
        g_dwm_dll = LoadLibraryA("dwmapi.dll");
        if (g_dwm_dll) {
            g_dwm_get_attr = (DwmGetWindowAttribute_t)(void *)
                GetProcAddress(g_dwm_dll, "DwmGetWindowAttribute");
        }
    }
}

void wincap_shutdown(void)
{
    if (g_cap_dc && g_cap_old) { SelectObject(g_cap_dc, g_cap_old); g_cap_old = NULL; }
    if (g_cap_dib) { DeleteObject(g_cap_dib); g_cap_dib = NULL; }
    if (g_cap_dc)  { DeleteDC(g_cap_dc); g_cap_dc = NULL; }
    g_cap_bits = NULL; g_cap_w = g_cap_h = 0;
    if (g_dwm_dll) { FreeLibrary(g_dwm_dll); g_dwm_dll = NULL; g_dwm_get_attr = NULL; }
}

static int is_cloaked(HWND hwnd)
{
    DWORD cloaked = 0;
    if (!g_dwm_get_attr) return 0;
    if (SUCCEEDED(g_dwm_get_attr(hwnd, LH_DWMWA_CLOAKED, &cloaked, sizeof(cloaked))))
        return cloaked != 0;
    return 0;
}

static int is_shell_chrome_class(HWND hwnd)
{
    char cls[64];
    int n = GetClassNameA(hwnd, cls, (int)sizeof(cls));
    if (n <= 0) return 0;
    if (strcmp(cls, "Progman") == 0) return 1;
    if (strcmp(cls, "WorkerW") == 0) return 1;
    if (strcmp(cls, "Shell_TrayWnd") == 0) return 1;
    if (strcmp(cls, "Shell_SecondaryTrayWnd") == 0) return 1;
    if (strcmp(cls, "Windows.UI.Core.CoreWindow") == 0) return 1;
    if (strcmp(cls, "ForegroundStaging") == 0) return 1;
    return 0;
}

typedef struct EnumCtx {
    HWND        self_hwnd;
    WinCapInfo *out;
    int         max_out;
    int         count;
} EnumCtx;

static BOOL CALLBACK enum_cb(HWND hwnd, LPARAM lp)
{
    EnumCtx *ctx = (EnumCtx *)lp;
    RECT rc;
    LONG_PTR ex;
    int w, h, tlen;

    if (ctx->count >= ctx->max_out) return FALSE;
    if (hwnd == ctx->self_hwnd) return TRUE;
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;

    tlen = GetWindowTextLengthW(hwnd);
    if (tlen <= 0) return TRUE;

    ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_TOOLWINDOW) && !(ex & WS_EX_APPWINDOW)) return TRUE;
    if (ex & WS_EX_NOACTIVATE) return TRUE;

    if (is_shell_chrome_class(hwnd)) return TRUE;
    if (is_cloaked(hwnd)) return TRUE;

    if (!GetWindowRect(hwnd, &rc)) return TRUE;
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;
    if (w < 120 || h < 80) return TRUE;

    {
        WinCapInfo *info = &ctx->out[ctx->count++];
        info->hwnd = hwnd;
        info->x = rc.left;
        info->y = rc.top;
        info->w = w;
        info->h = h;
        GetWindowTextW(hwnd, info->title, 128);
        info->title[127] = 0;
    }
    return TRUE;
}

int wincap_enumerate(HWND self_hwnd, WinCapInfo *out, int max_out)
{
    EnumCtx ctx;
    if (!out || max_out <= 0) return 0;
    ctx.self_hwnd = self_hwnd;
    ctx.out = out;
    ctx.max_out = max_out;
    ctx.count = 0;
    EnumWindows(enum_cb, (LPARAM)&ctx);
    return ctx.count;
}

static int ensure_cap_dib(int w, int h)
{
    BITMAPINFO bi;
    void *bits = NULL;
    if (g_cap_dc && g_cap_dib && w <= g_cap_w && h <= g_cap_h) return 1;
    if (w < g_cap_w) w = g_cap_w;
    if (h < g_cap_h) h = g_cap_h;
    if (w > 3840) w = 3840;
    if (h > 2160) h = 2160;

    if (g_cap_dc && g_cap_old) { SelectObject(g_cap_dc, g_cap_old); g_cap_old = NULL; }
    if (g_cap_dib) { DeleteObject(g_cap_dib); g_cap_dib = NULL; }
    if (!g_cap_dc) g_cap_dc = CreateCompatibleDC(NULL);
    if (!g_cap_dc) return 0;

    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    g_cap_dib = CreateDIBSection(g_cap_dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!g_cap_dib || !bits) {
        if (g_cap_dib) { DeleteObject(g_cap_dib); g_cap_dib = NULL; }
        g_cap_bits = NULL; g_cap_w = g_cap_h = 0;
        return 0;
    }
    g_cap_old = (HBITMAP)SelectObject(g_cap_dc, g_cap_dib);
    g_cap_bits = (uint32_t *)bits;
    g_cap_w = w; g_cap_h = h;
    return 1;
}

static int cap_has_pixels(int w, int h)
{
    int sy, sx;
    int step_y = (h > 16) ? (h / 16) : 1;
    int step_x = (w > 16) ? (w / 16) : 1;
    for (sy = 2; sy < h - 2; sy += step_y) {
        const uint32_t *r = g_cap_bits + sy * g_cap_w;
        for (sx = 2; sx < w - 2; sx += step_x) {
            if ((r[sx] & 0x00FFFFFFu) != 0) return 1;
        }
    }
    return 0;
}

int wincap_capture(HWND hwnd, uint32_t **out_px, int *out_w, int *out_h)
{
    RECT crc, wrc;
    int cw, ch, ww, wh, tw, th, y, x;
    BOOL ok;

    if (!IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return 0;
    if (!GetClientRect(hwnd, &crc) || !GetWindowRect(hwnd, &wrc)) return 0;
    cw = crc.right - crc.left;
    ch = crc.bottom - crc.top;
    ww = wrc.right - wrc.left;
    wh = wrc.bottom - wrc.top;
    if (ww <= 0 || wh <= 0) return 0;
    if (ww > 2560) ww = 2560;
    if (wh > 1440) wh = 1440;
    if (cw > 2560) cw = 2560;
    if (ch > 1440) ch = 1440;

    if (!ensure_cap_dib(ww, wh)) return 0;

    /* Try client-only full content first, falling back if PrintWindow returns 0 or all-black */
    ok = FALSE;
    tw = cw; th = ch;
    if (cw >= 64 && ch >= 48) {
        for (y = 0; y < ch; y++) memset(g_cap_bits + y * g_cap_w, 0, (size_t)cw * 4);
        if (PrintWindow(hwnd, g_cap_dc, PW_CLIENTONLY | PW_RENDERFULLCONTENT) && cap_has_pixels(cw, ch))
            ok = TRUE;
    }
    if (!ok && cw >= 64 && ch >= 48) {
        for (y = 0; y < ch; y++) memset(g_cap_bits + y * g_cap_w, 0, (size_t)cw * 4);
        if (PrintWindow(hwnd, g_cap_dc, PW_CLIENTONLY) && cap_has_pixels(cw, ch))
            ok = TRUE;
    }
    if (!ok) {
        tw = ww; th = wh;
        for (y = 0; y < wh; y++) memset(g_cap_bits + y * g_cap_w, 0, (size_t)ww * 4);
        if (PrintWindow(hwnd, g_cap_dc, PW_RENDERFULLCONTENT) && cap_has_pixels(ww, wh))
            ok = TRUE;
    }
    if (!ok) {
        tw = ww; th = wh;
        for (y = 0; y < wh; y++) memset(g_cap_bits + y * g_cap_w, 0, (size_t)ww * 4);
        if (PrintWindow(hwnd, g_cap_dc, 0) && cap_has_pixels(ww, wh))
            ok = TRUE;
    }
    if (!ok && cw >= 64 && ch >= 48) {
        HDC sdc = GetDC(hwnd);
        if (sdc) {
            tw = cw; th = ch;
            if (BitBlt(g_cap_dc, 0, 0, cw, ch, sdc, 0, 0, SRCCOPY))
                ok = TRUE;
            ReleaseDC(hwnd, sdc);
        }
    }
    if (!ok || tw <= 0 || th <= 0) return 0;
    GdiFlush();

    if (!*out_px || *out_w != tw || *out_h != th) {
        uint32_t *nb = (uint32_t *)realloc(*out_px, (size_t)tw * (size_t)th * 4);
        if (!nb) return 0;
        *out_px = nb;
        *out_w = tw;
        *out_h = th;
    }

    for (y = 0; y < th; y++) {
        const uint32_t *srow = g_cap_bits + y * g_cap_w;
        uint32_t *drow = *out_px + y * tw;
        for (x = 0; x < tw; x++)
            drow[x] = srow[x] | 0xFF000000u; /* force opaque alpha */
    }
    return 1;
}

/* Extract real 16x16 BGRA32 app icon with two-pass black/white DIB alpha recovery. */
int wincap_get_icon(HWND hwnd, uint32_t out_icon[16 * 16])
{
    HICON hicon = NULL;
    DWORD_PTR res = 0;
    HDC dc = NULL;
    HBITMAP bmp_b = NULL, bmp_w = NULL, old_b = NULL;
    BITMAPINFO bi;
    uint32_t *px_b = NULL, *px_w = NULL;
    int i;

    if (!hwnd || !IsWindow(hwnd) || !out_icon) return 0;

#ifndef ICON_SMALL2
#define ICON_SMALL2 2
#endif
    if (SendMessageTimeoutW(hwnd, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 50, &res) && res)
        hicon = (HICON)res;
    if (!hicon && SendMessageTimeoutW(hwnd, WM_GETICON, ICON_SMALL, 0, SMTO_ABORTIFHUNG, 50, &res) && res)
        hicon = (HICON)res;
    if (!hicon)
        hicon = (HICON)(ULONG_PTR)GetClassLongPtrW(hwnd, GCLP_HICONSM);
    if (!hicon && SendMessageTimeoutW(hwnd, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 50, &res) && res)
        hicon = (HICON)res;
    if (!hicon)
        hicon = (HICON)(ULONG_PTR)GetClassLongPtrW(hwnd, GCLP_HICON);
    if (!hicon) return 0;

    dc = CreateCompatibleDC(NULL);
    if (!dc) return 0;

    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = 16;
    bi.bmiHeader.biHeight      = -16; /* top-down */
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    bmp_b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px_b, NULL, 0);
    bmp_w = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px_w, NULL, 0);
    if (!bmp_b || !bmp_w || !px_b || !px_w) {
        if (bmp_b) DeleteObject(bmp_b);
        if (bmp_w) DeleteObject(bmp_w);
        DeleteDC(dc);
        return 0;
    }

    /* Pass 1: draw onto pure black */
    memset(px_b, 0x00, 16 * 16 * 4);
    old_b = (HBITMAP)SelectObject(dc, bmp_b);
    DrawIconEx(dc, 0, 0, hicon, 16, 16, 0, NULL, DI_NORMAL);

    /* Pass 2: draw onto pure white */
    memset(px_w, 0xFF, 16 * 16 * 4);
    SelectObject(dc, bmp_w);
    DrawIconEx(dc, 0, 0, hicon, 16, 16, 0, NULL, DI_NORMAL);

    SelectObject(dc, old_b);
    GdiFlush();

    /* Exact alpha recovery: W - B = (1 - a) * 255 => a = 255 - (W - B) */
    for (i = 0; i < 16 * 16; i++) {
        int rb = (int)((px_b[i] >> 16) & 255u);
        int gb = (int)((px_b[i] >>  8) & 255u);
        int bb = (int)( px_b[i]        & 255u);
        int rw = (int)((px_w[i] >> 16) & 255u);
        int gw = (int)((px_w[i] >>  8) & 255u);
        int bw = (int)( px_w[i]        & 255u);
        int ar = 255 - (rw - rb);
        int ag = 255 - (gw - gb);
        int ab = 255 - (bw - bb);
        int a  = (ar + ag + ab + 1) / 3;
        if (a <= 0) {
            out_icon[i] = 0;
        } else {
            int r, g, b;
            if (a > 255) a = 255;
            r = (rb * 255) / a; if (r > 255) r = 255;
            g = (gb * 255) / a; if (g > 255) g = 255;
            b = (bb * 255) / a; if (b > 255) b = 255;
            out_icon[i] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }

    DeleteObject(bmp_b);
    DeleteObject(bmp_w);
    DeleteDC(dc);
    return 1;
}
