/* start_menu.h - Phase 4 Full Authentic Longhorn 4011 Plex Start Menu.
 * Uses StartPanel bitmaps (175-186), real Start Menu\Programs scan, Run/Search box,
 * authentic 48x48 User Account Picture, and authentic SHELL32 icons. */
#ifndef LH_START_MENU_H
#define LH_START_MENU_H

#include <windows.h>
#include <stdint.h>

#define LH_STARTMENU_W   380  /* Exact NORMALBLUE StartPanel DEFAULTPANESIZE width */
#define LH_STARTMENU_H   468
#define LH_SM_MAX_PROGS  48

enum StartMenuAction {
    SM_ACT_NONE            = 0,
    SM_ACT_RESCAN          = 1,
    SM_ACT_TOGGLE_SIDEBAR  = 2,
    SM_ACT_SETTINGS        = 3,
    SM_ACT_LOGOFF_DIALOG   = 4,
    SM_ACT_WINFS_SEARCH    = 5,
    SM_ACT_LAUNCHED        = 6
};

typedef struct StartProgEntry {
    wchar_t name[64];
    wchar_t path[MAX_PATH];
} StartProgEntry;

typedef struct LhStartMenu {
    int            open;
    int            show_all_progs;
    int            hover_item;     /* -1 none, 0..7 left, 10..15 right, 20 allprogs, 21 logoff */
    char           username[64];
    char           run_buf[64];
    int            run_len;
    StartProgEntry progs[LH_SM_MAX_PROGS];
    int            prog_count;
    int            prog_page;
    uint32_t      *buf;
    uint32_t       gen;
    int            dirty;
} LhStartMenu;

void start_menu_init(LhStartMenu *sm);
void start_menu_shutdown(LhStartMenu *sm);
void start_menu_toggle(LhStartMenu *sm);
void start_menu_close(LhStartMenu *sm);
void start_menu_render(LhStartMenu *sm);

void start_menu_mouse_move(LhStartMenu *sm, int lx, int ly);
int  start_menu_mouse_click(LhStartMenu *sm, int lx, int ly);
int  start_menu_on_char(LhStartMenu *sm, WPARAM ch);

#endif
