/* lh_settings.c - Persistent INI settings & Plex Display Properties / Settings Panel. */
#include "lh_settings.h"
#include "plex_chrome.h"
#include "text_gdi.h"
#include "lh_media.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_wp_names[LH_WP_COUNT] = {
    "Longhorn M4 Bliss (Default)",
    "Ascent (4011)",
    "Autumn (4011)",
    "Azul (4011)",
    "Crystal (4011)",
    "Red Moon Desert (4011)",
    "Ripple (4011)",
    "Vortec Space (4011)"
};

static const char *g_wp_files[LH_WP_COUNT] = {
    "assets/wallpaper.bmp",
    "assets/wallpapers/Ascent.bmp",
    "assets/wallpapers/Autumn.bmp",
    "assets/wallpapers/Azul.bmp",
    "assets/wallpapers/Crystal.bmp",
    "assets/wallpapers/Red_moon_desert.bmp",
    "assets/wallpapers/Ripple.bmp",
    "assets/wallpapers/Vortec_space.bmp"
};

static const char *g_up_names[LH_USERPIC_COUNT] = {
    "Astronaut", "Airplane", "Cat", "Chess", "Dog",
    "Frog", "Guitar", "Skater", "Snowflake", "Guest"
};

static const char *g_up_files[LH_USERPIC_COUNT] = {
    "assets/userpics/astronaut.bmp",
    "assets/userpics/airplane.bmp",
    "assets/userpics/cat.bmp",
    "assets/userpics/chess.bmp",
    "assets/userpics/dog.bmp",
    "assets/userpics/frog.bmp",
    "assets/userpics/guitar.bmp",
    "assets/userpics/skater.bmp",
    "assets/userpics/snowflake.bmp",
    "assets/userpics/guest.bmp"
};

static const char *g_pace_names[LH_PACE_COUNT] = {
    "VSync (240 Hz Lock)",
    "Uncapped (Max FPS)",
    "60 FPS Cap"
};

const char *lh_wallpaper_name(int idx) { return g_wp_names[(idx >= 0 && idx < LH_WP_COUNT) ? idx : 0]; }
const char *lh_wallpaper_file(int idx) { return g_wp_files[(idx >= 0 && idx < LH_WP_COUNT) ? idx : 0]; }
const char *lh_userpic_name(int idx)   { return g_up_names[(idx >= 0 && idx < LH_USERPIC_COUNT) ? idx : 0]; }
const char *lh_userpic_file(int idx)   { return g_up_files[(idx >= 0 && idx < LH_USERPIC_COUNT) ? idx : 0]; }
const char *lh_pacing_name(int mode)   { return g_pace_names[(mode >= 0 && mode < LH_PACE_COUNT) ? mode : 0]; }

int lh_icon_size_px(int mode)
{
    if (mode == LH_ICON_SMALL) return 32;
    if (mode == LH_ICON_LARGE) return 64;
    return 48;
}

void lh_config_defaults(LhConfig *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->wallpaper_idx      = 0;
    cfg->userpic_idx        = 0;
    cfg->cursor_scheme      = LH_CURSCHEME_DEFAULT;
    cfg->sounds_enabled     = 1;
    cfg->icon_size_mode     = LH_ICON_MEDIUM;
    cfg->show_desktop_icons = 1;
    cfg->sidebar_visible    = 1;
    cfg->tile_clock         = 1;
    cfg->tile_digclock      = 1;
    cfg->tile_search        = 1;
    cfg->tile_slideshow     = 0;
    cfg->tile_sysmon        = 1;
    cfg->tile_files         = 1;
    cfg->frame_pacing       = LH_PACE_VSYNC; /* Default VSync 240 Hz */
    cfg->hide_win_taskbar   = 1;
    cfg->anim_enabled       = 1;
    cfg->glass_shadow       = 1;
    cfg->show_hud           = 1;
    cfg->default_alpha      = 255;
}

static void make_ini_path(char *out, size_t cap, const char *base_dir)
{
    if (base_dir && base_dir[0])
        _snprintf(out, cap - 1, "%s\\lh_compositor.ini", base_dir);
    else
        _snprintf(out, cap - 1, "lh_compositor.ini");
    out[cap - 1] = '\0';
}

void lh_config_load(LhConfig *cfg, const char *base_dir)
{
    char path[MAX_PATH];
    lh_config_defaults(cfg);
    make_ini_path(path, sizeof(path), base_dir);

    cfg->wallpaper_idx      = (int)GetPrivateProfileIntA("Shell", "Wallpaper",        cfg->wallpaper_idx, path);
    cfg->userpic_idx        = (int)GetPrivateProfileIntA("Shell", "UserPicture",      cfg->userpic_idx, path);
    cfg->cursor_scheme      = (int)GetPrivateProfileIntA("Shell", "CursorScheme",     cfg->cursor_scheme, path);
    cfg->sounds_enabled     = (int)GetPrivateProfileIntA("Shell", "Sounds",           cfg->sounds_enabled, path);
    cfg->icon_size_mode     = (int)GetPrivateProfileIntA("Shell", "DesktopIconSize",  cfg->icon_size_mode, path);
    cfg->show_desktop_icons = (int)GetPrivateProfileIntA("Shell", "ShowDesktopIcons", cfg->show_desktop_icons, path);
    cfg->sidebar_visible    = (int)GetPrivateProfileIntA("Sidebar", "Visible",        cfg->sidebar_visible, path);
    cfg->tile_clock         = (int)GetPrivateProfileIntA("Sidebar", "ClockTile",      cfg->tile_clock, path);
    cfg->tile_digclock      = (int)GetPrivateProfileIntA("Sidebar", "DigClockTile",   cfg->tile_digclock, path);
    cfg->tile_search        = (int)GetPrivateProfileIntA("Sidebar", "SearchTile",     cfg->tile_search, path);
    cfg->tile_slideshow     = (int)GetPrivateProfileIntA("Sidebar", "SlideshowTile",  cfg->tile_slideshow, path);
    cfg->tile_sysmon        = (int)GetPrivateProfileIntA("Sidebar", "SysMonTile",     cfg->tile_sysmon, path);
    cfg->tile_files         = (int)GetPrivateProfileIntA("Sidebar", "DesktopFiles",   cfg->tile_files, path);
    cfg->frame_pacing       = (int)GetPrivateProfileIntA("Render", "FramePacing",     cfg->frame_pacing, path);
    cfg->hide_win_taskbar   = (int)GetPrivateProfileIntA("Render", "HideWinTaskbar",  cfg->hide_win_taskbar, path);
    cfg->anim_enabled       = (int)GetPrivateProfileIntA("Render", "CustomAnim",      cfg->anim_enabled, path);
    cfg->glass_shadow       = (int)GetPrivateProfileIntA("Render", "CustomShadow",    cfg->glass_shadow, path);
    cfg->show_hud           = (int)GetPrivateProfileIntA("Render", "ShowHUD",         cfg->show_hud, path);
    cfg->default_alpha      = (int)GetPrivateProfileIntA("Render", "DefaultAlpha",    cfg->default_alpha, path);

    if (cfg->wallpaper_idx < 0 || cfg->wallpaper_idx >= LH_WP_COUNT) cfg->wallpaper_idx = 0;
    if (cfg->userpic_idx < 0 || cfg->userpic_idx >= LH_USERPIC_COUNT) cfg->userpic_idx = 0;
    if (cfg->cursor_scheme < 0 || cfg->cursor_scheme >= LH_CURSCHEME_COUNT) cfg->cursor_scheme = 0;
    if (cfg->icon_size_mode < 0 || cfg->icon_size_mode >= LH_ICON_COUNT) cfg->icon_size_mode = 1;
    if (cfg->frame_pacing < 0 || cfg->frame_pacing >= LH_PACE_COUNT) cfg->frame_pacing = 0;
    if (cfg->default_alpha < 120 || cfg->default_alpha > 255) cfg->default_alpha = 255;
}

static void write_ini_int(const char *path, const char *sec, const char *key, int val)
{
    char buf[32];
    _snprintf(buf, sizeof(buf) - 1, "%d", val);
    buf[sizeof(buf) - 1] = '\0';
    WritePrivateProfileStringA(sec, key, buf, path);
}

void lh_config_save(const LhConfig *cfg, const char *base_dir)
{
    char path[MAX_PATH];
    make_ini_path(path, sizeof(path), base_dir);
    write_ini_int(path, "Shell",   "Wallpaper",        cfg->wallpaper_idx);
    write_ini_int(path, "Shell",   "UserPicture",      cfg->userpic_idx);
    write_ini_int(path, "Shell",   "CursorScheme",     cfg->cursor_scheme);
    write_ini_int(path, "Shell",   "Sounds",           cfg->sounds_enabled);
    write_ini_int(path, "Shell",   "DesktopIconSize",  cfg->icon_size_mode);
    write_ini_int(path, "Shell",   "ShowDesktopIcons", cfg->show_desktop_icons);
    write_ini_int(path, "Sidebar", "Visible",          cfg->sidebar_visible);
    write_ini_int(path, "Sidebar", "ClockTile",        cfg->tile_clock);
    write_ini_int(path, "Sidebar", "DigClockTile",     cfg->tile_digclock);
    write_ini_int(path, "Sidebar", "SearchTile",       cfg->tile_search);
    write_ini_int(path, "Sidebar", "SlideshowTile",    cfg->tile_slideshow);
    write_ini_int(path, "Sidebar", "SysMonTile",       cfg->tile_sysmon);
    write_ini_int(path, "Sidebar", "DesktopFiles",     cfg->tile_files);
    write_ini_int(path, "Render",  "FramePacing",      cfg->frame_pacing);
    write_ini_int(path, "Render",  "HideWinTaskbar",   cfg->hide_win_taskbar);
    write_ini_int(path, "Render",  "CustomAnim",       cfg->anim_enabled);
    write_ini_int(path, "Render",  "CustomShadow",     cfg->glass_shadow);
    write_ini_int(path, "Render",  "ShowHUD",          cfg->show_hud);
    write_ini_int(path, "Render",  "DefaultAlpha",     cfg->default_alpha);
}

/* ---- Interactive Plex Settings Panel ---- */
#define SET_ROW_COUNT 16
#define SET_ROW_Y0    42
#define SET_ROW_H     26

void settings_panel_init(LhSettingsPanel *sp)
{
    memset(sp, 0, sizeof(*sp));
    sp->hover_row = -1;
    sp->buf = (uint32_t *)malloc((size_t)LH_SETWIN_W * LH_SETWIN_H * 4);
    sp->dirty = 1;
}

void settings_panel_shutdown(LhSettingsPanel *sp)
{
    free(sp->buf);
    sp->buf = NULL;
}

void settings_panel_open(LhSettingsPanel *sp, int screen_w, int screen_h)
{
    sp->open = 1;
    sp->x = (screen_w - LH_SETWIN_W) / 2;
    sp->y = (screen_h - LH_SETWIN_H) / 2;
    if (sp->x < 10) sp->x = 10;
    if (sp->y < 10) sp->y = 10;
    sp->hover_row = -1;
    sp->close_hover = 0;
    sp->dirty = 1;
}

void settings_panel_close(LhSettingsPanel *sp)
{
    sp->open = 0;
}

static void fill_rect(uint32_t *dst, int dw, int dh, int x, int y, int w, int h, uint32_t col)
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

void settings_panel_render(LhSettingsPanel *sp, const LhConfig *cfg)
{
    static const char *labels[SET_ROW_COUNT] = {
        "Wallpaper (4011)",
        "Start User Picture",
        "Cursor Scheme (4011)",
        "System Sounds (4011)",
        "Desktop Icons",
        "Desktop Icon Size",
        "Sidebar Visible",
        "Tile: Analog Clock",
        "Tile: Digital Clock",
        "Tile: WinFS Search",
        "Tile: Slideshow",
        "Tile: System + Files",
        "Frame Pacing",
        "Fullscreen Hide Win11 Bar",
        "Window Anim (Custom)",
        "Window Shadow (Custom)"
    };
    char val[64];
    int i;
    if (!sp->buf || !sp->dirty) return;

    /* Fill client interior with authentic NORMALBLUE BTNFACE (216,230,245) */
    fill_rect(sp->buf, LH_SETWIN_W, LH_SETWIN_H, 0, 0, LH_SETWIN_W, LH_SETWIN_H, 0xFFD8E6F5u);
    plex_paint_window_chrome(sp->buf, LH_SETWIN_W, LH_SETWIN_H,
                             L"Longhorn 4011 Plex Shell Properties (F2)",
                             NULL, 1, 0,
                             PLEX_BTN_NORMAL, PLEX_BTN_NORMAL,
                             sp->close_hover ? PLEX_BTN_HOT : PLEX_BTN_NORMAL);

    for (i = 0; i < SET_ROW_COUNT; i++) {
        int ry = SET_ROW_Y0 + i * SET_ROW_H;
        uint32_t row_bg = (sp->hover_row == i) ? 0xFFB8D4F6u : ((i & 1) ? 0xFFCFE0F4u : 0xFFDCE9F8u);
        fill_rect(sp->buf, LH_SETWIN_W, LH_SETWIN_H, 12, ry, LH_SETWIN_W - 24, SET_ROW_H - 2, row_bg);

        switch (i) {
        case 0: _snprintf(val, sizeof(val), "< %s >", lh_wallpaper_name(cfg->wallpaper_idx)); break;
        case 1: _snprintf(val, sizeof(val), "< %s >", lh_userpic_name(cfg->userpic_idx)); break;
        case 2: _snprintf(val, sizeof(val), "< %s >", lh_media_cursor_scheme_name(cfg->cursor_scheme)); break;
        case 3: _snprintf(val, sizeof(val), "%s", cfg->sounds_enabled ? "[ON]" : "[OFF]"); break;
        case 4: _snprintf(val, sizeof(val), "%s", cfg->show_desktop_icons ? "[ON]" : "[OFF]"); break;
        case 5: _snprintf(val, sizeof(val), "< %d px >", lh_icon_size_px(cfg->icon_size_mode)); break;
        case 6: _snprintf(val, sizeof(val), "%s", cfg->sidebar_visible ? "[ON]" : "[OFF]"); break;
        case 7: _snprintf(val, sizeof(val), "%s", cfg->tile_clock ? "[ON]" : "[OFF]"); break;
        case 8: _snprintf(val, sizeof(val), "%s", cfg->tile_digclock ? "[ON]" : "[OFF]"); break;
        case 9: _snprintf(val, sizeof(val), "%s", cfg->tile_search ? "[ON]" : "[OFF]"); break;
        case 10: _snprintf(val, sizeof(val), "%s", cfg->tile_slideshow ? "[ON]" : "[OFF]"); break;
        case 11: _snprintf(val, sizeof(val), "%s", (cfg->tile_sysmon || cfg->tile_files) ? "[ON]" : "[OFF]"); break;
        case 12: _snprintf(val, sizeof(val), "< %s >", lh_pacing_name(cfg->frame_pacing)); break;
        case 13: _snprintf(val, sizeof(val), "%s", cfg->hide_win_taskbar ? "[ON - Safe]" : "[OFF]"); break;
        case 14: _snprintf(val, sizeof(val), "%s", cfg->anim_enabled ? "[ON]" : "[OFF]"); break;
        case 15: _snprintf(val, sizeof(val), "%s", cfg->glass_shadow ? "[ON]" : "[OFF]"); break;
        default: val[0] = '\0'; break;
        }
        val[sizeof(val) - 1] = '\0';

        text_gdi_draw_a(sp->buf, LH_SETWIN_W, LH_SETWIN_H, 20, ry + 5, 220, 18,
                        labels[i], PLEX_FONT_BOLD11, 0x1B3166u, 0, 0, 0, 0);
        text_gdi_draw_a(sp->buf, LH_SETWIN_W, LH_SETWIN_H, 240, ry + 5, LH_SETWIN_W - 260, 18,
                        val, PLEX_FONT_TASKBAR, 0x0E2450u, 0, 0, 0, 0);
    }

    text_gdi_draw_a(sp->buf, LH_SETWIN_W, LH_SETWIN_H, 14, LH_SETWIN_H - 26, LH_SETWIN_W - 28, 18,
                    "Click any row to change. Auto-saved to lh_compositor.ini. (Esc to close)",
                    PLEX_FONT_TASKBAR, 0x3A5584u, 1, 0, 0, 0);

    sp->gen++;
    sp->dirty = 0;
}

void settings_panel_mouse_move(LhSettingsPanel *sp, int mx, int my)
{
    int lx, ly, row = -1, ch = 0;
    if (!sp->open) return;
    lx = mx - sp->x;
    ly = my - sp->y;
    if (lx >= LH_SETWIN_W - 27 && lx < LH_SETWIN_W - 4 && ly >= 4 && ly < 26)
        ch = 1;
    else if (lx >= 12 && lx < LH_SETWIN_W - 12 && ly >= SET_ROW_Y0) {
        int idx = (ly - SET_ROW_Y0) / SET_ROW_H;
        if (idx >= 0 && idx < SET_ROW_COUNT) row = idx;
    }
    if (row != sp->hover_row || ch != sp->close_hover) {
        sp->hover_row = row;
        sp->close_hover = ch;
        sp->dirty = 1;
    }
}

int settings_panel_mouse_click(LhSettingsPanel *sp, LhConfig *cfg, int mx, int my)
{
    int lx, ly, row;
    if (!sp->open) return 0;
    lx = mx - sp->x;
    ly = my - sp->y;
    if (lx < 0 || lx >= LH_SETWIN_W || ly < 0 || ly >= LH_SETWIN_H) {
        sp->open = 0;
        return 64;
    }
    if (lx >= LH_SETWIN_W - 27 && lx < LH_SETWIN_W - 4 && ly >= 4 && ly < 26) {
        sp->open = 0;
        return 64;
    }
    if (lx >= 12 && lx < LH_SETWIN_W - 12 && ly >= SET_ROW_Y0) {
        row = (ly - SET_ROW_Y0) / SET_ROW_H;
        if (row < 0 || row >= SET_ROW_COUNT) return 0;
        sp->dirty = 1;
        lh_media_play_sound(LH_SND_MENU);
        switch (row) {
        case 0: cfg->wallpaper_idx = (cfg->wallpaper_idx + 1) % LH_WP_COUNT; return 1;
        case 1: cfg->userpic_idx = (cfg->userpic_idx + 1) % LH_USERPIC_COUNT; return 2;
        case 2: cfg->cursor_scheme = (cfg->cursor_scheme + 1) % LH_CURSCHEME_COUNT; return 4;
        case 3: cfg->sounds_enabled = !cfg->sounds_enabled; return 8;
        case 4: cfg->show_desktop_icons = !cfg->show_desktop_icons; return 32;
        case 5: cfg->icon_size_mode = (cfg->icon_size_mode + 1) % LH_ICON_COUNT; return 32;
        case 6: cfg->sidebar_visible = !cfg->sidebar_visible; return 32;
        case 7: cfg->tile_clock = !cfg->tile_clock; return 32;
        case 8: cfg->tile_digclock = !cfg->tile_digclock; return 32;
        case 9: cfg->tile_search = !cfg->tile_search; return 32;
        case 10: cfg->tile_slideshow = !cfg->tile_slideshow; return 32;
        case 11:
            if (cfg->tile_sysmon || cfg->tile_files) { cfg->tile_sysmon = 0; cfg->tile_files = 0; }
            else { cfg->tile_sysmon = 1; cfg->tile_files = 1; }
            return 32;
        case 12: cfg->frame_pacing = (cfg->frame_pacing + 1) % LH_PACE_COUNT; return 16;
        case 13: cfg->hide_win_taskbar = !cfg->hide_win_taskbar; return 32;
        case 14: cfg->anim_enabled = !cfg->anim_enabled; return 32;
        case 15: cfg->glass_shadow = !cfg->glass_shadow; return 32;
        }
    }
    return 0;
}
