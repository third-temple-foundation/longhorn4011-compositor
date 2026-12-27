/* tray_info.h - Real Windows System Tray info (Power/Battery, Network, Volume, Clock) & tooltips. */
#ifndef LH_TRAY_INFO_H
#define LH_TRAY_INFO_H

#include <windows.h>
#include <stdint.h>

typedef struct LhTrayInfo {
    int   ac_online;        /* 1 = AC power, 0 = battery */
    int   has_battery;      /* 1 = battery present */
    int   battery_pct;      /* 0..100, -1 if unknown */
    int   net_connected;    /* 1 = online */
    int   vol_pct;          /* 0..100 */
    int   muted;
    DWORD last_poll_ms;
} LhTrayInfo;

void tray_info_init(LhTrayInfo *ti);
void tray_info_shutdown(void);
/* Polls real OS APIs at most every 2000 ms. Returns 1 if values changed. */
int  tray_info_poll(LhTrayInfo *ti, DWORD now_ms);

/* Draw compact tray icons (volume, network, battery) into BGRA32 buffer at (x, y).
 * Returns total width consumed. */
int  tray_info_draw_icons(const LhTrayInfo *ti, uint32_t *dst, int dw, int dh, int x, int y);

/* Format hover tooltip string into out (cap bytes). */
void tray_info_format_tooltip(const LhTrayInfo *ti, char *out, int cap);

#endif
