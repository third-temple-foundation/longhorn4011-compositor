/* tray_info.c - Real Windows System Tray telemetry (GetSystemPowerStatus, wininet, winmm). */
#include "tray_info.h"
#include "lh_media.h"
#include <stdio.h>
#include <string.h>

typedef BOOL (WINAPI *PFN_InternetGetConnectedState)(LPDWORD lpdwFlags, DWORD dwReserved);

static HMODULE g_wininet = NULL;
static PFN_InternetGetConnectedState g_net_state = NULL;

void tray_info_init(LhTrayInfo *ti)
{
    memset(ti, 0, sizeof(*ti));
    ti->ac_online = 1;
    ti->battery_pct = -1;
    ti->vol_pct = 100;
    if (!g_wininet) {
        g_wininet = LoadLibraryA("wininet.dll");
        if (g_wininet)
            g_net_state = (PFN_InternetGetConnectedState)(void *)GetProcAddress(g_wininet, "InternetGetConnectedState");
    }
    tray_info_poll(ti, GetTickCount());
}

void tray_info_shutdown(void)
{
    if (g_wininet) {
        FreeLibrary(g_wininet);
        g_wininet = NULL;
        g_net_state = NULL;
    }
}

int tray_info_poll(LhTrayInfo *ti, DWORD now_ms)
{
    SYSTEM_POWER_STATUS sps;
    DWORD flags = 0;
    int ac = 1, has_bat = 0, bat = -1, net = 1, vol, mut;
    int changed = 0;

    if (ti->last_poll_ms != 0 && (now_ms - ti->last_poll_ms) < 2000)
        return 0;
    ti->last_poll_ms = now_ms;

    if (GetSystemPowerStatus(&sps)) {
        ac = (sps.ACLineStatus != 0) ? 1 : 0;
        if (sps.BatteryFlag != 128 && sps.BatteryFlag != 255 && sps.BatteryLifePercent <= 100) {
            has_bat = 1;
            bat = (int)sps.BatteryLifePercent;
        }
    }
    if (g_net_state) {
        net = g_net_state(&flags, 0) ? 1 : 0;
    }
    mut = lh_media_is_muted();
    vol = lh_media_get_system_volume_pct();

    if (ac != ti->ac_online || has_bat != ti->has_battery || bat != ti->battery_pct ||
        net != ti->net_connected || vol != ti->vol_pct || mut != ti->muted) {
        ti->ac_online = ac;
        ti->has_battery = has_bat;
        ti->battery_pct = bat;
        ti->net_connected = net;
        ti->vol_pct = vol;
        ti->muted = mut;
        changed = 1;
    }
    return changed;
}

static void put_px(uint32_t *dst, int dw, int dh, int x, int y, uint32_t col)
{
    if (x >= 0 && x < dw && y >= 0 && y < dh)
        dst[y * dw + x] = col;
}

static void fill_r(uint32_t *dst, int dw, int dh, int x, int y, int w, int h, uint32_t col)
{
    int ix, iy;
    for (iy = y; iy < y + h; iy++)
        for (ix = x; ix < x + w; ix++)
            put_px(dst, dw, dh, ix, iy, col);
}

int tray_info_draw_icons(const LhTrayInfo *ti, uint32_t *dst, int dw, int dh, int x, int y)
{
    int cx = x;
    uint32_t white = 0xFFFFFFFFu;
    uint32_t dim   = 0xFF9ABCE8u;

    /* 1. Volume speaker icon (14x14) */
    fill_r(dst, dw, dh, cx + 1, y + 5, 3, 4, white);
    fill_r(dst, dw, dh, cx + 4, y + 3, 2, 8, white);
    fill_r(dst, dw, dh, cx + 6, y + 2, 1, 10, white);
    if (ti->muted) {
        int i;
        for (i = 0; i < 6; i++) {
            put_px(dst, dw, dh, cx + 8 + i, y + 4 + i, 0xFFFF5050u);
            put_px(dst, dw, dh, cx + 13 - i, y + 4 + i, 0xFFFF5050u);
        }
    } else {
        if (ti->vol_pct > 10) fill_r(dst, dw, dh, cx + 9, y + 5, 1, 4, 0xFFB8E2FFu);
        if (ti->vol_pct > 50) fill_r(dst, dw, dh, cx + 11, y + 3, 1, 8, 0xFFB8E2FFu);
    }
    cx += 18;

    /* 2. Network monitor icon (14x14) */
    {
        uint32_t scr = ti->net_connected ? 0xFF56E07Au : 0xFFE05656u;
        fill_r(dst, dw, dh, cx + 1, y + 2, 11, 8, white);
        fill_r(dst, dw, dh, cx + 2, y + 3, 9, 6, scr);
        fill_r(dst, dw, dh, cx + 5, y + 10, 3, 2, white);
        fill_r(dst, dw, dh, cx + 3, y + 12, 7, 1, dim);
    }
    cx += 18;

    /* 3. Power / Battery icon (14x14) */
    if (ti->has_battery) {
        int bw = (ti->battery_pct * 8) / 100;
        uint32_t bcol = (ti->battery_pct > 25) ? 0xFF66EE77u : 0xFFFF6644u;
        fill_r(dst, dw, dh, cx + 1, y + 3, 10, 8, white);
        fill_r(dst, dw, dh, cx + 2, y + 4, 8, 6, 0xFF1A3460u);
        if (bw > 0) fill_r(dst, dw, dh, cx + 2, y + 4, bw, 6, bcol);
        fill_r(dst, dw, dh, cx + 11, y + 5, 2, 4, white);
    } else {
        /* AC plug icon (desktop PC like DEADBYTE) */
        fill_r(dst, dw, dh, cx + 3, y + 2, 2, 3, white);
        fill_r(dst, dw, dh, cx + 8, y + 2, 2, 3, white);
        fill_r(dst, dw, dh, cx + 2, y + 5, 9, 4, 0xFFB8E2FFu);
        fill_r(dst, dw, dh, cx + 5, y + 9, 3, 4, white);
    }
    cx += 18;

    return cx - x;
}

void tray_info_format_tooltip(const LhTrayInfo *ti, char *out, int cap)
{
    SYSTEMTIME st;
    char pwr[48];
    GetLocalTime(&st);
    if (ti->has_battery)
        _snprintf(pwr, sizeof(pwr) - 1, "Battery %d%% (%s)", ti->battery_pct, ti->ac_online ? "AC" : "DC");
    else
        _snprintf(pwr, sizeof(pwr) - 1, "AC Power");
    pwr[sizeof(pwr) - 1] = '\0';

    _snprintf(out, (size_t)cap - 1, "%04u-%02u-%02u | Net: %s | %s | Vol: %s%d%%",
              (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
              ti->net_connected ? "Online" : "Offline",
              pwr,
              ti->muted ? "Muted " : "",
              ti->vol_pct);
    out[cap - 1] = '\0';
}
