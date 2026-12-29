/* lh_settings.h - Persistent INI configuration & interactive Plex Settings Panel. */
#ifndef LH_SETTINGS_H
#define LH_SETTINGS_H

#include <windows.h>
#include <stdint.h>

#define LH_WP_COUNT       8
#define LH_USERPIC_COUNT 10

enum LhFramePacing {
    LH_PACE_VSYNC    = 0,  /* Default: D3D9 VSync (240 Hz lock on AOC 27G11E) */
    LH_PACE_UNCAPPED = 1,  /* Immediate present (max FPS) */
    LH_PACE_60FPS    = 2,  /* 60 FPS cap */
    LH_PACE_COUNT    = 3
};

enum LhIconSizeMode {
    LH_ICON_SMALL  = 0,  /* 32 px */
    LH_ICON_MEDIUM = 1,  /* 48 px (authentic 4011 default) */
    LH_ICON_LARGE  = 2,  /* 64 px */
    LH_ICON_COUNT  = 3
};

typedef struct LhConfig {
    int wallpaper_idx;      /* 0..LH_WP_COUNT-1 */
    int userpic_idx;        /* 0..LH_USERPIC_COUNT-1 */
    int cursor_scheme;      /* 0..2 */
    int sounds_enabled;     /* 1 = on */
    int icon_size_mode;     /* 0=32, 1=48, 2=64 */
    int show_desktop_icons; /* 1 = on */
    int sidebar_visible;    /* 1 = on */
    int tile_clock;         /* Verified ClockTile */
    int tile_digclock;      /* Verified DigClockTile */
    int tile_search;        /* Verified SearchTile */
    int tile_slideshow;     /* Verified CustomizeSlideShowElement */
    int tile_sysmon;        /* Out-of-proc lh_sidebardata.exe telemetry */
    int tile_files;         /* Out-of-proc Desktop files */
    int frame_pacing;       /* 0=VSync(default), 1=Uncapped, 2=60FPS */
    int hide_win_taskbar;   /* 1 = hide Win11 Shell_TrayWnd in fullscreen (reversible) */
    int anim_enabled;       /* Custom 240Hz QPC ease/tilt (NOT original DCE.DLL) */
    int glass_shadow;       /* Custom Phase 5 D3D9 drop shadow & tint (NOT original DCE.DLL) */
    int show_hud;           /* 1 = show top-left HUD */
    int default_alpha;      /* 120..255 */
} LhConfig;

#define LH_SETWIN_W 480
#define LH_SETWIN_H 490

typedef struct LhSettingsPanel {
    int       open;
    int       x, y;
    int       hover_row;
    int       close_hover;
    uint32_t *buf;
    uint32_t  gen;
    int       dirty;
} LhSettingsPanel;

void lh_config_defaults(LhConfig *cfg);
void lh_config_load(LhConfig *cfg, const char *base_dir);
void lh_config_save(const LhConfig *cfg, const char *base_dir);

const char *lh_wallpaper_name(int idx);
const char *lh_wallpaper_file(int idx);
const char *lh_userpic_name(int idx);
const char *lh_userpic_file(int idx);
const char *lh_pacing_name(int mode);
int         lh_icon_size_px(int mode);

void settings_panel_init(LhSettingsPanel *sp);
void settings_panel_shutdown(LhSettingsPanel *sp);
void settings_panel_open(LhSettingsPanel *sp, int screen_w, int screen_h);
void settings_panel_close(LhSettingsPanel *sp);
void settings_panel_render(LhSettingsPanel *sp, const LhConfig *cfg);
void settings_panel_mouse_move(LhSettingsPanel *sp, int mx, int my);
/* Returns bitmask of changed areas: 1=wallpaper, 2=userpic, 4=cursor, 8=sound, 16=pacing, 32=layout/other, 64=closed */
int  settings_panel_mouse_click(LhSettingsPanel *sp, LhConfig *cfg, int mx, int my);

#endif
