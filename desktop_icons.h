/* desktop_icons.h - Real Desktop Icons (System + User/Public Desktop) & Authentic Plex Context Menu. */
#ifndef LH_DESKTOP_ICONS_H
#define LH_DESKTOP_ICONS_H

#include <windows.h>
#include <stdint.h>

#define LH_MAX_DESKTOP_ICONS 64
#define LH_CTX_MAX_ITEMS      8

enum DesktopIconKind {
    DICON_COMPUTER = 0,
    DICON_DOCUMENTS,
    DICON_RECYCLE,
    DICON_CONTROLPANEL,
    DICON_FILE
};

enum DesktopCtxAction {
    DCTX_NONE         = 0,
    DCTX_REFRESH      = 1,
    DCTX_NEW_FOLDER   = 2,
    DCTX_POWERSHELL   = 3,
    DCTX_WINFS_SEARCH = 4,
    DCTX_TOGGLE_SB    = 5,
    DCTX_SETTINGS     = 6,
    DCTX_OPEN_ITEM    = 7,
    DCTX_OPEN_PARENT  = 8,
    DCTX_EMPTY_RECYCLE = 9
};

typedef struct DesktopIcon {
    int       kind;
    wchar_t   label[64];
    wchar_t   path[MAX_PATH];
    int       x, y;            /* top-left of cell */
    int       is_dir;
    int       has_custom_icon;
    uint32_t  icon32[32 * 32]; /* Real SHGetFileInfoW icon if extracted */
    int       shell_icon_id;   /* Fallback authentic 4011 shell icon */
} DesktopIcon;

typedef struct LhContextMenu {
    int         open;
    int         x, y, w, h;
    int         count;
    int         hover;
    int         target_icon;   /* -1 = desktop, >=0 = icon index */
    const char *labels[LH_CTX_MAX_ITEMS];
    int         actions[LH_CTX_MAX_ITEMS];
    int         is_sep[LH_CTX_MAX_ITEMS];
    uint32_t   *buf;
    int         buf_w, buf_h;
    uint32_t    gen;
    int         dirty;
} LhContextMenu;

typedef struct LhDesktop {
    DesktopIcon   icons[LH_MAX_DESKTOP_ICONS];
    int           count;
    int           selected;
    int           dragging;
    int           drag_idx;
    int           drag_dx, drag_dy;
    int           icon_px;        /* 32, 48, or 64 */
    int           visible;
    int           recycle_full;
    DWORD         last_click_ms;
    int           last_click_idx;
    LhContextMenu ctx;
    uint32_t     *buf;
    int           buf_w, buf_h;
    uint32_t      gen;
    int           dirty;
} LhDesktop;

void desktop_init(LhDesktop *d, int screen_w, int screen_h, int icon_px);
void desktop_shutdown(LhDesktop *d);
void desktop_refresh(LhDesktop *d, int screen_w, int screen_h);
void desktop_set_icon_size(LhDesktop *d, int icon_px, int screen_w, int screen_h);
void desktop_render(LhDesktop *d, int screen_w, int screen_h);
void desktop_ctx_render(LhDesktop *d);

/* Returns 1 if desktop consumed the mouse event. */
int  desktop_mouse_down(LhDesktop *d, int x, int y, DWORD now_ms);
int  desktop_mouse_move(LhDesktop *d, int x, int y);
int  desktop_mouse_up(LhDesktop *d, int x, int y);
/* Right-click opens authentic Plex Context Menu. */
void desktop_mouse_rdown(LhDesktop *d, int x, int y, int screen_w, int screen_h);
/* Click inside open Context Menu: returns DesktopCtxAction (or DCTX_NONE). */
int  desktop_ctx_click(LhDesktop *d, int x, int y);
void desktop_ctx_close(LhDesktop *d);

#endif
