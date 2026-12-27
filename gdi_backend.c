/* gdi_backend.c - software rasterizer present path copied from MILRender.dll:
 * CreateCompatibleDC + top-down 32-bpp BI_RGB CreateDIBSection, CPU composite,
 * GetDC, SetStretchBltMode(COLORONCOLOR), BitBlt(..., SRCCOPY), ReleaseDC. */
#include "gdi_backend.h"
#include "plex_theme.h"
#include <string.h>

static HWND    g_hwnd;
static HDC     g_memdc;
static HBITMAP g_dib, g_old;
static uint32_t *g_bits;
static int g_w, g_h;

static void destroy_dib(void)
{
    if (g_memdc) {
        if (g_old) SelectObject(g_memdc, g_old);
        DeleteDC(g_memdc);
    }
    if (g_dib) DeleteObject(g_dib);
    g_memdc = NULL; g_dib = NULL; g_old = NULL; g_bits = NULL;
}

static int create_dib(int w, int h)
{
    BITMAPINFO bi;
    void *bits = NULL;
    destroy_dib();
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;          /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    g_memdc = CreateCompatibleDC(NULL);
    g_dib = CreateDIBSection(g_memdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!g_memdc || !g_dib || !bits) { destroy_dib(); return 0; }
    g_old = (HBITMAP)SelectObject(g_memdc, g_dib);
    g_bits = (uint32_t *)bits;
    g_w = w; g_h = h;
    return 1;
}

int gdi_backend_init(HWND hwnd, int w, int h)
{
    g_hwnd = hwnd;
    return create_dib(w, h);
}

void gdi_backend_shutdown(void) { destroy_dib(); }

int gdi_backend_resize(int w, int h)
{
    if (w <= 0 || h <= 0) return 0;
    return create_dib(w, h);
}

int gdi_backend_draw(const LhLayer *layers, int n, int w, int h, unsigned long bg)
{
    HDC hdc;
    int oldmode;
    if (!g_bits) return -1;
    if (w != g_w || h != g_h) { if (!create_dib(w, h)) return -1; }
    comp_raster_layers(g_bits, g_w, g_h, layers, n, (uint32_t)bg);
    hdc = GetDC(g_hwnd);
    if (!hdc) return 0;
    oldmode = SetStretchBltMode(hdc, COLORONCOLOR);
    BitBlt(hdc, 0, 0, g_w, g_h, g_memdc, 0, 0, SRCCOPY);
    SetStretchBltMode(hdc, oldmode);
    ReleaseDC(g_hwnd, hdc);
    return 1;
}
