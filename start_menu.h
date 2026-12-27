/* start_menu.h - Authentic Longhorn 4011 Plex Start Menu (StartPanel bitmaps from plex.msstyles). */
#ifndef LH_START_MENU_H
#define LH_START_MENU_H

#include <windows.h>
#include <stdint.h>

#define LH_STARTMENU_W 380  /* Exact NORMALBLUE StartPanel DEFAULTPANESIZE width */
#define LH_STARTMENU_H 440  /* Exact NORMALBLUE StartPanel DEFAULTPANESIZE height */

enum StartMenuAction {
    SM_ACT_NONE            = 0,
    SM_ACT_RESCAN          = 1,
    SM_ACT_TOGGLE_SIDEBAR  = 2,
    SM_ACT_TOGGLE_ANIM     = 3,
    SM_ACT_EXIT            = 4,
    SM_ACT_LAUNCHED        = 5
};

typedef struct LhStartMenu {
    int       open;
    int       hover_item;  /* -1 none, 0..4 left progs, 5..9 right places, 10 exit */
    char      username[64];
    uint32_t *buf;         /* LH_STARTMENU_W * LH_STARTMENU_H BGRA32 */
    uint32_t  gen;
    int       dirty;
} LhStartMenu;

void start_menu_init(LhStartMenu *sm);
void start_menu_shutdown(LhStartMenu *sm);
void start_menu_toggle(LhStartMenu *sm);
void start_menu_close(LhStartMenu *sm);
void start_menu_render(LhStartMenu *sm);

/* Coordinates relative to menu top-left (lx, ly). */
void start_menu_mouse_move(LhStartMenu *sm, int lx, int ly);
int  start_menu_mouse_click(LhStartMenu *sm, int lx, int ly);

#endif
