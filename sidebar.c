/* sidebar.c - Authentic Longhorn 4011 Sidebar rendered from RSF1 BLOB PNGs (plex.msstyles)
 * and live telemetry from out-of-process lh_sidebardata.exe over WM_COPYDATA (0x400). */
#include "sidebar.h"
#include "plex_chrome.h"
#include "plex_assets_meta.h"
#include "text_gdi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void blend_px(uint32_t *dst, int dw, int dh, int x, int y, uint32_t argb)
{
    uint32_t sa = (argb >> 24) & 255u;
    uint32_t d, da, sr, sg, sb, dr, dg, db, oa, or_, og, ob;
    if (x < 0 || y < 0 || x >= dw || y >= dh || sa == 0) return;
    d = dst[y * dw + x];
    if (sa == 255) { dst[y * dw + x] = argb; return; }
    da = (d >> 24) & 255u;
    sr = (argb >> 16) & 255u; sg = (argb >> 8) & 255u; sb = argb & 255u;
    dr = (d >> 16) & 255u;    dg = (d >> 8) & 255u;    db = d & 255u;
    oa = sa + ((da * (255u - sa) + 127u) / 255u);
    if (oa == 0) { dst[y * dw + x] = 0; return; }
    or_ = (sr * sa + ((dr * da * (255u - sa) + 127u) / 255u) + oa / 2u) / oa;
    og  = (sg * sa + ((dg * da * (255u - sa) + 127u) / 255u) + oa / 2u) / oa;
    ob  = (sb * sa + ((db * da * (255u - sa) + 127u) / 255u) + oa / 2u) / oa;
    if (or_ > 255u) or_ = 255u;
    if (og  > 255u) og  = 255u;
    if (ob  > 255u) ob  = 255u;
    dst[y * dw + x] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
}

/* Crisp antialiased thick line for Longhorn analog clock hands */
static void draw_hand(uint32_t *dst, int dw, int dh,
                      float x0, float y0, float x1, float y1,
                      float thickness, uint32_t rgb)
{
    int minx = (int)floorf((x0 < x1 ? x0 : x1) - thickness - 2.0f);
    int maxx = (int)ceilf ((x0 > x1 ? x0 : x1) + thickness + 2.0f);
    int miny = (int)floorf((y0 < y1 ? y0 : y1) - thickness - 2.0f);
    int maxy = (int)ceilf ((y0 > y1 ? y0 : y1) + thickness + 2.0f);
    float dx = x1 - x0, dy = y1 - y0;
    float len2 = dx * dx + dy * dy;
    int y, x;
    if (len2 < 0.0001f) return;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= dw) maxx = dw - 1;
    if (maxy >= dh) maxy = dh - 1;

    for (y = miny; y <= maxy; y++) {
        for (x = minx; x <= maxx; x++) {
            float px = (float)x + 0.5f - x0;
            float py = (float)y + 0.5f - y0;
            float t = (px * dx + py * dy) / len2;
            float cx, cy, dist, cov;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
            cx = px - t * dx;
            cy = py - t * dy;
            dist = sqrtf(cx * cx + cy * cy);
            cov = (thickness * 0.5f + 0.6f) - dist;
            if (cov > 0.0f) {
                uint32_t a;
                if (cov > 1.0f) cov = 1.0f;
                a = (uint32_t)(cov * 240.0f);
                blend_px(dst, dw, dh, x, y, (a << 24) | (rgb & 0x00FFFFFFu));
            }
        }
    }
}

static void draw_dot(uint32_t *dst, int dw, int dh, float cx, float cy, float r, uint32_t rgb)
{
    int minx = (int)(cx - r - 2.0f), maxx = (int)(cx + r + 2.0f);
    int miny = (int)(cy - r - 2.0f), maxy = (int)(cy + r + 2.0f);
    int y, x;
    for (y = miny; y <= maxy; y++) {
        for (x = minx; x <= maxx; x++) {
            float dx = (float)x + 0.5f - cx;
            float dy = (float)y + 0.5f - cy;
            float cov = (r + 0.6f) - sqrtf(dx * dx + dy * dy);
            if (cov > 0.0f) {
                uint32_t a;
                if (cov > 1.0f) cov = 1.0f;
                a = (uint32_t)(cov * 255.0f);
                blend_px(dst, dw, dh, x, y, (a << 24) | (rgb & 0x00FFFFFFu));
            }
        }
    }
}

static void spawn_sidebardata(LhSidebar *sb, HWND compositor_hwnd)
{
    char exe[MAX_PATH], dir[MAX_PATH], cmd[MAX_PATH * 2];
    char *slash;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;

    if (!compositor_hwnd) return;
    if (GetModuleFileNameA(NULL, exe, MAX_PATH) == 0) return;
    strcpy(dir, exe);
    slash = strrchr(dir, '\\');
    if (!slash) slash = strrchr(dir, '/');
    if (slash) *slash = 0; else strcpy(dir, ".");

    snprintf(cmd, sizeof(cmd), "\"%s\\lh_sidebardata.exe\" %lu",
             dir, (unsigned long)(uintptr_t)compositor_hwnd);

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        sb->child_proc = pi.hProcess;
        CloseHandle(pi.hThread);
    }
}

void sidebar_init(LhSidebar *sb, HWND compositor_hwnd)
{
    memset(sb, 0, sizeof(*sb));
    sb->visible = 1;
    sb->dirty = 1;
    spawn_sidebardata(sb, compositor_hwnd);
}

void sidebar_shutdown(LhSidebar *sb)
{
    if (sb->child_proc) {
        TerminateProcess(sb->child_proc, 0);
        CloseHandle(sb->child_proc);
        sb->child_proc = NULL;
    }
    free(sb->buf);
    sb->buf = NULL;
    sb->buf_h = 0;
}

void sidebar_on_copydata(LhSidebar *sb, const LhSidebarTelemetry *tel)
{
    if (!tel || tel->magic != LH_SIDEBARDATA_MAGIC) return;
    sb->tel = *tel;
    sb->has_telemetry = 1;
    sb->last_tel_ms = GetTickCount();
    sb->dirty = 1;
}

static void draw_tile_header(uint32_t *dst, int w, int h, int y, const char *title)
{
    plex_blit_9slice(dst, w, h, PLEX_ASSET_SIDEBAR_TITLEBACK, 0, 8, y, w - 16, 22);
    text_gdi_draw_a(dst, w, h, 14, y + 3, w - 28, 16, title,
                    PLEX_FONT_BOLD11, 0xFFFFFFu, 0, 1, 1, 0x102850u);
}

static void draw_meter(uint32_t *dst, int w, int h, int x, int y, int mw, int mh,
                       const char *label, int pct)
{
    int fill_w;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    plex_blit_9slice(dst, w, h, PLEX_ASSET_SIDEBAR_TASK_NORMAL, 0, x, y, mw, mh);
    fill_w = (mw * pct) / 100;
    if (fill_w > 6) {
        plex_blit_9slice(dst, w, h, PLEX_ASSET_SIDEBAR_TASK_SEL, 0, x, y, fill_w, mh);
    }
    text_gdi_draw_a(dst, w, h, x + 6, y + 3, mw - 12, mh - 4, label,
                    PLEX_FONT_TASKBAR, 0xFFFFFFu, 0, 1, 1, 0x102850u);
}

void sidebar_render(LhSidebar *sb, int h, DWORD now_ms)
{
    SYSTEMTIME st;
    int w = LH_SIDEBAR_W;
    int y, i;
    char tmp[96];

    if (h <= 0) return;
    if (!sb->buf || sb->buf_h != h) {
        free(sb->buf);
        sb->buf = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
        sb->buf_h = sb->buf ? h : 0;
        sb->dirty = 1;
    }
    if (!sb->buf) return;

    if (!sb->dirty && (now_ms - sb->last_sec_tick) < 500) return;
    sb->last_sec_tick = now_ms;
    sb->dirty = 0;

    memset(sb->buf, 0, (size_t)w * (size_t)h * 4);

    /* 1. Authentic RSF1 Sidebar.BACK (BLOB res 316, 169x1 RGBA) stretched across full height */
    plex_blit_9slice(sb->buf, w, h, PLEX_ASSET_SIDEBAR_BACK, 0, 0, 0, w, h);
    /* Left separator highlight line */
    for (y = 0; y < h; y++) {
        blend_px(sb->buf, w, h, 0, y, 0xB07CB2F5u);
        blend_px(sb->buf, w, h, 1, y, 0x60204A80u);
    }

    GetLocalTime(&st);
    y = 8;

    /* 2. Authentic Longhorn Clock Tile (RSF1 res 353 CLOCKBACKGROUND + res 354 CLOCKGLASS) */
    draw_tile_header(sb->buf, w, h, y, "Clock");
    y += 24;
    if (y + 136 < h) {
        int cx0 = (w - 142) / 2;
        float center_x = (float)cx0 + 71.0f;
        float center_y = (float)y + 58.0f;
        float ang_h = (float)(((st.wHour % 12) + st.wMinute / 60.0) * (M_PI / 6.0) - M_PI * 0.5);
        float ang_m = (float)((st.wMinute + st.wSecond / 60.0) * (M_PI / 30.0) - M_PI * 0.5);
        float ang_s = (float)(st.wSecond * (M_PI / 30.0) - M_PI * 0.5);

        /* Bull-head clock face (RSF 353) */
        plex_blit_centered(sb->buf, w, h, PLEX_ASSET_SIDEBAR_CLOCK_BG, 0, cx0, y, 142, 116);

        /* Real live clock hands */
        draw_hand(sb->buf, w, h, center_x, center_y,
                  center_x + cosf(ang_h) * 26.0f, center_y + sinf(ang_h) * 26.0f, 3.0f, 0x16243Eu);
        draw_hand(sb->buf, w, h, center_x, center_y,
                  center_x + cosf(ang_m) * 37.0f, center_y + sinf(ang_m) * 37.0f, 2.0f, 0x1E3050u);
        draw_hand(sb->buf, w, h, center_x - cosf(ang_s) * 8.0f, center_y - sinf(ang_s) * 8.0f,
                  center_x + cosf(ang_s) * 40.0f, center_y + sinf(ang_s) * 40.0f, 1.2f, 0xCC2222u);
        draw_dot(sb->buf, w, h, center_x, center_y, 3.2f, 0x16243Eu);

        /* Specular glass overlay on top (RSF 354) */
        plex_blit_centered(sb->buf, w, h, PLEX_ASSET_SIDEBAR_CLOCK_GLASS, 0, cx0, y, 142, 116);

        y += 118;
        snprintf(tmp, sizeof(tmp), "%02u:%02u:%02u  %04u-%02u-%02u",
                 (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
                 (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay);
        text_gdi_draw_a(sb->buf, w, h, 6, y, w - 12, 16, tmp,
                        PLEX_FONT_TASKBAR, 0xE8F4FFu, 1, 1, 1, 0x102850u);
        y += 20;
    }

    /* Tile Sizer (RSF 339) */
    if (y + 10 < h) {
        plex_blit_9slice(sb->buf, w, h, PLEX_ASSET_SIDEBAR_TILESIZER, 0, 10, y, w - 20, 7);
        y += 12;
    }

    /* 3. Real System Monitor Tile (live from lh_sidebardata.exe via WM_COPYDATA 0x400) */
    if (y + 104 < h) {
        draw_tile_header(sb->buf, w, h, y, "System Monitor");
        y += 26;
        if (sb->has_telemetry) {
            snprintf(tmp, sizeof(tmp), "CPU: %u%%", (unsigned)sb->tel.cpu_pct);
            draw_meter(sb->buf, w, h, 10, y, w - 20, 20, tmp, (int)sb->tel.cpu_pct);
            y += 24;
            snprintf(tmp, sizeof(tmp), "RAM: %u%% (%uM)",
                     (unsigned)sb->tel.ram_pct, (unsigned)sb->tel.ram_used_mb);
            draw_meter(sb->buf, w, h, 10, y, w - 20, 20, tmp, (int)sb->tel.ram_pct);
            y += 24;
            snprintf(tmp, sizeof(tmp), "Up: %uh %02um  (0x400)",
                     (unsigned)(sb->tel.uptime_sec / 3600u),
                     (unsigned)((sb->tel.uptime_sec / 60u) % 60u));
            text_gdi_draw_a(sb->buf, w, h, 12, y, w - 24, 16, tmp,
                            PLEX_FONT_TASKBAR, 0xCFE4FFu, 0, 1, 1, 0x102850u);
            y += 20;
        } else {
            text_gdi_draw_a(sb->buf, w, h, 12, y + 6, w - 24, 18, "Waiting SidebarData...",
                            PLEX_FONT_TASKBAR, 0xCFE4FFu, 0, 1, 1, 0x102850u);
            y += 40;
        }
    }

    /* Tile Sizer (RSF 339) */
    if (y + 10 < h) {
        plex_blit_9slice(sb->buf, w, h, PLEX_ASSET_SIDEBAR_TILESIZER, 0, 10, y, w - 20, 7);
        y += 12;
    }

    /* 4. Real Desktop Folder Tile (live files from %USERPROFILE%\Desktop) */
    if (y + 60 < h - 46) {
        draw_tile_header(sb->buf, w, h, y, "Desktop");
        y += 25;
        if (sb->has_telemetry && sb->tel.file_count > 0) {
            for (i = 0; i < (int)sb->tel.file_count && y + 17 < h - 46; i++) {
                text_gdi_draw_w(sb->buf, w, h, 14, y, w - 24, 16, sb->tel.files[i],
                                PLEX_FONT_TASKBAR, 0xE8F4FFu, 0, 1, 1, 0x102850u);
                y += 17;
            }
        } else if (sb->has_telemetry) {
            text_gdi_draw_a(sb->buf, w, h, 14, y, w - 24, 16, "(Desktop empty)",
                            PLEX_FONT_TASKBAR, 0xB8D4F5u, 0, 1, 1, 0x102850u);
        }
    }

    /* 5. Bottom Rescan Action Button (RSF 370) */
    if (h >= 50) {
        int by = h - 38;
        plex_blit_9slice(sb->buf, w, h,
                         sb->btn_hover ? PLEX_ASSET_SIDEBAR_TASK_SEL : PLEX_ASSET_SIDEBAR_BTN,
                         0, 12, by, w - 24, 28);
        text_gdi_draw_a(sb->buf, w, h, 12, by + 6, w - 24, 16,
                        sb->has_telemetry ? "Rescan Win (F3)" : "SidebarData...",
                        PLEX_FONT_BOLD11, sb->btn_hover ? 0xFFFFFFu : 0x1C3A6Cu, 1, 0, 0, 0);
    }

    sb->gen++;
}

int sidebar_mouse_move(LhSidebar *sb, int lx, int ly, int h)
{
    int over = (lx >= 12 && lx < LH_SIDEBAR_W - 12 && ly >= h - 38 && ly < h - 10);
    if (over != sb->btn_hover) {
        sb->btn_hover = over;
        sb->dirty = 1;
    }
    return over;
}

int sidebar_mouse_click(LhSidebar *sb, int lx, int ly, int h)
{
    (void)sb;
    return (lx >= 12 && lx < LH_SIDEBAR_W - 12 && ly >= h - 38 && ly < h - 10) ? 1 : 0;
}
