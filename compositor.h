/* compositor.h - Phase 3 Authentic Longhorn 4011 Plex Desktop Compositor.
 * Real Win32 capture + Input forwarding + 4-edge resize + Auto-clamp + RSF1 Sidebar +
 * Plex Start Menu + Real HICONs + 240 Hz DCE/UXDESK animations + Build 4011 Cursors/Sounds. */
#ifndef LH_COMPOSITOR_H
#define LH_COMPOSITOR_H

#include <windows.h>
#include <stdint.h>
#include "protocol.h"
#include "sidebar.h"
#include "start_menu.h"
#include "lh_media.h"

#define LH_MAX_SPRITES    64
#define LH_MAX_LAYERS     (LH_MAX_SPRITES + 4)
#define LH_WINCAP_ID_BASE 0x50000000u

enum SpriteKind {
    SPRITE_NONE   = 0,
    SPRITE_WINCAP = 1,   /* live captured real Win32 window */
    SPRITE_REMOTE = 2    /* out-of-process Named Pipe IPC client */
};

enum HoverPart {
    HOVER_NONE    = 0,
    HOVER_MIN     = 1,
    HOVER_MAX     = 2,
    HOVER_CLOSE   = 3,
    HOVER_START   = 4,
    HOVER_TASKBTN = 5
};

enum AnimMode {
    ANIM_NONE     = 0,
    ANIM_OPEN     = 1,   /* 180 ms ease-out alpha 0->target, scale 0.94->1.0 */
    ANIM_MINIMIZE = 2,   /* 140 ms ease-in  alpha target->0, scale 1.0->0.90 */
    ANIM_CLOSE    = 3    /* 140 ms ease-in  alpha target->0, scale 1.0->0.92 */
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
    HWND      cap_hwnd;        /* SPRITE_WINCAP: real Win32 HWND */
    DWORD     last_cap_ms;
    int       left, top;       /* frame origin on compositor desktop */
    int       cw, ch;          /* source client surface size */
    int       dw, dh;          /* displayed client size (0 = use cw,ch) */
    int       z;
    int       visible;
    int       minimized;
    int       closed_by_user;
    uint32_t  alpha;           /* 0..255 */
    wchar_t   title[128];
    int       has_icon;
    uint32_t  icon[16 * 16];   /* Real 16x16 BGRA32 HICON from target window */
    uint32_t *pixels;          /* client content, BGRA32, cw*ch, top-down */
    HANDLE    section;         /* SPRITE_REMOTE mapping handle */
    uint32_t *image;           /* composed Plex chrome + content, BGRA32 */
    int       iw, ih;
    uint32_t  gen;
    int       dirty;
    int       maximized;
    int       sv_left, sv_top, sv_dw, sv_dh;
    /* Phase 3: DCE/UXDESK 240 Hz delta-time animation state */
    int       anim_mode;
    float     anim_t;          /* 0.0 .. 1.0 */
    float     tilt_x;          /* subtle 3D perspective skew (-6..+6 px) */
    float     drag_vx;
} Sprite;

typedef struct LhLayer {
    const uint32_t *px;        /* BGRA32 straight alpha */
    int       w, h;
    int       x, y;
    uint32_t  alpha;           /* 0..255 global opacity */
    uint32_t  key;             /* texture cache key */
    uint32_t  gen;             /* content generation */
    float     scale;           /* 1.0 = normal */
    float     tilt_x;          /* 0.0 = flat, +/-6.0 = DCE drag tilt */
} LhLayer;

typedef struct Compositor {
    CRITICAL_SECTION lock;
    Sprite   sprites[LH_MAX_SPRITES];
    uint32_t focus_id;
    HWND     self_hwnd;
    int      screen_w, screen_h;
    int      next_z;
    uint32_t wincap_seq;
    int      cap_cursor;
    /* wallpaper layer */
    uint32_t *wallpaper;
    uint32_t  wallpaper_gen;
    /* overlay layer (Plex taskbar + Start + live clock + HUD) */
    uint32_t *overlay;
    uint32_t  overlay_gen;
    int       overlay_dirty;
    DWORD     last_overlay_ms;
    /* Phase 3: Authentic Sidebar & Start Menu */
    LhSidebar   sidebar;
    LhStartMenu start_menu;
    /* HUD & status */
    const char *backend_name;
    int       fps;
    int       vsync;
    int       fullscreen;
    int       show_hud;
    int       anim_enabled;
    int       muted;
    int       want_exit;
    /* input state (main thread) */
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

/* Remote IPC sprites */
int  comp_remote_create(Compositor *c, const LhMsg *m);
int  comp_remote_destroy(Compositor *c, uint32_t id);
int  comp_remote_update(Compositor *c, const LhMsg *m);
int  comp_remote_zorder(Compositor *c, const LhMsg *m);
int  comp_remote_show(Compositor *c, const LhMsg *m);
int  comp_remote_alpha(Compositor *c, const LhMsg *m);
void comp_remote_drop_owner(Compositor *c, const uint32_t *ids, int n);

/* Input & forwarding (main thread) */
void comp_mouse_down(Compositor *c, int x, int y);
void comp_mouse_move(Compositor *c, int x, int y);
void comp_mouse_up(Compositor *c, int x, int y);
void comp_mouse_rdown(Compositor *c, int x, int y);
void comp_mouse_rup(Compositor *c, int x, int y);
void comp_mouse_wheel(Compositor *c, int x, int y, WPARAM wp);
void comp_forward_key(Compositor *c, UINT msg, WPARAM wp, LPARAM lp);
int  comp_get_cursor(const Compositor *c);

void comp_cycle_focus(Compositor *c);
void comp_adjust_alpha(Compositor *c, int delta);
void comp_toggle_hud(Compositor *c);
void comp_toggle_sidebar(Compositor *c);
void comp_toggle_anim(Compositor *c);
void comp_toggle_start_menu(Compositor *c);
int  comp_sprite_count(Compositor *c);

int  comp_build_layers(Compositor *c, LhLayer *out, int max_out);
void comp_raster_layers(uint32_t *dst, int dw, int dh, const LhLayer *layers, int n, uint32_t bg);

#endif
