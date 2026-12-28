/* logoff_dialog.h - Authentic Longhorn 4011 msgina.dll (WIM 0x49A) Turn Off / Log Off Dialog. */
#ifndef LH_LOGOFF_DIALOG_H
#define LH_LOGOFF_DIALOG_H

#include <windows.h>
#include <stdint.h>

#define LH_LOGOFF_W 313  /* Exact msgina.dll BITMAP 20142 width */
#define LH_LOGOFF_H 198  /* Exact msgina.dll BITMAP 20142 height */

enum LogoffAction {
    LOGOFF_ACT_NONE   = 0,
    LOGOFF_ACT_CANCEL = 1,
    LOGOFF_ACT_EXIT   = 2,  /* Safely restore Win11 taskbar and exit lh_compositor */
    LOGOFF_ACT_LOCK   = 3   /* LockWorkStation() */
};

typedef struct LhLogoffDialog {
    int       open;
    int       x, y;
    int       hover_btn;  /* -1 none, 0=Exit Shell, 1=Lock PC, 2=Cancel */
    uint32_t *buf;
    uint32_t  gen;
    int       dirty;
} LhLogoffDialog;

void logoff_dialog_init(LhLogoffDialog *ld);
void logoff_dialog_shutdown(LhLogoffDialog *ld);
void logoff_dialog_open(LhLogoffDialog *ld, int screen_w, int screen_h);
void logoff_dialog_close(LhLogoffDialog *ld);
void logoff_dialog_render(LhLogoffDialog *ld);
void logoff_dialog_mouse_move(LhLogoffDialog *ld, int mx, int my);
int  logoff_dialog_mouse_click(LhLogoffDialog *ld, int mx, int my);

#endif
