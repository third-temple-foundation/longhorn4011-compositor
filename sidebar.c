/* sidebar.c - Phase 4 Complete Authentic Longhorn 4011 Sidebar (RSF1 PNGs + verified tiles). */
#include "sidebar.h"
#include "text_gdi.h"
#include "lh_media.h"
#include <shellapi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void load_slide_image(LhSidebar *sb, int idx)
{
    PlexImage tmp;
    idx = idx % LH_WP_COUNT;
    if (plex_load_bmp_rel(lh_wallpaper_file(idx), &tmp)) {
        free(sb->slide_img.px);
        sb->slide_img = tmp;
        sb->slide_idx = idx;
    }
}

static void launch_sidebardata(LhSidebar *sb, HWND comp_hwnd)
{
    char exe[MAX_PATH], cmd[MAX_PATH + 64], *slash;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);

    if (GetModuleFileNameA(NULL, exe, MAX_PATH) == 0) return;
    slash = strrchr(exe, '\\');
    if (!slash) slash = strrchr(exe, '/');
    if (slash) *(slash + 1) = '\0';
    else exe[0] = '\0';

    _snprintf(cmd, sizeof(cmd) - 1, "\"%slh_sidebardata.exe\" %lu", exe, (unsigned long)(uintptr_t)comp_hwnd);
    cmd[sizeof(cmd) - 1] = '\0';

    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        sb->child_proc = pi.hProcess;
    }
}

void sidebar_init(LhSidebar *sb, HWND compositor_hwnd)
{
    memset(sb, 0, sizeof(*sb));
    sb->visible = 1;
    sb->hover_file = -1;
    sb->dirty = 1;
    load_slide_image(sb, 0);
    if (compositor_hwnd) launch_sidebardata(sb, compositor_hwnd);
}

void sidebar_shutdown(LhSidebar *sb)
{
    if (sb->child_proc) {
        TerminateProcess(sb->child_proc, 0);
        CloseHandle(sb->child_proc);
        sb->child_proc = NULL;
    }
    free(sb->slide_img.px); sb->slide_img.px = NULL;
    free(sb->buf); sb->buf = NULL;
}

void sidebar_on_copydata(LhSidebar *sb, const LhSidebarTelemetry *tel)
{
    if (!tel || tel->magic != LH_SIDEBARDATA_MAGIC) return;
    sb->tel = *tel;
    sb->has_telemetry = 1;
    sb->last_tel_ms = GetTickCount();
    sb->dirty = 1;
}

static void draw_line_aa(uint32_t *dst, int dw, int dh,
                         int x0, int y0, int x1, int y1, uint32_t col, int thick)
{
    int dx = abs(x1 - x0), dy = abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1, sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        int oy, ox;
        for (oy = -thick; oy <= thick; oy++)
            for (ox = -thick; ox <= thick; ox++) {
                int px = x0 + ox, py = y0 + oy;
                if (px >= 0 && px < dw && py >= 0 && py < dh)
                    dst[py * dw + px] = col;
            }
        if (x0 == x1 && y0 == y1) break;
        {
            int e2 = err * 2;
            if (e2 > -dy) { err -= dy; x0 += sx; }
            if (e2 <  dx) { err += dx; y0 += sy; }
        }
    }
}

static void fill_r(uint32_t *dst, int dw, int dh, int x, int y, int w, int h, uint32_t col)
{
    int ix, iy;
    for (iy = y; iy < y + h; iy++) {
        if (iy < 0 || iy >= dh) continue;
        for (ix = x; ix < x + w; ix++) {
            if (ix < 0 || ix >= dw) continue;
            dst[iy * dw + ix] = col;
        }
    }
}

static void draw_tile_hdr(uint32_t *buf, int w, int h, int y, const char *title)
{
    plex_blit_9slice(buf, w, h, PLEX_ASSET_SIDEBAR_TILEHDR, 0, 6, y, w - 12, 20);
    text_gdi_draw_a(buf, w, h, 12, y + 3, w - 34, 15, title, PLEX_FONT_BOLD11, 0xDCEAFFu, 0, 0, 0, 0);
    plex_blit_centered(buf, w, h, PLEX_ASSET_SIDEBAR_CHEVRON_DOWN, 0, w - 24, y + 2, 16, 16);
}

void sidebar_render(LhSidebar *sb, int h, DWORD now_ms, const LhConfig *cfg)
{
    SYSTEMTIME st;
    int y = 0;
    const int w = LH_SIDEBAR_W;

    if (!sb->visible || h <= 0) return;
    if (sb->buf_h != h) {
        free(sb->buf);
        sb->buf = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
        sb->buf_h = h;
        sb->dirty = 1;
    }
    if (!sb->buf) return;

    if (now_ms - sb->last_sec_tick >= 1000) {
        sb->last_sec_tick = now_ms;
        sb->dirty = 1;
    }
    if (cfg && cfg->tile_slideshow && (now_ms - sb->last_slide_ms >= 8000)) {
        sb->last_slide_ms = now_ms;
        load_slide_image(sb, (sb->slide_idx + 1) % LH_WP_COUNT);
        sb->dirty = 1;
    }
    if (!sb->dirty) return;

    sb->search_y0 = sb->search_y1 = -1;
    sb->slide_y0  = sb->slide_y1  = -1;
    sb->files_y0  = sb->files_y1  = -1;

    memset(sb->buf, 0, (size_t)w * (size_t)h * 4);
    /* 1. Authentic Sidebar.BACK (RSF1 316) */
    plex_blit_9slice(sb->buf, w, h, PLEX_ASSET_SIDEBAR_BACK, 0, 0, 0, w, h);
    /* 2. Authentic Sidebar.TITLEBACK (RSF1 315) */
    plex_blit_9slice(sb->buf, w, h, PLEX_ASSET_SIDEBAR_TITLEBACK, 0, 0, 0, w, 27);
    text_gdi_draw_a(sb->buf, w, h, 8, 6, w - 16, 16, "Longhorn Sidebar",
                    PLEX_FONT_BOLD11, 0xFFFFFFu, 1, 1, 1, 0x0A1C40u);
    y = 30;
    GetLocalTime(&st);

    /* 3. Verified ClockTile (RSF1 353 + 354) */
    if (!cfg || cfg->tile_clock) {
        int cx = w / 2, cy = y + 58;
        double ha = ((st.wHour % 12) + st.wMinute / 60.0) * (M_PI / 6.0) - M_PI / 2.0;
        double ma = (st.wMinute + st.wSecond / 60.0) * (M_PI / 30.0) - M_PI / 2.0;
        double sa = st.wSecond * (M_PI / 30.0) - M_PI / 2.0;

        plex_blit_centered(sb->buf, w, h, PLEX_ASSET_SIDEBAR_CLOCK_BG, 0, (w - 142) / 2, y, 142, 116);
        draw_line_aa(sb->buf, w, h, cx, cy, cx + (int)(cos(ha) * 26.0), cy + (int)(sin(ha) * 26.0), 0xFF1A2848u, 1);
        draw_line_aa(sb->buf, w, h, cx, cy, cx + (int)(cos(ma) * 38.0), cy + (int)(sin(ma) * 38.0), 0xFF102040u, 1);
        draw_line_aa(sb->buf, w, h, cx, cy, cx + (int)(cos(sa) * 41.0), cy + (int)(sin(sa) * 41.0), 0xFFCC2222u, 0);
        plex_blit_centered(sb->buf, w, h, PLEX_ASSET_SIDEBAR_CLOCK_GLASS, 0, (w - 142) / 2, y, 142, 116);
        y += 118;
    }

    /* 4. Verified DigClockTile */
    if (!cfg || cfg->tile_digclock) {
        char tbuf[48];
        _snprintf(tbuf, sizeof(tbuf) - 1, "%02u:%02u:%02u  %04u-%02u-%02u",
                  (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
                  (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay);
        tbuf[sizeof(tbuf) - 1] = '\0';
        text_gdi_draw_a(sb->buf, w, h, 4, y, w - 8, 16, tbuf, PLEX_FONT_TASKBAR, 0xFFFFFFu, 1, 1, 1, 0x0A1838u);
        y += 19;
    }

    plex_blit_9slice(sb->buf, w, h, PLEX_ASSET_SIDEBAR_TILESIZER, 0, 8, y, w - 16, 7);
    y += 10;

    /* 5. Verified SearchTile -> opens Phase 5 WinFS Local Search */
    if ((!cfg || cfg->tile_search) && y + 54 < h - 50) {
        draw_tile_hdr(sb->buf, w, h, y, "SearchTile (WinFS)");
        y += 22;
        sb->search_y0 = y;
        sb->search_y1 = y + 26;
        plex_blit_9slice(sb->buf, w, h,
                         sb->search_hover ? PLEX_ASSET_SIDEBAR_TASK_HOT : PLEX_ASSET_SIDEBAR_TASK_NORMAL,
                         0, 8, y, w - 16, 24);
        plex_blit_shell_icon(sb->buf, w, h, LH_ICON_SEARCH, 12, y + 4, 16);
        text_gdi_draw_a(sb->buf, w, h, 32, y + 5, w - 42, 16, "Search Files (Ctrl+F)",
                        PLEX_FONT_TASKBAR, 0xFFFFFFu, 0, 0, 0, 0);
        y += 30;
    }

    /* 6. Verified SlideShow Tile (CustomizeSlideShowElement) */
    if (cfg && cfg->tile_slideshow && y + 114 < h - 50) {
        draw_tile_hdr(sb->buf, w, h, y, "SlideShow");
        y += 22;
        sb->slide_y0 = y;
        sb->slide_y1 = y + 86;
        fill_r(sb->buf, w, h, 10, y, w - 20, 84, 0xFF102040u);
        if (sb->slide_img.px) {
            plex_blit_bgra_scaled(sb->buf, w, h, sb->slide_img.px, sb->slide_img.w, sb->slide_img.h,
                                  12, y + 2, w - 24, 80);
        }
        y += 90;
    }

    /* 7. Out-of-proc System Monitor (lh_sidebardata.exe via WM_COPYDATA 0x400) */
    if ((!cfg || cfg->tile_sysmon) && y + 88 < h - 50) {
        char line[64];
        draw_tile_hdr(sb->buf, w, h, y, "System Monitor");
        y += 24;
        if (sb->has_telemetry) {
            int bar_w = w - 24;
            int cpu_fill = (int)((sb->tel.cpu_pct * (uint32_t)bar_w) / 100u);
            int ram_fill = (int)((sb->tel.ram_pct * (uint32_t)bar_w) / 100u);
            _snprintf(line, sizeof(line) - 1, "CPU: %u%%", (unsigned)sb->tel.cpu_pct);
            line[sizeof(line) - 1] = '\0';
            text_gdi_draw_a(sb->buf, w, h, 12, y, bar_w, 14, line, PLEX_FONT_TASKBAR, 0xFFFFFFu, 0, 0, 0, 0);
            y += 15;
            fill_r(sb->buf, w, h, 12, y, bar_w, 7, 0xFF152A54u);
            fill_r(sb->buf, w, h, 12, y, cpu_fill, 7, 0xFF56B8FFu);
            y += 11;

            _snprintf(line, sizeof(line) - 1, "RAM: %u%% (%u/%u MB)",
                      (unsigned)sb->tel.ram_pct, (unsigned)sb->tel.ram_used_mb, (unsigned)sb->tel.ram_total_mb);
            line[sizeof(line) - 1] = '\0';
            text_gdi_draw_a(sb->buf, w, h, 12, y, bar_w, 14, line, PLEX_FONT_TASKBAR, 0xFFFFFFu, 0, 0, 0, 0);
            y += 15;
            fill_r(sb->buf, w, h, 12, y, bar_w, 7, 0xFF152A54u);
            fill_r(sb->buf, w, h, 12, y, ram_fill, 7, 0xFF7CE87Cu);
            y += 12;
        } else {
            text_gdi_draw_a(sb->buf, w, h, 12, y, w - 24, 16, "Waiting SidebarData...",
                            PLEX_FONT_TASKBAR, 0xB8D4F8u, 0, 0, 0, 0);
            y += 22;
        }
    }

    /* 8. Clickable Desktop Files Tile (out-of-proc lh_sidebardata.exe) */
    if ((!cfg || cfg->tile_files) && y + 54 < h - 50) {
        int i, max_f = (h - 54 - (y + 24)) / 22;
        if (max_f > (int)sb->tel.file_count) max_f = (int)sb->tel.file_count;
        if (max_f > LH_SIDEBAR_MAX_FILES) max_f = LH_SIDEBAR_MAX_FILES;
        draw_tile_hdr(sb->buf, w, h, y, "Desktop Files");
        y += 24;
        sb->files_y0 = y;
        for (i = 0; i < max_f; i++) {
            plex_blit_9slice(sb->buf, w, h,
                             (sb->hover_file == i) ? PLEX_ASSET_SIDEBAR_TASK_SEL : PLEX_ASSET_SIDEBAR_TASK_NORMAL,
                             0, 8, y, w - 16, 20);
            text_gdi_draw_w(sb->buf, w, h, 14, y + 3, w - 28, 15,
                            sb->tel.files[i], PLEX_FONT_TASKBAR, 0xFFFFFFu, 0, 0, 0, 0);
            y += 22;
        }
        sb->files_y1 = y;
    }

    /* 9. Bottom Rescan Button (RSF1 370 / 371) */
    if (h > 60) {
        int by = h - 46;
        plex_blit_9slice(sb->buf, w, h,
                         sb->btn_hover ? PLEX_ASSET_SIDEBAR_BTN_HOT : PLEX_ASSET_SIDEBAR_BTN,
                         0, 12, by, w - 24, 34);
        text_gdi_draw_a(sb->buf, w, h, 12, by + 9, w - 24, 18, "Rescan Windows",
                        PLEX_FONT_BOLD11, 0x10285Au, 1, 0, 0, 0);
    }

    sb->gen++;
    sb->dirty = 0;
}

int sidebar_mouse_move(LhSidebar *sb, int lx, int ly, int h)
{
    int bh = 0, sh = 0, hf = -1;
    if (!sb->visible) return 0;
    if (lx >= 12 && lx < LH_SIDEBAR_W - 12 && ly >= h - 46 && ly < h - 12) bh = 1;
    if (sb->search_y0 >= 0 && lx >= 8 && lx < LH_SIDEBAR_W - 8 && ly >= sb->search_y0 && ly < sb->search_y1) sh = 1;
    if (sb->files_y0 >= 0 && lx >= 8 && lx < LH_SIDEBAR_W - 8 && ly >= sb->files_y0 && ly < sb->files_y1) {
        hf = (ly - sb->files_y0) / 22;
        if (hf >= (int)sb->tel.file_count) hf = -1;
    }
    if (bh != sb->btn_hover || sh != sb->search_hover || hf != sb->hover_file) {
        sb->btn_hover = bh;
        sb->search_hover = sh;
        sb->hover_file = hf;
        sb->dirty = 1;
    }
    return 0;
}

int sidebar_mouse_click(LhSidebar *sb, int lx, int ly, int h)
{
    if (!sb->visible) return SB_ACT_NONE;
    if (lx >= 12 && lx < LH_SIDEBAR_W - 12 && ly >= h - 46 && ly < h - 12) {
        lh_media_play_sound(LH_SND_MENU);
        return SB_ACT_RESCAN;
    }
    if (sb->search_y0 >= 0 && lx >= 8 && lx < LH_SIDEBAR_W - 8 && ly >= sb->search_y0 && ly < sb->search_y1) {
        return SB_ACT_OPEN_SEARCH;
    }
    if (sb->slide_y0 >= 0 && lx >= 10 && lx < LH_SIDEBAR_W - 10 && ly >= sb->slide_y0 && ly < sb->slide_y1) {
        load_slide_image(sb, (sb->slide_idx + 1) % LH_WP_COUNT);
        sb->last_slide_ms = GetTickCount();
        sb->dirty = 1;
        lh_media_play_sound(LH_SND_MENU);
        return SB_ACT_NEXT_SLIDE;
    }
    if (sb->files_y0 >= 0 && lx >= 8 && lx < LH_SIDEBAR_W - 8 && ly >= sb->files_y0 && ly < sb->files_y1) {
        int idx = (ly - sb->files_y0) / 22;
        if (idx >= 0 && idx < (int)sb->tel.file_count) {
            wchar_t up[MAX_PATH], full[MAX_PATH];
            if (GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH) > 0) {
                _snwprintf(full, MAX_PATH - 1, L"%ls\\Desktop\\%ls", up, sb->tel.files[idx]);
                full[MAX_PATH - 1] = 0;
                lh_media_play_sound(LH_SND_MENU);
                ShellExecuteW(NULL, L"open", full, NULL, NULL, SW_SHOWNORMAL);
                return SB_ACT_OPENED_FILE;
            }
        }
    }
    return SB_ACT_NONE;
}
