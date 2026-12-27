/* logoff_dialog.c - Authentic Longhorn 4011 msgina.dll Turn Off / Log Off dialog. */
#include "logoff_dialog.h"
#include "plex_chrome.h"
#include "text_gdi.h"
#include "lh_media.h"
#include <stdlib.h>
#include <string.h>

/* Button positions inside 313x198 msgina.dll BITMAP 20142 */
#define BTN_EXIT_X   62
#define BTN_LOCK_X   219
#define BTN_ROW_Y    78
#define BTN_SZ       32
#define CANCEL_X     234
#define CANCEL_Y     166
#define CANCEL_W     66
#define CANCEL_H     22

void logoff_dialog_init(LhLogoffDialog *ld)
{
    memset(ld, 0, sizeof(*ld));
    ld->hover_btn = -1;
    ld->buf = (uint32_t *)malloc((size_t)LH_LOGOFF_W * LH_LOGOFF_H * 4);
    ld->dirty = 1;
}

void logoff_dialog_shutdown(LhLogoffDialog *ld)
{
    free(ld->buf);
    ld->buf = NULL;
}

void logoff_dialog_open(LhLogoffDialog *ld, int screen_w, int screen_h)
{
    ld->open = 1;
    ld->x = (screen_w - LH_LOGOFF_W) / 2;
    ld->y = (screen_h - LH_LOGOFF_H) / 2;
    ld->hover_btn = -1;
    ld->dirty = 1;
    lh_media_play_sound(LH_SND_MENU);
}

void logoff_dialog_close(LhLogoffDialog *ld)
{
    ld->open = 0;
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

void logoff_dialog_render(LhLogoffDialog *ld)
{
    int exit_state, lock_state;
    if (!ld->buf || !ld->dirty) return;

    /* Exact msgina.dll BITMAP 20142 (313x198) */
    plex_blit_9slice(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, PLEX_ASSET_MSGINA_BG, 0,
                     0, 0, LH_LOGOFF_W, LH_LOGOFF_H);

    /* Subtle dark outer border */
    fill_r(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, 0, 0, LH_LOGOFF_W, 1, 0xFF0A1D4Eu);
    fill_r(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, 0, LH_LOGOFF_H - 1, LH_LOGOFF_W, 1, 0xFF0A1D4Eu);
    fill_r(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, 0, 0, 1, LH_LOGOFF_H, 0xFF0A1D4Eu);
    fill_r(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, LH_LOGOFF_W - 1, 0, 1, LH_LOGOFF_H, 0xFF0A1D4Eu);

    /* Header text */
    text_gdi_draw_a(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, 16, 12, 280, 24,
                    "Turn off Longhorn Shell", PLEX_FONT_CAPTION, 0xFFFFFFu, 0, 1, 1, 0x0A1D4Eu);

    /* msgina.dll BITMAP 20150 states: 0=Red normal, 2=Red hot; 3=Amber normal, 5=Amber hot */
    exit_state = (ld->hover_btn == 0) ? 2 : 0;
    lock_state = (ld->hover_btn == 1) ? 5 : 3;

    plex_blit_centered(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, PLEX_ASSET_MSGINA_BTNS, exit_state,
                       BTN_EXIT_X, BTN_ROW_Y, BTN_SZ, BTN_SZ);
    text_gdi_draw_a(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, BTN_EXIT_X - 34, BTN_ROW_Y + 38, 100, 18,
                    "Exit Shell", PLEX_FONT_BOLD11, 0xFFFFFFu, 1, 1, 1, 0x10285Au);

    plex_blit_centered(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, PLEX_ASSET_MSGINA_BTNS, lock_state,
                       BTN_LOCK_X, BTN_ROW_Y, BTN_SZ, BTN_SZ);
    text_gdi_draw_a(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, BTN_LOCK_X - 34, BTN_ROW_Y + 38, 100, 18,
                    "Lock PC", PLEX_FONT_BOLD11, 0xFFFFFFu, 1, 1, 1, 0x10285Au);

    /* Cancel button */
    fill_r(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, CANCEL_X, CANCEL_Y, CANCEL_W, CANCEL_H,
           (ld->hover_btn == 2) ? 0xFFEAF3FFu : 0xFFD8E6F5u);
    text_gdi_draw_a(ld->buf, LH_LOGOFF_W, LH_LOGOFF_H, CANCEL_X, CANCEL_Y + 4, CANCEL_W, 16,
                    "Cancel", PLEX_FONT_TASKBAR, 0x0A1D4Eu, 1, 0, 0, 0);

    ld->gen++;
    ld->dirty = 0;
}

static int hit_btn(int lx, int ly)
{
    if (lx >= BTN_EXIT_X - 16 && lx < BTN_EXIT_X + BTN_SZ + 16 &&
        ly >= BTN_ROW_Y - 4 && ly < BTN_ROW_Y + BTN_SZ + 24)
        return 0;
    if (lx >= BTN_LOCK_X - 16 && lx < BTN_LOCK_X + BTN_SZ + 16 &&
        ly >= BTN_ROW_Y - 4 && ly < BTN_ROW_Y + BTN_SZ + 24)
        return 1;
    if (lx >= CANCEL_X && lx < CANCEL_X + CANCEL_W &&
        ly >= CANCEL_Y && ly < CANCEL_Y + CANCEL_H)
        return 2;
    return -1;
}

void logoff_dialog_mouse_move(LhLogoffDialog *ld, int mx, int my)
{
    int h;
    if (!ld->open) return;
    h = hit_btn(mx - ld->x, my - ld->y);
    if (h != ld->hover_btn) {
        ld->hover_btn = h;
        ld->dirty = 1;
    }
}

int logoff_dialog_mouse_click(LhLogoffDialog *ld, int mx, int my)
{
    int lx, ly, h;
    if (!ld->open) return LOGOFF_ACT_NONE;
    lx = mx - ld->x;
    ly = my - ld->y;
    if (lx < 0 || lx >= LH_LOGOFF_W || ly < 0 || ly >= LH_LOGOFF_H) {
        ld->open = 0;
        return LOGOFF_ACT_CANCEL;
    }
    h = hit_btn(lx, ly);
    if (h == 0) { ld->open = 0; return LOGOFF_ACT_EXIT; }
    if (h == 1) { ld->open = 0; return LOGOFF_ACT_LOCK; }
    if (h == 2) { ld->open = 0; return LOGOFF_ACT_CANCEL; }
    return LOGOFF_ACT_NONE;
}
