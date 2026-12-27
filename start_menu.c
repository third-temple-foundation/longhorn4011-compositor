/* start_menu.c - Authentic Plex Start Menu composed from NORMALBLUE StartPanel bitmaps:
 * res 185 USERPANE, 183 PROGLIST, 181 PLACESLIST, 175 LOGOFF, 178 MOREPROGRAMS, 184/182 SEPs. */
#include "start_menu.h"
#include "plex_chrome.h"
#include "plex_assets_meta.h"
#include "text_gdi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_prog_names[5] = {
    "Windows PowerShell",
    "Command Prompt",
    "Notepad",
    "File Explorer",
    "Calculator"
};

static const char *g_prog_cmds[5] = {
    "powershell.exe",
    "cmd.exe",
    "notepad.exe",
    "explorer.exe",
    "calc.exe"
};

static const char *g_place_names[5] = {
    "Desktop",
    "Downloads",
    "Rescan Windows (F3)",
    "Toggle Sidebar (F5)",
    "Toggle Animations (F4)"
};

static void fill_rect_alpha(uint32_t *dst, int dw, int dh, int x0, int y0, int w, int h, uint32_t argb)
{
    int x, y;
    uint32_t sa = (argb >> 24) & 255u;
    uint32_t sr = (argb >> 16) & 255u, sg = (argb >> 8) & 255u, sb = argb & 255u;
    if (sa == 0) return;
    for (y = y0; y < y0 + h; y++) {
        if (y < 0 || y >= dh) continue;
        for (x = x0; x < x0 + w; x++) {
            uint32_t d, dr, dg, db, r, g, b;
            if (x < 0 || x >= dw) continue;
            d = dst[y * dw + x];
            dr = (d >> 16) & 255u; dg = (d >> 8) & 255u; db = d & 255u;
            r = (sr * sa + dr * (255u - sa)) / 255u;
            g = (sg * sa + dg * (255u - sa)) / 255u;
            b = (sb * sa + db * (255u - sa)) / 255u;
            dst[y * dw + x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}

static void launch_cmd(const char *cmd)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char buf[MAX_PATH * 2];
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    snprintf(buf, sizeof(buf), "%s", cmd);
    if (CreateProcessA(NULL, buf, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}

static void open_user_folder(const char *sub)
{
    char prof[MAX_PATH], cmd[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableA("USERPROFILE", prof, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    snprintf(cmd, sizeof(cmd), "explorer.exe \"%s\\%s\"", prof, sub);
    launch_cmd(cmd);
}

void start_menu_init(LhStartMenu *sm)
{
    DWORD sz = sizeof(sm->username);
    memset(sm, 0, sizeof(*sm));
    sm->hover_item = -1;
    if (!GetUserNameA(sm->username, &sz) || !sm->username[0]) {
        strcpy(sm->username, "User");
    }
    sm->buf = (uint32_t *)malloc((size_t)LH_STARTMENU_W * (size_t)LH_STARTMENU_H * 4);
    sm->dirty = 1;
}

void start_menu_shutdown(LhStartMenu *sm)
{
    free(sm->buf);
    sm->buf = NULL;
}

void start_menu_toggle(LhStartMenu *sm)
{
    sm->open = !sm->open;
    sm->hover_item = -1;
    sm->dirty = 1;
}

void start_menu_close(LhStartMenu *sm)
{
    if (sm->open) {
        sm->open = 0;
        sm->hover_item = -1;
        sm->dirty = 1;
    }
}

static int hit_item(int lx, int ly)
{
    if (lx < 0 || ly < 0 || lx >= LH_STARTMENU_W || ly >= LH_STARTMENU_H) return -1;
    /* Left column: 5 programs starting at y=78, pitch=40 */
    if (lx >= 8 && lx < 184 && ly >= 78 && ly < 78 + 5 * 40) {
        return (ly - 78) / 40;
    }
    /* Right column: 5 places starting at y=78, pitch=38 */
    if (lx >= 196 && lx < 372 && ly >= 78 && ly < 78 + 5 * 38) {
        return 5 + (ly - 78) / 38;
    }
    /* Bottom Logoff / Exit bar (y = 400..440) */
    if (ly >= 402 && ly < 438 && lx >= 220 && lx < 370) {
        return 10;
    }
    return -1;
}

void start_menu_render(LhStartMenu *sm)
{
    int i, w = LH_STARTMENU_W, h = LH_STARTMENU_H;
    if (!sm->buf || !sm->dirty) return;
    sm->dirty = 0;
    memset(sm->buf, 0, (size_t)w * (size_t)h * 4);

    /* 1. Top USERPANE (380x64, res 185) */
    plex_blit_9slice(sm->buf, w, h, PLEX_ASSET_START_USERPANE, 0, 0, 0, 380, 64);
    text_gdi_draw_a(sm->buf, w, h, 20, 18, 340, 30, sm->username,
                    PLEX_FONT_USERPANE, 0xFFFFFFu, 0, 2, 2, 0x4D7DB7u);

    /* 2. Left PROGLIST (190x306, res 183) + MOREPROGRAMS (190x30, res 178) */
    plex_blit_9slice(sm->buf, w, h, PLEX_ASSET_START_PROGLIST, 0, 0, 64, 190, 306);
    plex_blit_9slice(sm->buf, w, h, PLEX_ASSET_START_MOREPROG, 0, 0, 370, 190, 30);
    text_gdi_draw_a(sm->buf, w, h, 14, 377, 160, 18, "Longhorn 4011 Plex",
                    PLEX_FONT_BOLD11, 0xFFFFFFu, 0, 1, 1, 0x102850u);

    /* 3. Right PLACESLIST (190x336, res 181) */
    plex_blit_9slice(sm->buf, w, h, PLEX_ASSET_START_PLACESLIST, 0, 190, 64, 190, 336);

    /* 4. Bottom LOGOFF (380x40, res 175) */
    plex_blit_9slice(sm->buf, w, h, PLEX_ASSET_START_LOGOFF, 0, 0, 400, 380, 40);

    /* 5. Left program items */
    for (i = 0; i < 5; i++) {
        int iy = 78 + i * 40;
        int hot = (sm->hover_item == i);
        if (hot) {
            fill_rect_alpha(sm->buf, w, h, 8, iy, 174, 34, 0xE03070D0u); /* NORMALBLUE HOTTRACKING */
        }
        text_gdi_draw_a(sm->buf, w, h, 18, iy + 9, 156, 18, g_prog_names[i],
                        PLEX_FONT_BOLD11, 0xFFFFFFu, 0, 1, 1, 0x102850u);
        if (i < 4) {
            plex_blit_9slice(sm->buf, w, h, PLEX_ASSET_START_PROGSEP, 0, 14, iy + 36, 160, 1);
        }
    }

    /* 6. Right places & compositor actions */
    for (i = 0; i < 5; i++) {
        int iy = 78 + i * 38;
        int hot = (sm->hover_item == 5 + i);
        if (hot) {
            fill_rect_alpha(sm->buf, w, h, 198, iy, 172, 32, 0xE05096F8u); /* PLACESLIST HOTTRACKING */
        }
        text_gdi_draw_a(sm->buf, w, h, 208, iy + 8, 154, 18, g_place_names[i],
                        (i < 2) ? PLEX_FONT_BOLD11 : PLEX_FONT_TASKBAR,
                        0xFFFFFFu, 0, 1, 1, 0x102850u);
        if (i == 1) {
            plex_blit_9slice(sm->buf, w, h, PLEX_ASSET_START_PLACESSEP, 0, 204, iy + 34, 158, 1);
        }
    }

    /* 7. Bottom Exit Compositor button */
    {
        int hot = (sm->hover_item == 10);
        if (hot) {
            fill_rect_alpha(sm->buf, w, h, 224, 407, 144, 26, 0xC03070D0u);
        }
        text_gdi_draw_a(sm->buf, w, h, 224, 412, 144, 18, "Exit Compositor",
                        PLEX_FONT_BOLD11, 0xFFFFFFu, 1, 1, 1, 0x183060u);
    }

    sm->gen++;
}

void start_menu_mouse_move(LhStartMenu *sm, int lx, int ly)
{
    int h = hit_item(lx, ly);
    if (h != sm->hover_item) {
        sm->hover_item = h;
        sm->dirty = 1;
    }
}

int start_menu_mouse_click(LhStartMenu *sm, int lx, int ly)
{
    int h = hit_item(lx, ly);
    if (h < 0) return SM_ACT_NONE;
    start_menu_close(sm);
    if (h >= 0 && h < 5) {
        launch_cmd(g_prog_cmds[h]);
        return SM_ACT_LAUNCHED;
    }
    if (h == 5) { open_user_folder("Desktop");   return SM_ACT_LAUNCHED; }
    if (h == 6) { open_user_folder("Downloads"); return SM_ACT_LAUNCHED; }
    if (h == 7) return SM_ACT_RESCAN;
    if (h == 8) return SM_ACT_TOGGLE_SIDEBAR;
    if (h == 9) return SM_ACT_TOGGLE_ANIM;
    if (h == 10) return SM_ACT_EXIT;
    return SM_ACT_NONE;
}
