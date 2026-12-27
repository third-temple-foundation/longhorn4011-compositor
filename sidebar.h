/* sidebar.h - Authentic Longhorn 4011 Right-Docked Sidebar (RSF1 PNGs + lh_sidebardata.exe). */
#ifndef LH_SIDEBAR_H
#define LH_SIDEBAR_H

#include <windows.h>
#include <stdint.h>
#include "sidebardata_proto.h"

#define LH_SIDEBAR_W 160

typedef struct LhSidebar {
    int        visible;
    int        has_telemetry;
    LhSidebarTelemetry tel;
    DWORD      last_tel_ms;
    HANDLE     child_proc;
    int        btn_hover;     /* 1 = hovering bottom Rescan button */
    uint32_t  *buf;           /* LH_SIDEBAR_W * h BGRA32 */
    int        buf_h;
    uint32_t   gen;
    int        dirty;
    DWORD      last_sec_tick;
} LhSidebar;

void sidebar_init(LhSidebar *sb, HWND compositor_hwnd);
void sidebar_shutdown(LhSidebar *sb);
void sidebar_on_copydata(LhSidebar *sb, const LhSidebarTelemetry *tel);
void sidebar_render(LhSidebar *sb, int h, DWORD now_ms);

/* Hit test inside sidebar-local coordinates (lx = mx - (screen_w - LH_SIDEBAR_W), ly = my).
 * Returns 1 if bottom Rescan button was clicked. */
int  sidebar_mouse_move(LhSidebar *sb, int lx, int ly, int h);
int  sidebar_mouse_click(LhSidebar *sb, int lx, int ly, int h);

#endif
