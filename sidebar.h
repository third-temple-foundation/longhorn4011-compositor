/* sidebar.h - Phase 4 Complete Authentic Longhorn 4011 Right-Docked Sidebar.
 * Verified tiles from Microsoft.Windows.Client.dll (WIM 0x8AB):
 *   ClockTile, DigClockTile, SearchTile, SlideShow, plus out-of-proc lh_sidebardata.exe (WM_COPYDATA 0x400). */
#ifndef LH_SIDEBAR_H
#define LH_SIDEBAR_H

#include <windows.h>
#include <stdint.h>
#include "sidebardata_proto.h"
#include "lh_settings.h"
#include "plex_chrome.h"

#define LH_SIDEBAR_W 168

enum SidebarClickAction {
    SB_ACT_NONE         = 0,
    SB_ACT_RESCAN       = 1,
    SB_ACT_OPEN_SEARCH  = 2,
    SB_ACT_OPENED_FILE  = 3,
    SB_ACT_NEXT_SLIDE   = 4
};

typedef struct LhSidebar {
    int        visible;
    int        has_telemetry;
    LhSidebarTelemetry tel;
    DWORD      last_tel_ms;
    HANDLE     child_proc;
    int        btn_hover;
    int        hover_file;
    int        search_hover;
    /* Dynamic hit rects computed during render */
    int        search_y0, search_y1;
    int        slide_y0, slide_y1;
    int        files_y0, files_y1;
    int        slide_idx;
    DWORD      last_slide_ms;
    PlexImage  slide_img;
    uint32_t  *buf;
    int        buf_h;
    uint32_t   gen;
    int        dirty;
    DWORD      last_sec_tick;
} LhSidebar;

void sidebar_init(LhSidebar *sb, HWND compositor_hwnd);
void sidebar_shutdown(LhSidebar *sb);
void sidebar_on_copydata(LhSidebar *sb, const LhSidebarTelemetry *tel);
void sidebar_render(LhSidebar *sb, int h, DWORD now_ms, const LhConfig *cfg);

int  sidebar_mouse_move(LhSidebar *sb, int lx, int ly, int h);
int  sidebar_mouse_click(LhSidebar *sb, int lx, int ly, int h);

#endif
