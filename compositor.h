/* compositor.h - Phase 4 & 5 Full Authentic Longhorn 4011 Plex Desktop Shell & Compositor. */
#ifndef LH_COMPOSITOR_H
#define LH_COMPOSITOR_H

#include <windows.h>
#include <stdint.h>
#include "protocol.h"
#include "lh_settings.h"
#include "sidebar.h"
#include "start_menu.h"
#include "lh_media.h"
#include "desktop_icons.h"
#include "tray_info.h"
#include "logoff_dialog.h"
#include "winfs_search.h"

#define LH_MAX_SPRITES    64
#define LH_MAX_LAYERS     (LH_MAX_SPRITES + 16)
#define LH_WINCAP_ID_BASE 0x50000000u

enum SpriteKind {
    SPRITE_NONE   = 0,
    SPRITE_WINCAP = 1,
    SPRITE_REMOTE = 2
};

enum HoverPart {
    HOVER_NONE    = 0,
    HOVER_MIN     = 1,
    HOVER_MAX     = 2,
    HOVER_CLOSE   = 3,
    HOVER_START   = 4,
    HOVER_TASKBTN = 5,
    HOVER_TRAY    = 6
};

enum AnimMode {
    ANIM_NONE     = 0,
    ANIM_OPEN     = 1,
    ANIM_MINIMIZE = 2,
    ANIM_CLOSE    = 3
};

enum ResizeEdge {
    RESIZE_NONE = 0,
    RESIZE_L    = 1,
    RESIZE_R    = 2,
    RESIZE_T    = 4,
    RESIZE_B    = 8
};

typedef struct Sprite {
    int       used;
    int       kind;
    uint32_t  id;
    HWND      cap_hwnd;
    DWORD     last_cap_ms;
    int       left, top;
    int       cw, ch;
    int       dw, dh;
    int       z;
    int       visible;
    int       minimized;
    int       closed_by_user;
    uint32_t  alpha;
    wchar_t   title[128];
    int       has_icon;
    uint32_t  icon[16 * 16];
    uint32_t *pixels;
    HANDLE    section;
    uint32_t *image;
    int       iw, ih;
    uint32_t  gen;
    int       dirty;
    int       maximized;
    int       sv_left, sv_top, sv_dw, sv_dh;
    int       anim_mode;
    float     anim_t;
    float     tilt_x;
    float     drag_vx;
} Sprite;

typedef struct LhLayer {
    const uint32_t *px;
    int       w, h;
    int       x, y;
    uint32_t  alpha;
    uint32_t  key;
    uint32_t  gen;
    float     scale;
    float     tilt_x;
} LhLayer;

typedef struct Compositor {
    CRITICAL_SECTION lock;
    LhConfig cfg;
    Sprite   sprites[LH_MAX_SPRITES];
    uint32_t focus_id;
    HWND     self_hwnd;
    int      screen_w, screen_h;
    int      next_z;
    uint32_t wincap_seq;
    int      cap_cursor;
    DWORD    last_autoscan_ms;
    /* wallpaper layer */
    uint32_t *wallpaper;
    uint32_t  wallpaper_gen;
    /* overlay layer (Plex taskbar + Start + real tray + clock + tooltip + HUD) */
    uint32_t *overlay;
    uint32_t  overlay_gen;
    int       overlay_dirty;
    DWORD     last_overlay_ms;
    /* Phase 3/4/5 Shell Subsystems */
    LhDesktop       desktop;
    LhSidebar       sidebar;
    LhStartMenu     start_menu;
    LhTrayInfo      tray;
    LhLogoffDialog  logoff;
    LhSettingsPanel settings;
    LhWinFsSearch   winfs;
    /* HUD & status */
    const char *backend_name;
    int       fps;
    int       vsync;
    int       fullscreen;
    int       show_hud;
    int       anim_enabled;
    int       muted;
    int       want_exit;
    int       want_lock;
    int       want_pacing_sync;
    int       want_taskbar_sync;
    /* input state */
    int       dragging;
    uint32_t  drag_id;
    int       drag_dx, drag_dy;
    int       last_drag_x;
    int       resizing;
    int       resize_edge;
    uint32_t  resize_id;
    int       r_orig_mx, r_orig_my;
    int       r_orig_l, r_orig_t, r_orig_dw, r_orig_dh;
    int       hover_part;
    uint32_t  hover_id;
    int       press_part;
    uint32_t  press_id;
    int       cur_cursor;
} Compositor;

void comp_init(Compositor *c, HWND self_hwnd, int w, int h);
void comp_shutdown(Compositor *c);
void comp_resize(Compositor *c, int w, int h);

int  comp_rescan_windows(Compositor *c);
void comp_capture_tick(Compositor *c, DWORD now_ms);
void comp_tick_anim(Compositor *c, float dt);
void comp_on_copydata(Compositor *c, const LhSidebarTelemetry *tel);

int  comp_remote_create(Compositor *c, const LhMsg *m);
int  comp_remote_destroy(Compositor *c, uint32_t id);
int  comp_remote_update(Compositor *c, const LhMsg *m);
int  comp_remote_zorder(Compositor *c, const LhMsg *m);
int  comp_remote_show(Compositor *c, const LhMsg *m);
int  comp_remote_alpha(Compositor *c, const LhMsg *m);
void comp_remote_drop_owner(Compositor *c, const uint32_t *ids, int n);

void comp_mouse_down(Compositor *c, int x, int y);
void comp_mouse_move(Compositor *c, int x, int y);
void comp_mouse_up(Compositor *c, int x, int y);
void comp_mouse_rdown(Compositor *c, int x, int y);
void comp_mouse_rup(Compositor *c, int x, int y);
void comp_mouse_wheel(Compositor *c, int x, int y, WPARAM wp);
void comp_forward_key(Compositor *c, UINT msg, WPARAM wp, LPARAM lp);
int  comp_on_char(Compositor *c, WPARAM ch);
int  comp_get_cursor(const Compositor *c);

void comp_cycle_focus(Compositor *c);
void comp_adjust_alpha(Compositor *c, int delta);
void comp_toggle_hud(Compositor *c);
void comp_toggle_sidebar(Compositor *c);
void comp_toggle_anim(Compositor *c);
void comp_toggle_start_menu(Compositor *c);
void comp_open_settings(Compositor *c);
void comp_open_winfs(Compositor *c);
void comp_open_logoff(Compositor *c);
int  comp_close_top_modal(Compositor *c);
int  comp_sprite_count(Compositor *c);

int  comp_build_layers(Compositor *c, LhLayer *out, int max_out);
void comp_raster_layers(uint32_t *dst, int dw, int dh, const LhLayer *layers, int n, uint32_t bg);

#endif
