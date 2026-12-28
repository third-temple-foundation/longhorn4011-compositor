/* compositor.c - Phase 3 Authentic Longhorn 4011 Plex Desktop Compositor. */
#include "compositor.h"
#include "plex_theme.h"
#include "plex_chrome.h"
#include "text_gdi.h"
#include "win_capture.h"
#include <shellapi.h>
#define LH_TRAY_W_P4 152
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

static int sprite_disp_w(const Sprite *s) { return s->dw > 0 ? s->dw : s->cw; }
static int sprite_disp_h(const Sprite *s) { return s->dh > 0 ? s->dh : s->ch; }
static int sprite_frame_w(const Sprite *s) { return sprite_disp_w(s) + 2 * PLEX_BORDER_W; }
static int sprite_frame_h(const Sprite *s) { return sprite_disp_h(s) + PLEX_CAPTION_H + PLEX_BORDER_B; }

static int workspace_w(const Compositor *c)
{
    int w = c->screen_w - (c->sidebar.visible ? LH_SIDEBAR_W : 0);
    return w > 260 ? w : 260;
}

static int workspace_h(const Compositor *c)
{
    int h = c->screen_h - PLEX_TASKBAR_H;
    return h > 180 ? h : 180;
}

static void free_sprite_resources(Sprite *s)
{
    if (s->kind == SPRITE_REMOTE && s->pixels) UnmapViewOfFile(s->pixels);
    else if (s->kind == SPRITE_WINCAP && s->pixels) free(s->pixels);
    if (s->section) CloseHandle(s->section);
    free(s->image);
    memset(s, 0, sizeof(*s));
}

static Sprite *find_sprite_locked(Compositor *c, uint32_t id)
{
    int i;
    for (i = 0; i < LH_MAX_SPRITES; i++)
        if (c->sprites[i].used && c->sprites[i].id == id) return &c->sprites[i];
    return NULL;
}

static Sprite *find_wincap_locked(Compositor *c, HWND hwnd)
{
    int i;
    for (i = 0; i < LH_MAX_SPRITES; i++)
        if (c->sprites[i].used && c->sprites[i].kind == SPRITE_WINCAP && c->sprites[i].cap_hwnd == hwnd)
            return &c->sprites[i];
    return NULL;
}

static Sprite *alloc_sprite_locked(Compositor *c)
{
    int i;
    for (i = 0; i < LH_MAX_SPRITES; i++)
        if (!c->sprites[i].used) return &c->sprites[i];
    return NULL;
}

static void mark_all_dirty_locked(Compositor *c)
{
    int i;
    for (i = 0; i < LH_MAX_SPRITES; i++)
        if (c->sprites[i].used) c->sprites[i].dirty = 1;
}

static void clamp_sprite_to_workspace_locked(const Compositor *c, Sprite *s, int cascade_idx)
{
    int ww = workspace_w(c);
    int wh = workspace_h(c);
    int max_cw = ww - 2 * PLEX_BORDER_W - 16;
    int max_ch = wh - PLEX_CAPTION_H - PLEX_BORDER_B - 48;
    int dw = sprite_disp_w(s), dh = sprite_disp_h(s);
    int fw, fh;

    if (max_cw < 220) max_cw = 220;
    if (max_ch < 140) max_ch = 140;

    if (dw > max_cw || dh > max_ch) {
        double rx = (double)max_cw / (double)dw;
        double ry = (double)max_ch / (double)dh;
        double sc = rx < ry ? rx : ry;
        dw = (int)(dw * sc);
        dh = (int)(dh * sc);
        if (dw < 220) dw = 220;
        if (dh < 140) dh = 140;
        s->dw = dw;
        s->dh = dh;
    }

    fw = sprite_frame_w(s);
    fh = sprite_frame_h(s);

    if (cascade_idx >= 0) {
        s->left = 18 + (cascade_idx % 6) * 32;
        s->top  = 40 + (cascade_idx % 5) * 28;
    }
    if (s->left + fw > ww - 4) s->left = ww - fw - 4;
    if (s->left < 4) s->left = 4;
    if (s->top + fh > wh - 4) s->top = wh - fh - 4;
    if (s->top < 4) s->top = 4;
}

static void rebuild_sprite_image(const Compositor *c, Sprite *s)
{
    int dw = sprite_disp_w(s), dh = sprite_disp_h(s);
    int fw = dw + 2 * PLEX_BORDER_W;
    int fh = dh + PLEX_CAPTION_H + PLEX_BORDER_B;
    int active = (s->id == c->focus_id);
    int min_vis = PLEX_BTN_NORMAL, max_vis = PLEX_BTN_NORMAL, close_vis = PLEX_BTN_NORMAL;
    int y, x;

    if (dw <= 0 || dh <= 0) return;
    if (s->iw != fw || s->ih != fh || !s->image) {
        uint32_t *nb = (uint32_t *)realloc(s->image, (size_t)fw * (size_t)fh * 4);
        if (!nb) return;
        s->image = nb;
        s->iw = fw;
        s->ih = fh;
    }

    if (c->press_id == s->id) {
        if (c->press_part == HOVER_MIN)        min_vis   = PLEX_BTN_PRESSED;
        else if (c->press_part == HOVER_MAX)   max_vis   = PLEX_BTN_PRESSED;
        else if (c->press_part == HOVER_CLOSE) close_vis = PLEX_BTN_PRESSED;
    } else if (c->hover_id == s->id) {
        if (c->hover_part == HOVER_MIN)        min_vis   = PLEX_BTN_HOT;
        else if (c->hover_part == HOVER_MAX)   max_vis   = PLEX_BTN_HOT;
        else if (c->hover_part == HOVER_CLOSE) close_vis = PLEX_BTN_HOT;
    }

    plex_paint_window_chrome(s->image, fw, fh, s->title,
                             s->has_icon ? s->icon : NULL,
                             active, s->maximized,
                             min_vis, max_vis, close_vis);

    if (s->pixels && s->cw > 0 && s->ch > 0) {
        if (dw == s->cw && dh == s->ch) {
            for (y = 0; y < dh; y++) {
                memcpy(s->image + (PLEX_CAPTION_H + y) * fw + PLEX_BORDER_W,
                       s->pixels + y * s->cw, (size_t)dw * 4);
            }
        } else {
            for (y = 0; y < dh; y++) {
                int sy = (y * s->ch) / dh;
                const uint32_t *sr = s->pixels + sy * s->cw;
                uint32_t *dr = s->image + (PLEX_CAPTION_H + y) * fw + PLEX_BORDER_W;
                for (x = 0; x < dw; x++) {
                    dr[x] = sr[(x * s->cw) / dw];
                }
            }
        }
    } else {
        for (y = 0; y < dh; y++) {
            uint32_t *dr = s->image + (PLEX_CAPTION_H + y) * fw + PLEX_BORDER_W;
            for (x = 0; x < dw; x++) dr[x] = 0xFF000000u | (uint32_t)PLEX_BTNFACE;
        }
    }

    s->gen++;
    s->dirty = 0;
}

static void fill_rect_alpha(uint32_t *dst, int dw, int dh,
                            int x0, int y0, int w, int h, uint32_t argb)
{
    int x, y;
    uint32_t sa = (argb >> 24) & 255u;
    uint32_t sr = (argb >> 16) & 255u, sg = (argb >> 8) & 255u, sb = argb & 255u;
    if (sa == 0) return;
    for (y = y0; y < y0 + h; y++) {
        if (y < 0 || y >= dh) continue;
        for (x = x0; x < x0 + w; x++) {
            uint32_t d, da, ia, oa;
            if (x < 0 || x >= dw) continue;
            if (sa == 255) { dst[y * dw + x] = argb; continue; }
            d = dst[y * dw + x];
            da = d >> 24;
            ia = 255 - sa;
            oa = sa + ((da * ia + 127) / 255);
            if (oa > 255) oa = 255;
            dst[y * dw + x] = (oa << 24) |
                              (((sr * sa + ((d >> 16) & 255) * ia + 127) / 255) << 16) |
                              (((sg * sa + ((d >>  8) & 255) * ia + 127) / 255) <<  8) |
                              (((sb * sa + ( d        & 255) * ia + 127) / 255));
        }
    }
}

typedef struct TaskBtnRect {
    int      idx;
    uint32_t id;
    int      x, y, w, h;
} TaskBtnRect;

static int layout_taskbar_buttons(const Compositor *c, TaskBtnRect *out, int max_out)
{
    int i, n = 0;
    int avail_x = PLEX_START_W + 6;
    int avail_w = c->screen_w - LH_TRAY_W_P4 - avail_x - 6;
    int bw;
    if (avail_w < 40) return 0;

    for (i = 0; i < LH_MAX_SPRITES && n < max_out; i++) {
        const Sprite *s = &c->sprites[i];
        if (!s->used || !s->visible || s->closed_by_user) continue;
        out[n].idx = i;
        out[n].id  = s->id;
        n++;
    }
    if (n == 0) return 0;
    bw = avail_w / n;
    if (bw > 170) bw = 170;
    if (bw < 64)  bw = 64;
    for (i = 0; i < n; i++) {
        out[i].x = avail_x + i * (bw + 3);
        out[i].y = c->screen_h - PLEX_TASKBAR_H + 1;
        out[i].w = bw;
        out[i].h = PLEX_TASKBAR_H - 1;
    }
    return n;
}

static void rebuild_overlay(Compositor *c)
{
    int w = c->screen_w, h = c->screen_h;
    int ty = h - PLEX_TASKBAR_H;
    int start_st = 0;
    TaskBtnRect btns[LH_MAX_SPRITES];
    int nbtn, i;
    SYSTEMTIME st;
    char clock_buf[32];

    if (!c->overlay || w <= 0 || h <= 0) return;
    memset(c->overlay, 0, (size_t)w * (size_t)h * 4);

    /* 1. Authentic Plex TaskBar.BACKGROUNDBOTTOM (res 202) */
    plex_blit_9slice(c->overlay, w, h, PLEX_ASSET_TASKBAR_BG, 0, 0, ty, w, PLEX_TASKBAR_H);

    /* 2. Authentic Plex Start::Button (res 289, 3 states) */
    if (c->press_part == HOVER_START || c->start_menu.open) start_st = 2;
    else if (c->hover_part == HOVER_START) start_st = 1;
    plex_blit_9slice(c->overlay, w, h, PLEX_ASSET_START_BTN, start_st,
                     0, h - PLEX_START_H, PLEX_START_W, PLEX_START_H);
    text_gdi_draw_a(c->overlay, w, h,
                    14, h - PLEX_START_H + 1, PLEX_START_W - 24, PLEX_START_H - 2,
                    "start", PLEX_FONT_START, 0xFFFFFFu, 1,
                    2, 2, PLEX_STARTSHADOW);

    /* 3. Authentic Plex TaskBand::Toolbar.BUTTON (res 301) + Real 16x16 HICON */
    nbtn = layout_taskbar_buttons(c, btns, LH_MAX_SPRITES);
    for (i = 0; i < nbtn; i++) {
        const Sprite *s = &c->sprites[btns[i].idx];
        int is_act = (s->id == c->focus_id && !s->minimized);
        int is_hov = (c->hover_part == HOVER_TASKBTN && c->hover_id == s->id);
        int is_prs = (c->press_part == HOVER_TASKBTN && c->press_id == s->id);
        int st_idx = 0;
        int tx_off = s->has_icon ? 26 : 8;
        if (is_prs)                st_idx = 2;
        else if (is_act && is_hov) st_idx = 5;
        else if (is_act)           st_idx = 4;
        else if (is_hov)           st_idx = 1;
        plex_blit_9slice(c->overlay, w, h, PLEX_ASSET_TASKBAR_BTN, st_idx,
                         btns[i].x, btns[i].y, btns[i].w, btns[i].h);
        if (s->has_icon) {
            plex_blit_icon16(c->overlay, w, h, btns[i].x + 6, btns[i].y + 6, s->icon);
        }
        text_gdi_draw_w(c->overlay, w, h,
                        btns[i].x + tx_off, btns[i].y + 1,
                        btns[i].w - tx_off - 6, btns[i].h - 2,
                        s->title, PLEX_FONT_TASKBAR,
                        s->minimized ? PLEX_INACTIVETEXT : 0xFFFFFFu,
                        0, 1, 1, PLEX_CAPSHADOW_DEFAULT);
    }

    /* 4. Authentic Plex Tray (res 312) + Real Clock */
    /* 4. Authentic Plex TrayNotifyHoriz (res 312) + real tray icons (vol/net/pwr) + live clock */
    plex_blit_9slice(c->overlay, w, h, PLEX_ASSET_TRAY_BG, 0,
                     w - LH_TRAY_W_P4, ty, LH_TRAY_W_P4, PLEX_TASKBAR_H);
    tray_info_draw_icons(&c->tray, c->overlay, w, h, w - LH_TRAY_W_P4 + 8, ty + 8);
    GetLocalTime(&st);
    sprintf(clock_buf, "%02u:%02u:%02u", (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);
    text_gdi_draw_a(c->overlay, w, h,
                    w - 86, ty + 1, 80, PLEX_TASKBAR_H - 2,
                    clock_buf, PLEX_FONT_TASKBAR, 0xFFFFFFu, 1,
                    1, 1, PLEX_CAPSHADOW_DEFAULT);

    /* 4b. Tray hover tooltip */
    if (c->hover_part == HOVER_TRAY) {
        char tip[128];
        int tw = 310, th = 22;
        int tx = w - tw - 8, tby = ty - th - 6;
        if (tx < 8) tx = 8;
        tray_info_format_tooltip(&c->tray, tip, (int)sizeof(tip));
        fill_rect_alpha(c->overlay, w, h, tx, tby, tw, th, 0xF0FFFCE0u);
        fill_rect_alpha(c->overlay, w, h, tx, tby, tw, 1, 0xFF3A5584u);
        fill_rect_alpha(c->overlay, w, h, tx, tby + th - 1, tw, 1, 0xFF3A5584u);
        fill_rect_alpha(c->overlay, w, h, tx, tby, 1, th, 0xFF3A5584u);
        fill_rect_alpha(c->overlay, w, h, tx + tw - 1, tby, 1, th, 0xFF3A5584u);
        text_gdi_draw_a(c->overlay, w, h, tx + 6, tby + 3, tw - 12, 16,
                        tip, PLEX_FONT_TASKBAR, 0x102448u, 1, 0, 0, 0);
    }

    /* 5. Compact translucent top-left HUD (toggleable with F7) */
    if (c->show_hud) {
        char hud[256];
        int max_hw = workspace_w(c) - 20;
        if (max_hw > 920) max_hw = 920;
        sprintf(hud,
                "LH4011 Plex P5 | %s %d FPS | %s | %d win | F2:Props F3:Scan F5:Side F6:Pace F7:HUD Ctrl+F:WinFS F11:Full",
                c->backend_name ? c->backend_name : "?",
                c->fps,
                lh_pacing_name(c->cfg.frame_pacing),
                nbtn);
        fill_rect_alpha(c->overlay, w, h, 10, 8, max_hw, 24, 0xC8102444u);
        fill_rect_alpha(c->overlay, w, h, 10, 8, max_hw, 1,  0xD072B2F5u);
        fill_rect_alpha(c->overlay, w, h, 10, 31, max_hw, 1, 0xD0386CB3u);
        text_gdi_draw_a(c->overlay, w, h, 18, 9, max_hw - 16, 22,
                        hud, PLEX_FONT_HUD, 0xFFFFFFu, 0,
                        1, 1, 0x0A1526u);
    }

    c->overlay_gen++;
    c->overlay_dirty = 0;
}

void comp_init(Compositor *c, HWND self_hwnd, int w, int h)
{
    memset(c, 0, sizeof(*c));
    InitializeCriticalSection(&c->lock);
    c->self_hwnd    = self_hwnd;
    c->screen_w     = w;
    c->screen_h     = h;
    c->show_hud     = 1;
    c->anim_enabled = 1;
    c->cur_cursor   = LH_CUR_ARROW;

    text_gdi_init();
    plex_assets_init();
    lh_media_init(plex_get_base_dir());
    lh_config_load(&c->cfg, plex_get_base_dir());
    lh_media_set_cursor_scheme(c->cfg.cursor_scheme);
    lh_media_set_muted(!c->cfg.sounds_enabled);
    plex_set_wallpaper_file(lh_wallpaper_file(c->cfg.wallpaper_idx));
    plex_set_userpic_file(lh_userpic_file(c->cfg.userpic_idx));

    c->show_hud     = c->cfg.show_hud;
    c->anim_enabled = c->cfg.anim_enabled;
    c->vsync        = (c->cfg.frame_pacing == LH_PACE_VSYNC) ? 1 : 0;
    c->muted        = lh_media_is_muted();

    wincap_init();
    desktop_init(&c->desktop, w, h, lh_icon_size_px(c->cfg.icon_size_mode));
    c->desktop.visible = c->cfg.show_desktop_icons;
    sidebar_init(&c->sidebar, self_hwnd);
    c->sidebar.visible = c->cfg.sidebar_visible;
    start_menu_init(&c->start_menu);
    tray_info_init(&c->tray);
    logoff_dialog_init(&c->logoff);
    settings_panel_init(&c->settings);
    winfs_search_init(&c->winfs);

    c->wallpaper = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
    if (c->wallpaper) {
        plex_render_wallpaper(c->wallpaper, w, h);
        c->wallpaper_gen = 1;
    }
    c->overlay = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
    c->overlay_dirty = 1;
    c->last_autoscan_ms = GetTickCount();

    comp_rescan_windows(c);
}

void comp_shutdown(Compositor *c)
{
    int i;
    EnterCriticalSection(&c->lock);
    for (i = 0; i < LH_MAX_SPRITES; i++)
        if (c->sprites[i].used) free_sprite_resources(&c->sprites[i]);
    free(c->wallpaper); c->wallpaper = NULL;
    free(c->overlay);   c->overlay   = NULL;
    LeaveCriticalSection(&c->lock);
    DeleteCriticalSection(&c->lock);

    lh_config_save(&c->cfg, plex_get_base_dir());
    winfs_search_shutdown(&c->winfs);
    settings_panel_shutdown(&c->settings);
    logoff_dialog_shutdown(&c->logoff);
    tray_info_shutdown();
    desktop_shutdown(&c->desktop);
    start_menu_shutdown(&c->start_menu);
    sidebar_shutdown(&c->sidebar);
    wincap_shutdown();
    lh_media_shutdown();
    plex_assets_shutdown();
    text_gdi_shutdown();
}

void comp_resize(Compositor *c, int w, int h)
{
    int i;
    if (w <= 0 || h <= 0) return;
    EnterCriticalSection(&c->lock);
    c->screen_w = w;
    c->screen_h = h;

    free(c->wallpaper);
    c->wallpaper = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
    if (c->wallpaper) {
        plex_render_wallpaper(c->wallpaper, w, h);
        c->wallpaper_gen++;
    }
    free(c->overlay);
    c->overlay = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
    c->overlay_dirty = 1;
    c->sidebar.dirty = 1;
    c->desktop.dirty = 1;

    for (i = 0; i < LH_MAX_SPRITES; i++) {
        Sprite *s = &c->sprites[i];
        if (!s->used) continue;
        if (s->maximized) {
            int ww = workspace_w(c), wh = workspace_h(c);
            s->left = 0; s->top = 0;
            s->dw = ww - 2 * PLEX_BORDER_W;
            s->dh = wh - PLEX_CAPTION_H - PLEX_BORDER_B;
            if (s->dw < 160) s->dw = 160;
            if (s->dh < 100) s->dh = 100;
            s->dirty = 1;
        } else {
            clamp_sprite_to_workspace_locked(c, s, -1);
        }
    }
    LeaveCriticalSection(&c->lock);
}

int comp_rescan_windows(Compositor *c)
{
    WinCapInfo infos[LH_MAX_WINCAP];
    int n, i, added = 0;

    n = wincap_enumerate(c->self_hwnd, infos, LH_MAX_WINCAP);

    EnterCriticalSection(&c->lock);
    for (i = 0; i < n; i++) {
        Sprite *s = find_wincap_locked(c, infos[i].hwnd);
        if (s) {
            s->closed_by_user = 0;
            s->visible = 1;
            wcsncpy(s->title, infos[i].title, 127);
            s->title[127] = 0;
            if (!s->has_icon) s->has_icon = wincap_get_icon(infos[i].hwnd, s->icon);
            clamp_sprite_to_workspace_locked(c, s, -1);
            s->dirty = 1;
            continue;
        }
        s = alloc_sprite_locked(c);
        if (!s) break;
        memset(s, 0, sizeof(*s));
        s->used     = 1;
        s->kind     = SPRITE_WINCAP;
        s->id       = LH_WINCAP_ID_BASE + (++c->wincap_seq);
        s->cap_hwnd = infos[i].hwnd;
        s->z        = ++c->next_z;
        s->visible  = 1;
        s->alpha    = 255;
        wcsncpy(s->title, infos[i].title, 127);
        s->title[127] = 0;
        s->has_icon = wincap_get_icon(infos[i].hwnd, s->icon);

        if (wincap_capture(infos[i].hwnd, &s->pixels, &s->cw, &s->ch)) {
            clamp_sprite_to_workspace_locked(c, s, added);
            s->last_cap_ms = GetTickCount();
            s->dirty = 1;
            if (c->anim_enabled) { s->anim_mode = ANIM_OPEN; s->anim_t = 0.0f; }
            c->focus_id = s->id;
            added++;
        } else {
            free_sprite_resources(s);
        }
    }
    c->overlay_dirty = 1;
    LeaveCriticalSection(&c->lock);
    return added;
}

void comp_capture_tick(Compositor *c, DWORD now_ms)
{
    if (tray_info_poll(&c->tray, now_ms)) c->overlay_dirty = 1;
    if (now_ms - c->last_autoscan_ms >= 2000u) {
        c->last_autoscan_ms = now_ms;
        comp_rescan_windows(c);
    }
    int tried;
    EnterCriticalSection(&c->lock);
    for (tried = 0; tried < LH_MAX_SPRITES; tried++) {
        int idx = (c->cap_cursor + tried) % LH_MAX_SPRITES;
        Sprite *s = &c->sprites[idx];
        if (!s->used || s->kind != SPRITE_WINCAP) continue;

        if (!IsWindow(s->cap_hwnd)) {
            uint32_t dead_id = s->id;
            free_sprite_resources(s);
            if (c->focus_id == dead_id) c->focus_id = 0;
            c->overlay_dirty = 1;
            c->cap_cursor = (idx + 1) % LH_MAX_SPRITES;
            break;
        }
        if (s->minimized || s->closed_by_user) continue;
        if (now_ms - s->last_cap_ms < 50u) continue;

        {
            HWND hw = s->cap_hwnd;
            uint32_t *px = s->pixels;
            int cw = s->cw, ch = s->ch;
            wchar_t title[128];
            GetWindowTextW(hw, title, 128);
            if (title[0] && wcscmp(title, s->title) != 0) {
                wcsncpy(s->title, title, 127);
                s->title[127] = 0;
                c->overlay_dirty = 1;
            }
            if (wincap_capture(hw, &px, &cw, &ch)) {
                s->pixels = px;
                s->cw = cw;
                s->ch = ch;
                s->dirty = 1;
            }
            s->last_cap_ms = now_ms;
            c->cap_cursor = (idx + 1) % LH_MAX_SPRITES;
            break;
        }
    }
    LeaveCriticalSection(&c->lock);
}

void comp_tick_anim(Compositor *c, float dt)
{
    int i;
    if (dt < 0.0001f) dt = 0.0001f;
    if (dt > 0.05f)   dt = 0.05f;

    EnterCriticalSection(&c->lock);
    for (i = 0; i < LH_MAX_SPRITES; i++) {
        Sprite *s = &c->sprites[i];
        if (!s->used) continue;

        if (!c->anim_enabled) {
            if (s->anim_mode == ANIM_MINIMIZE) { s->minimized = 1; c->overlay_dirty = 1; }
            else if (s->anim_mode == ANIM_CLOSE) { s->closed_by_user = 1; c->overlay_dirty = 1; }
            s->anim_mode = ANIM_NONE;
            s->anim_t = 1.0f;
            s->tilt_x = 0.0f;
            continue;
        }

        if (s->anim_mode == ANIM_OPEN) {
            s->anim_t += dt / 0.18f;
            if (s->anim_t >= 1.0f) { s->anim_t = 1.0f; s->anim_mode = ANIM_NONE; }
        } else if (s->anim_mode == ANIM_MINIMIZE) {
            s->anim_t += dt / 0.14f;
            if (s->anim_t >= 1.0f) {
                s->anim_t = 1.0f;
                s->anim_mode = ANIM_NONE;
                s->minimized = 1;
                c->overlay_dirty = 1;
            }
        } else if (s->anim_mode == ANIM_CLOSE) {
            s->anim_t += dt / 0.14f;
            if (s->anim_t >= 1.0f) {
                s->anim_t = 1.0f;
                s->anim_mode = ANIM_NONE;
                s->closed_by_user = 1;
                if (c->focus_id == s->id) c->focus_id = 0;
                c->overlay_dirty = 1;
            }
        }

        /* Velocity-damped spring for DCE 3D horizontal drag tilt */
        {
            float target = (c->dragging && c->drag_id == s->id) ? s->drag_vx : 0.0f;
            float decay = 1.0f - expf(-dt * 16.0f);
            if (target > 6.0f) target = 6.0f;
            if (target < -6.0f) target = -6.0f;
            s->tilt_x += (target - s->tilt_x) * decay;
            s->drag_vx *= expf(-dt * 18.0f);
            if (fabsf(s->tilt_x) < 0.02f && fabsf(target) < 0.02f) s->tilt_x = 0.0f;
        }
    }
    LeaveCriticalSection(&c->lock);
}

void comp_on_copydata(Compositor *c, const LhSidebarTelemetry *tel)
{
    EnterCriticalSection(&c->lock);
    sidebar_on_copydata(&c->sidebar, tel);
    LeaveCriticalSection(&c->lock);
}

/* ---- Out-of-process Named Pipe IPC sprites (protocol.h 0x08..0x0C) ---- */

int comp_remote_create(Compositor *c, const LhMsg *m)
{
    char sec_name[64];
    char title_buf[24];
    HANDLE hsec;
    void *view;
    Sprite *s;
    size_t bytes;

    if (m->width == 0 || m->height == 0 || m->width > LH_MAX_SURF_DIM || m->height > LH_MAX_SURF_DIM)
        return (int)LH_ERR_BAD_SIZE;
    bytes = (size_t)m->width * (size_t)m->height * 4;
    sprintf(sec_name, "%s%u", LH_SURF_PREFIX, (unsigned)m->id);
    hsec = OpenFileMappingA(FILE_MAP_READ, FALSE, sec_name);
    if (!hsec) return (int)LH_ERR_NO_SURFACE;
    view = MapViewOfFile(hsec, FILE_MAP_READ, 0, 0, bytes);
    if (!view) { CloseHandle(hsec); return (int)LH_ERR_NO_SURFACE; }

    EnterCriticalSection(&c->lock);
    s = find_sprite_locked(c, m->id);
    if (s) free_sprite_resources(s);
    else s = alloc_sprite_locked(c);
    if (!s) {
        LeaveCriticalSection(&c->lock);
        UnmapViewOfFile(view); CloseHandle(hsec);
        return (int)LH_ERR_FULL;
    }
    memset(s, 0, sizeof(*s));
    s->used    = 1;
    s->kind    = SPRITE_REMOTE;
    s->id      = m->id;
    s->left    = m->left;
    s->top     = m->top;
    s->cw      = (int)m->width;
    s->ch      = (int)m->height;
    s->z       = ++c->next_z;
    s->visible = 1;
    s->alpha   = (m->alpha <= 255) ? m->alpha : 255;
    s->pixels  = (uint32_t *)view;
    s->section = hsec;
    memcpy(title_buf, m->title, 20);
    title_buf[20] = 0;
    if (title_buf[0]) {
        MultiByteToWideChar(CP_UTF8, 0, title_buf, -1, s->title, 128);
        s->title[127] = 0;
    } else {
        swprintf(s->title, 128, L"IPC Client #%u", (unsigned)m->id);
    }
    s->dirty = 1;
    if (c->anim_enabled) { s->anim_mode = ANIM_OPEN; s->anim_t = 0.0f; }
    clamp_sprite_to_workspace_locked(c, s, -1);
    c->focus_id = s->id;
    mark_all_dirty_locked(c);
    c->overlay_dirty = 1;
    LeaveCriticalSection(&c->lock);
    return (int)LH_OK;
}

int comp_remote_destroy(Compositor *c, uint32_t id)
{
    Sprite *s;
    EnterCriticalSection(&c->lock);
    s = find_sprite_locked(c, id);
    if (s && s->kind == SPRITE_REMOTE) {
        free_sprite_resources(s);
        if (c->focus_id == id) c->focus_id = 0;
        c->overlay_dirty = 1;
        LeaveCriticalSection(&c->lock);
        return (int)LH_OK;
    }
    LeaveCriticalSection(&c->lock);
    return (int)LH_ERR_NO_SPRITE;
}

int comp_remote_update(Compositor *c, const LhMsg *m)
{
    Sprite *s;
    EnterCriticalSection(&c->lock);
    s = find_sprite_locked(c, m->id);
    if (!s || s->kind != SPRITE_REMOTE) {
        LeaveCriticalSection(&c->lock);
        return (int)LH_ERR_NO_SPRITE;
    }
    if (!s->closed_by_user) {
        if ((m->flags & LH_UPD_POSITION) && !s->maximized && !(c->dragging && c->drag_id == s->id)) {
            s->left = m->left;
            s->top  = m->top;
        }
        s->dirty = 1;
    }
    LeaveCriticalSection(&c->lock);
    return (int)LH_OK;
}

int comp_remote_zorder(Compositor *c, const LhMsg *m)
{
    Sprite *s;
    EnterCriticalSection(&c->lock);
    s = find_sprite_locked(c, m->id);
    if (!s || s->kind != SPRITE_REMOTE) {
        LeaveCriticalSection(&c->lock);
        return (int)LH_ERR_NO_SPRITE;
    }
    if (!s->closed_by_user) {
        s->z = ++c->next_z;
        c->focus_id = s->id;
        mark_all_dirty_locked(c);
        c->overlay_dirty = 1;
    }
    LeaveCriticalSection(&c->lock);
    return (int)LH_OK;
}

int comp_remote_show(Compositor *c, const LhMsg *m)
{
    Sprite *s;
    EnterCriticalSection(&c->lock);
    s = find_sprite_locked(c, m->id);
    if (!s || s->kind != SPRITE_REMOTE) {
        LeaveCriticalSection(&c->lock);
        return (int)LH_ERR_NO_SPRITE;
    }
    if (!s->closed_by_user) {
        s->visible = (m->flags != LH_SHOW_HIDE) ? 1 : 0;
        c->overlay_dirty = 1;
    }
    LeaveCriticalSection(&c->lock);
    return (int)LH_OK;
}

int comp_remote_alpha(Compositor *c, const LhMsg *m)
{
    Sprite *s;
    EnterCriticalSection(&c->lock);
    s = find_sprite_locked(c, m->id);
    if (!s || s->kind != SPRITE_REMOTE) {
        LeaveCriticalSection(&c->lock);
        return (int)LH_ERR_NO_SPRITE;
    }
    s->alpha = (m->alpha <= 255) ? m->alpha : 255;
    LeaveCriticalSection(&c->lock);
    return (int)LH_OK;
}

void comp_remote_drop_owner(Compositor *c, const uint32_t *ids, int n)
{
    int i;
    EnterCriticalSection(&c->lock);
    for (i = 0; i < n; i++) {
        Sprite *s = find_sprite_locked(c, ids[i]);
        if (s && s->kind == SPRITE_REMOTE) {
            free_sprite_resources(s);
            if (c->focus_id == ids[i]) c->focus_id = 0;
        }
    }
    c->overlay_dirty = 1;
    LeaveCriticalSection(&c->lock);
}

/* ---- Hit testing, 4-edge resize & Real Win32 Input Forwarding ---- */

static int hit_resize_edge(const Sprite *s, int x, int y)
{
    int fw = sprite_frame_w(s), fh = sprite_frame_h(s);
    int lx = x - s->left, ly = y - s->top;
    int edge = RESIZE_NONE;
    if (s->maximized) return RESIZE_NONE;
    if (lx < -3 || ly < -3 || lx > fw + 3 || ly > fh + 3) return RESIZE_NONE;
    if (lx < 7) edge |= RESIZE_L;
    else if (lx >= fw - 7) edge |= RESIZE_R;
    if (ly >= fh - 7) edge |= RESIZE_B;
    else if (ly < 4) edge |= RESIZE_T;
    return edge;
}

static int cursor_for_edge(int edge)
{
    if ((edge == (RESIZE_L | RESIZE_T)) || (edge == (RESIZE_R | RESIZE_B))) return LH_CUR_SIZENWSE;
    if ((edge == (RESIZE_R | RESIZE_T)) || (edge == (RESIZE_L | RESIZE_B))) return LH_CUR_SIZENESW;
    if (edge & (RESIZE_L | RESIZE_R)) return LH_CUR_SIZEWE;
    if (edge & (RESIZE_T | RESIZE_B)) return LH_CUR_SIZENS;
    return LH_CUR_ARROW;
}

static Sprite *hit_sprite_locked(Compositor *c, int x, int y, int *part_out, int *edge_out)
{
    Sprite *best = NULL;
    int i, part = HOVER_NONE, edge = RESIZE_NONE;
    for (i = 0; i < LH_MAX_SPRITES; i++) {
        Sprite *s = &c->sprites[i];
        int fw, fh, e;
        if (!s->used || !s->visible || s->minimized || s->closed_by_user) continue;
        fw = sprite_frame_w(s); fh = sprite_frame_h(s);
        e = hit_resize_edge(s, x, y);
        if (e != RESIZE_NONE || (x >= s->left && x < s->left + fw && y >= s->top && y < s->top + fh)) {
            if (!best || s->z > best->z) { best = s; edge = e; }
        }
    }
    if (best && edge == RESIZE_NONE) {
        int fw = sprite_frame_w(best);
        int lx = x - best->left, ly = y - best->top;
        int bx_close = fw - PLEX_BTN_RMARGIN - PLEX_BTN_W;
        int bx_max   = bx_close - PLEX_BTN_GAP - PLEX_BTN_W;
        int bx_min   = bx_max   - PLEX_BTN_GAP - PLEX_BTN_W;
        if (ly >= PLEX_BTN_Y && ly < PLEX_BTN_Y + PLEX_BTN_H) {
            if (lx >= bx_close && lx < bx_close + PLEX_BTN_W)      part = HOVER_CLOSE;
            else if (lx >= bx_max && lx < bx_max + PLEX_BTN_W)     part = HOVER_MAX;
            else if (lx >= bx_min && lx < bx_min + PLEX_BTN_W)     part = HOVER_MIN;
        }
    }
    if (part_out) *part_out = part;
    if (edge_out) *edge_out = edge;
    return best;
}

static HWND resolve_child_hwnd(HWND root, int cx, int cy, int *out_x, int *out_y)
{
    HWND cur = root;
    POINT pt;
    int depth;
    pt.x = cx; pt.y = cy;
    for (depth = 0; depth < 8; depth++) {
        HWND ch = ChildWindowFromPointEx(cur, pt, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
        if (!ch || ch == cur) break;
        MapWindowPoints(cur, ch, &pt, 1);
        cur = ch;
    }
    *out_x = pt.x;
    *out_y = pt.y;
    return cur;
}

static void forward_mouse_to_sprite(const Sprite *s, UINT msg, WPARAM wp, int mx, int my)
{
    int dw, dh, lx, ly, cx, cy, tx, ty;
    HWND target;
    if (!s || s->kind != SPRITE_WINCAP || !s->cap_hwnd || !IsWindow(s->cap_hwnd)) return;
    dw = sprite_disp_w(s); dh = sprite_disp_h(s);
    lx = mx - (s->left + PLEX_BORDER_W);
    ly = my - (s->top + PLEX_CAPTION_H);
    if (lx < 0 || ly < 0 || lx >= dw || ly >= dh) return;
    cx = (dw > 0 && s->cw > 0) ? (lx * s->cw) / dw : lx;
    cy = (dh > 0 && s->ch > 0) ? (ly * s->ch) / dh : ly;
    target = resolve_child_hwnd(s->cap_hwnd, cx, cy, &tx, &ty);
    PostMessageW(target, msg, wp, MAKELPARAM(tx, ty));
}

static void toggle_maximize(Compositor *c, Sprite *s)
{
    if (!s->maximized) {
        int ww = workspace_w(c), wh = workspace_h(c);
        s->sv_left = s->left; s->sv_top = s->top;
        s->sv_dw   = s->dw;   s->sv_dh  = s->dh;
        s->left = 0; s->top = 0;
        s->dw = ww - 2 * PLEX_BORDER_W;
        s->dh = wh - PLEX_CAPTION_H - PLEX_BORDER_B;
        if (s->dw < 160) s->dw = 160;
        if (s->dh < 100) s->dh = 100;
        s->maximized = 1;
    } else {
        s->left = s->sv_left; s->top = s->sv_top;
        s->dw   = s->sv_dw;   s->dh  = s->sv_dh;
        s->maximized = 0;
    }
    s->dirty = 1;
    lh_media_play_sound(LH_SND_RESTORE);
}

void comp_mouse_down(Compositor *c, int x, int y)
{
    Sprite *s;
    int part = HOVER_NONE, edge = RESIZE_NONE;
    int ty = c->screen_h - PLEX_TASKBAR_H;
    int sm_x = 0, sm_y = ty - LH_STARTMENU_H;
    int need_rescan = 0;

    EnterCriticalSection(&c->lock);

    if (c->logoff.open) {
        int lact = logoff_dialog_mouse_click(&c->logoff, x, y);
        if (lact == LOGOFF_ACT_EXIT) { lh_media_play_sound(LH_SND_LOGOFF); c->want_exit = 1; }
        else if (lact == LOGOFF_ACT_LOCK) { c->want_lock = 1; }
        c->overlay_dirty = 1;
        LeaveCriticalSection(&c->lock);
        return;
    }
    if (c->desktop.ctx.open) {
        int cact = desktop_ctx_click(&c->desktop, x, y);
        if (cact == DCTX_REFRESH)         desktop_refresh(&c->desktop, c->screen_w, c->screen_h);
        else if (cact == DCTX_POWERSHELL) ShellExecuteW(NULL, L"open", L"powershell.exe", NULL, NULL, SW_SHOWNORMAL);
        else if (cact == DCTX_WINFS_SEARCH) winfs_search_open(&c->winfs, c->screen_w, c->screen_h);
        else if (cact == DCTX_TOGGLE_SB)  { c->sidebar.visible = !c->sidebar.visible; c->cfg.sidebar_visible = c->sidebar.visible; c->sidebar.dirty = 1; lh_config_save(&c->cfg, plex_get_base_dir()); }
        else if (cact == DCTX_SETTINGS)   settings_panel_open(&c->settings, c->screen_w, c->screen_h);
        c->overlay_dirty = 1;
        LeaveCriticalSection(&c->lock);
        return;
    }
    if (c->winfs.open) {
        winfs_search_mouse_click(&c->winfs, x, y);
        c->overlay_dirty = 1;
        LeaveCriticalSection(&c->lock);
        return;
    }
    if (c->settings.open) {
        int chg = settings_panel_mouse_click(&c->settings, &c->cfg, x, y);
        if (chg) {
            if (chg & 1) {
                plex_set_wallpaper_file(lh_wallpaper_file(c->cfg.wallpaper_idx));
                if (c->wallpaper) { plex_render_wallpaper(c->wallpaper, c->screen_w, c->screen_h); c->wallpaper_gen++; }
            }
            if (chg & 2) { plex_set_userpic_file(lh_userpic_file(c->cfg.userpic_idx)); c->start_menu.dirty = 1; }
            if (chg & 4) lh_media_set_cursor_scheme(c->cfg.cursor_scheme);
            if (chg & 8) { lh_media_set_muted(!c->cfg.sounds_enabled); c->muted = lh_media_is_muted(); }
            if (chg & 16) { c->vsync = (c->cfg.frame_pacing == LH_PACE_VSYNC) ? 1 : 0; c->want_pacing_sync = 1; }
            if (chg & 32) {
                c->desktop.visible = c->cfg.show_desktop_icons;
                desktop_set_icon_size(&c->desktop, lh_icon_size_px(c->cfg.icon_size_mode), c->screen_w, c->screen_h);
                c->sidebar.visible = c->cfg.sidebar_visible;
                c->sidebar.dirty = 1;
                c->anim_enabled = c->cfg.anim_enabled;
                c->want_taskbar_sync = 1;
            }
            lh_config_save(&c->cfg, plex_get_base_dir());
            c->overlay_dirty = 1;
        }
        LeaveCriticalSection(&c->lock);
        return;
    }
    if (c->start_menu.open) {
        if (x >= sm_x && x < sm_x + LH_STARTMENU_W && y >= sm_y && y < sm_y + LH_STARTMENU_H) {
            int act = start_menu_mouse_click(&c->start_menu, x - sm_x, y - sm_y);
            c->overlay_dirty = 1;
            if (act == SM_ACT_RESCAN) need_rescan = 1;
            else if (act == SM_ACT_TOGGLE_SIDEBAR) { c->sidebar.visible = !c->sidebar.visible; c->cfg.sidebar_visible = c->sidebar.visible; c->sidebar.dirty = 1; lh_config_save(&c->cfg, plex_get_base_dir()); }
            else if (act == SM_ACT_SETTINGS)       { settings_panel_open(&c->settings, c->screen_w, c->screen_h); }
            else if (act == SM_ACT_LOGOFF_DIALOG)  { logoff_dialog_open(&c->logoff, c->screen_w, c->screen_h); }
            else if (act == SM_ACT_WINFS_SEARCH)   { winfs_search_open(&c->winfs, c->screen_w, c->screen_h); }
            LeaveCriticalSection(&c->lock);
            if (need_rescan) comp_rescan_windows(c);
            return;
        } else if (!(y >= ty && x < PLEX_START_W)) {
            start_menu_close(&c->start_menu);
            c->overlay_dirty = 1;
        }
    }

    /* 2. Taskbar hit test */
    if (y >= ty) {
        TaskBtnRect btns[LH_MAX_SPRITES];
        int nbtn, i;
        if (x < PLEX_START_W) {
            c->press_part = HOVER_START;
            c->press_id   = 0;
            start_menu_toggle(&c->start_menu);
            if (c->start_menu.open) lh_media_play_sound(LH_SND_MENU);
            c->overlay_dirty = 1;
            LeaveCriticalSection(&c->lock);
            return;
        }
        if (x >= c->screen_w - LH_TRAY_W_P4 && x < c->screen_w - LH_TRAY_W_P4 + 24) {
            lh_media_toggle_mute();
            c->cfg.sounds_enabled = !lh_media_is_muted();
            c->muted = lh_media_is_muted();
            c->tray.muted = c->muted;
            c->overlay_dirty = 1;
            LeaveCriticalSection(&c->lock);
            return;
        }
        nbtn = layout_taskbar_buttons(c, btns, LH_MAX_SPRITES);
        for (i = 0; i < nbtn; i++) {
            if (x >= btns[i].x && x < btns[i].x + btns[i].w) {
                Sprite *ts = &c->sprites[btns[i].idx];
                c->press_part = HOVER_TASKBTN;
                c->press_id   = ts->id;
                if (ts->minimized) {
                    ts->minimized = 0;
                    ts->z = ++c->next_z;
                    c->focus_id = ts->id;
                    if (c->anim_enabled) { ts->anim_mode = ANIM_OPEN; ts->anim_t = 0.0f; }
                    lh_media_play_sound(LH_SND_RESTORE);
                } else if (c->focus_id == ts->id) {
                    if (c->anim_enabled) { ts->anim_mode = ANIM_MINIMIZE; ts->anim_t = 0.0f; }
                    else ts->minimized = 1;
                    lh_media_play_sound(LH_SND_MINIMIZE);
                } else {
                    ts->z = ++c->next_z;
                    c->focus_id = ts->id;
                }
                mark_all_dirty_locked(c);
                c->overlay_dirty = 1;
                break;
            }
        }
        LeaveCriticalSection(&c->lock);
        return;
    }

    /* 3. Right-docked Sidebar click */
    if (c->sidebar.visible && x >= c->screen_w - LH_SIDEBAR_W) {
        int lx = x - (c->screen_w - LH_SIDEBAR_W);
        int sb_act = sidebar_mouse_click(&c->sidebar, lx, y, ty);
        if (sb_act == SB_ACT_OPEN_SEARCH) winfs_search_open(&c->winfs, c->screen_w, c->screen_h);
        LeaveCriticalSection(&c->lock);
        if (sb_act == SB_ACT_RESCAN) { lh_media_play_sound(LH_SND_DING); comp_rescan_windows(c); }
        return;
    }

    /* 4. Window sprite hit test */
    s = hit_sprite_locked(c, x, y, &part, &edge);
    if (!s) {
        desktop_mouse_down(&c->desktop, x, y, GetTickCount());
        LeaveCriticalSection(&c->lock);
        return;
    }

    s->z = ++c->next_z;
    if (c->focus_id != s->id) {
        c->focus_id = s->id;
        mark_all_dirty_locked(c);
        c->overlay_dirty = 1;
    }

    if (edge != RESIZE_NONE) {
        c->resizing    = 1;
        c->resize_edge = edge;
        c->resize_id   = s->id;
        c->r_orig_mx   = x;
        c->r_orig_my   = y;
        c->r_orig_l    = s->left;
        c->r_orig_t    = s->top;
        c->r_orig_dw   = sprite_disp_w(s);
        c->r_orig_dh   = sprite_disp_h(s);
        c->cur_cursor  = cursor_for_edge(edge);
    } else if (part == HOVER_CLOSE) {
        c->press_part = HOVER_CLOSE;
        c->press_id   = s->id;
        if (c->anim_enabled) { s->anim_mode = ANIM_CLOSE; s->anim_t = 0.0f; }
        else { s->closed_by_user = 1; if (c->focus_id == s->id) c->focus_id = 0; c->overlay_dirty = 1; }
        lh_media_play_sound(LH_SND_MINIMIZE);
    } else if (part == HOVER_MIN) {
        c->press_part = HOVER_MIN;
        c->press_id   = s->id;
        if (c->anim_enabled) { s->anim_mode = ANIM_MINIMIZE; s->anim_t = 0.0f; }
        else { s->minimized = 1; c->overlay_dirty = 1; }
        lh_media_play_sound(LH_SND_MINIMIZE);
    } else if (part == HOVER_MAX) {
        c->press_part = HOVER_MAX;
        c->press_id   = s->id;
        toggle_maximize(c, s);
    } else if (y - s->top < PLEX_CAPTION_H) {
        if (s->maximized) toggle_maximize(c, s);
        c->dragging    = 1;
        c->drag_id     = s->id;
        c->drag_dx     = x - s->left;
        c->drag_dy     = y - s->top;
        c->last_drag_x = x;
    } else {
        /* Real Win32 client area click -> forward WM_LBUTTONDOWN to target HWND! */
        forward_mouse_to_sprite(s, WM_LBUTTONDOWN, MK_LBUTTON, x, y);
    }
    LeaveCriticalSection(&c->lock);
}

void comp_mouse_move(Compositor *c, int x, int y)
{
    int ty = c->screen_h - PLEX_TASKBAR_H;
    int sm_x = 0, sm_y = ty - LH_STARTMENU_H;

    EnterCriticalSection(&c->lock);
    if (c->logoff.open)      { logoff_dialog_mouse_move(&c->logoff, x, y); c->cur_cursor = LH_CUR_ARROW; LeaveCriticalSection(&c->lock); return; }
    if (c->desktop.ctx.open) { desktop_mouse_move(&c->desktop, x, y); c->cur_cursor = LH_CUR_ARROW; LeaveCriticalSection(&c->lock); return; }
    if (c->winfs.open)       { winfs_search_mouse_move(&c->winfs, x, y); c->cur_cursor = LH_CUR_ARROW; LeaveCriticalSection(&c->lock); return; }
    if (c->settings.open)    { settings_panel_mouse_move(&c->settings, x, y); c->cur_cursor = LH_CUR_ARROW; LeaveCriticalSection(&c->lock); return; }
    if (c->desktop.dragging) { desktop_mouse_move(&c->desktop, x, y); c->cur_cursor = LH_CUR_ARROW; LeaveCriticalSection(&c->lock); return; }

    if (c->resizing) {
        Sprite *s = find_sprite_locked(c, c->resize_id);
        if (s) {
            int dx = x - c->r_orig_mx, dy = y - c->r_orig_my;
            int nl = c->r_orig_l, nt = c->r_orig_t;
            int ndw = c->r_orig_dw, ndh = c->r_orig_dh;
            if (c->resize_edge & RESIZE_R) ndw = c->r_orig_dw + dx;
            if (c->resize_edge & RESIZE_B) ndh = c->r_orig_dh + dy;
            if (c->resize_edge & RESIZE_L) {
                ndw = c->r_orig_dw - dx;
                if (ndw < 220) { dx = c->r_orig_dw - 220; ndw = 220; }
                nl = c->r_orig_l + dx;
            }
            if (c->resize_edge & RESIZE_T) {
                ndh = c->r_orig_dh - dy;
                if (ndh < 140) { dy = c->r_orig_dh - 140; ndh = 140; }
                nt = c->r_orig_t + dy;
            }
            if (ndw < 220) ndw = 220;
            if (ndh < 140) ndh = 140;
            s->left = nl; s->top = nt;
            s->dw = ndw;  s->dh = ndh;
            s->dirty = 1;
        }
        c->cur_cursor = cursor_for_edge(c->resize_edge);
        LeaveCriticalSection(&c->lock);
        return;
    }

    if (c->dragging) {
        Sprite *s = find_sprite_locked(c, c->drag_id);
        if (s) {
            int vx = x - c->last_drag_x;
            c->last_drag_x = x;
            s->drag_vx = (float)vx * 0.45f;
            s->left = x - c->drag_dx;
            s->top  = y - c->drag_dy;
            if (s->top < 0) s->top = 0;
            if (s->top > ty - PLEX_CAPTION_H) s->top = ty - PLEX_CAPTION_H;
        }
        c->cur_cursor = LH_CUR_ARROW;
        LeaveCriticalSection(&c->lock);
        return;
    }

    if (c->start_menu.open &&
        x >= sm_x && x < sm_x + LH_STARTMENU_W && y >= sm_y && y < sm_y + LH_STARTMENU_H) {
        start_menu_mouse_move(&c->start_menu, x - sm_x, y - sm_y);
        c->cur_cursor = LH_CUR_ARROW;
        LeaveCriticalSection(&c->lock);
        return;
    }

    if (c->sidebar.visible && y < ty && x >= c->screen_w - LH_SIDEBAR_W) {
        sidebar_mouse_move(&c->sidebar, x - (c->screen_w - LH_SIDEBAR_W), y, ty);
        c->cur_cursor = LH_CUR_ARROW;
        LeaveCriticalSection(&c->lock);
        return;
    }

    {
        int new_part = HOVER_NONE, edge = RESIZE_NONE;
        uint32_t new_id = 0;
        if (y >= ty) {
            if (x < PLEX_START_W) {
                new_part = HOVER_START;
            } else if (x >= c->screen_w - LH_TRAY_W_P4) {
                new_part = HOVER_TRAY;
            } else {
                TaskBtnRect btns[LH_MAX_SPRITES];
                int nbtn = layout_taskbar_buttons(c, btns, LH_MAX_SPRITES);
                int i;
                for (i = 0; i < nbtn; i++) {
                    if (x >= btns[i].x && x < btns[i].x + btns[i].w) {
                        new_part = HOVER_TASKBTN;
                        new_id   = btns[i].id;
                        break;
                    }
                }
            }
            c->cur_cursor = LH_CUR_ARROW;
        } else {
            Sprite *s = hit_sprite_locked(c, x, y, &new_part, &edge);
            if (s) {
                new_id = s->id;
                c->cur_cursor = (edge != RESIZE_NONE) ? cursor_for_edge(edge) : LH_CUR_ARROW;
                if (edge == RESIZE_NONE && new_part == HOVER_NONE &&
                    s->id == c->focus_id && y - s->top >= PLEX_CAPTION_H) {
                    forward_mouse_to_sprite(s, WM_MOUSEMOVE, 0, x, y);
                }
            } else {
                c->cur_cursor = LH_CUR_ARROW;
            }
        }
        if (new_part != c->hover_part || new_id != c->hover_id) {
            Sprite *old_s = c->hover_id ? find_sprite_locked(c, c->hover_id) : NULL;
            Sprite *new_s = new_id      ? find_sprite_locked(c, new_id)      : NULL;
            c->hover_part = new_part;
            c->hover_id   = new_id;
            if (old_s) old_s->dirty = 1;
            if (new_s) new_s->dirty = 1;
            c->overlay_dirty = 1;
        }
    }
    LeaveCriticalSection(&c->lock);
}

void comp_mouse_up(Compositor *c, int x, int y)
{
    HWND resize_hwnd = NULL;
    int new_dw = 0, new_dh = 0;

    EnterCriticalSection(&c->lock);
    if (c->desktop.dragging) {
        desktop_mouse_up(&c->desktop, x, y);
        LeaveCriticalSection(&c->lock);
        return;
    }
    if (c->resizing) {
        Sprite *s = find_sprite_locked(c, c->resize_id);
        if (s && s->kind == SPRITE_WINCAP && s->cap_hwnd && IsWindow(s->cap_hwnd)) {
            resize_hwnd = s->cap_hwnd;
            new_dw = sprite_disp_w(s);
            new_dh = sprite_disp_h(s);
            s->last_cap_ms = 0; /* trigger immediate recapture after reflow */
        }
        c->resizing = 0;
        c->resize_edge = RESIZE_NONE;
        c->resize_id = 0;
    } else if (!c->dragging && c->press_part == HOVER_NONE) {
        Sprite *s = c->focus_id ? find_sprite_locked(c, c->focus_id) : NULL;
        if (s && s->kind == SPRITE_WINCAP) {
            forward_mouse_to_sprite(s, WM_LBUTTONUP, 0, x, y);
        }
    }

    c->dragging = 0;
    if (c->press_part != HOVER_NONE) {
        Sprite *ps = c->press_id ? find_sprite_locked(c, c->press_id) : NULL;
        c->press_part = HOVER_NONE;
        c->press_id   = 0;
        if (ps) ps->dirty = 1;
        c->overlay_dirty = 1;
    }
    LeaveCriticalSection(&c->lock);

    if (resize_hwnd && new_dw >= 220 && new_dh >= 140) {
        SetWindowPos(resize_hwnd, NULL, 0, 0, new_dw, new_dh,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void comp_mouse_rdown(Compositor *c, int x, int y)
{
    Sprite *s;
    int part = HOVER_NONE, edge = RESIZE_NONE;
    int ty = c->screen_h - PLEX_TASKBAR_H;
    EnterCriticalSection(&c->lock);
    desktop_ctx_close(&c->desktop);
    if (y >= ty || (c->sidebar.visible && x >= c->screen_w - LH_SIDEBAR_W)) {
        LeaveCriticalSection(&c->lock);
        return;
    }
    s = hit_sprite_locked(c, x, y, &part, &edge);
    if (s && edge == RESIZE_NONE && part == HOVER_NONE && y - s->top >= PLEX_CAPTION_H) {
        s->z = ++c->next_z;
        c->focus_id = s->id;
        mark_all_dirty_locked(c);
        c->overlay_dirty = 1;
        forward_mouse_to_sprite(s, WM_RBUTTONDOWN, MK_RBUTTON, x, y);
    } else if (!s) {
        desktop_mouse_rdown(&c->desktop, x, y, c->screen_w, c->screen_h);
    }
    LeaveCriticalSection(&c->lock);
}

void comp_mouse_rup(Compositor *c, int x, int y)
{
    Sprite *s;
    EnterCriticalSection(&c->lock);
    s = c->focus_id ? find_sprite_locked(c, c->focus_id) : NULL;
    if (s) forward_mouse_to_sprite(s, WM_RBUTTONUP, 0, x, y);
    LeaveCriticalSection(&c->lock);
}

void comp_mouse_wheel(Compositor *c, int x, int y, WPARAM wp)
{
    Sprite *s;
    int part = HOVER_NONE, edge = RESIZE_NONE;
    EnterCriticalSection(&c->lock);
    s = hit_sprite_locked(c, x, y, &part, &edge);
    if (s && s->kind == SPRITE_WINCAP && s->cap_hwnd && IsWindow(s->cap_hwnd)) {
        PostMessageW(s->cap_hwnd, WM_MOUSEWHEEL, wp, MAKELPARAM(x, y));
    }
    LeaveCriticalSection(&c->lock);
}

void comp_forward_key(Compositor *c, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND target = NULL;
    EnterCriticalSection(&c->lock);
    if (!c->start_menu.open && c->focus_id) {
        Sprite *s = find_sprite_locked(c, c->focus_id);
        if (s && s->kind == SPRITE_WINCAP && !s->minimized && !s->closed_by_user &&
            s->cap_hwnd && IsWindow(s->cap_hwnd)) {
            target = s->cap_hwnd;
        }
    }
    LeaveCriticalSection(&c->lock);
    if (target) PostMessageW(target, msg, wp, lp);
}

int comp_on_char(Compositor *c, WPARAM ch)
{
    int handled = 0;
    EnterCriticalSection(&c->lock);
    if (c->winfs.open)           handled = winfs_search_on_char(&c->winfs, ch);
    else if (c->start_menu.open) handled = start_menu_on_char(&c->start_menu, ch);
    LeaveCriticalSection(&c->lock);
    return handled;
}

void comp_open_settings(Compositor *c)
{
    EnterCriticalSection(&c->lock);
    if (c->settings.open) settings_panel_close(&c->settings);
    else settings_panel_open(&c->settings, c->screen_w, c->screen_h);
    LeaveCriticalSection(&c->lock);
}

void comp_open_winfs(Compositor *c)
{
    EnterCriticalSection(&c->lock);
    if (c->winfs.open) winfs_search_close(&c->winfs);
    else winfs_search_open(&c->winfs, c->screen_w, c->screen_h);
    LeaveCriticalSection(&c->lock);
}

void comp_open_logoff(Compositor *c)
{
    EnterCriticalSection(&c->lock);
    logoff_dialog_open(&c->logoff, c->screen_w, c->screen_h);
    LeaveCriticalSection(&c->lock);
}

int comp_close_top_modal(Compositor *c)
{
    int closed = 0;
    EnterCriticalSection(&c->lock);
    if (c->logoff.open)           { logoff_dialog_close(&c->logoff); closed = 1; }
    else if (c->desktop.ctx.open) { desktop_ctx_close(&c->desktop); closed = 1; }
    else if (c->winfs.open)       { winfs_search_close(&c->winfs); closed = 1; }
    else if (c->settings.open)    { settings_panel_close(&c->settings); closed = 1; }
    else if (c->start_menu.open)  { start_menu_close(&c->start_menu); c->overlay_dirty = 1; closed = 1; }
    LeaveCriticalSection(&c->lock);
    return closed;
}

int comp_get_cursor(const Compositor *c) { return c->cur_cursor; }

void comp_cycle_focus(Compositor *c)
{
    int i, cur = -1;
    EnterCriticalSection(&c->lock);
    for (i = 0; i < LH_MAX_SPRITES; i++)
        if (c->sprites[i].used && c->sprites[i].id == c->focus_id) { cur = i; break; }
    for (i = 1; i <= LH_MAX_SPRITES; i++) {
        int idx = (cur + i) % LH_MAX_SPRITES;
        Sprite *s = &c->sprites[idx];
        if (s->used && s->visible && !s->closed_by_user) {
            s->minimized = 0;
            s->z = ++c->next_z;
            c->focus_id = s->id;
            mark_all_dirty_locked(c);
            c->overlay_dirty = 1;
            break;
        }
    }
    LeaveCriticalSection(&c->lock);
}

void comp_adjust_alpha(Compositor *c, int delta)
{
    Sprite *s;
    EnterCriticalSection(&c->lock);
    s = find_sprite_locked(c, c->focus_id);
    if (s) {
        int a = (int)s->alpha + delta;
        if (a < 48) a = 48;
        if (a > 255) a = 255;
        s->alpha = (uint32_t)a;
    }
    LeaveCriticalSection(&c->lock);
}

void comp_toggle_hud(Compositor *c)
{
    EnterCriticalSection(&c->lock);
    c->show_hud = !c->show_hud;
    c->overlay_dirty = 1;
    LeaveCriticalSection(&c->lock);
}

void comp_toggle_sidebar(Compositor *c)
{
    EnterCriticalSection(&c->lock);
    c->sidebar.visible = !c->sidebar.visible;
    c->sidebar.dirty = 1;
    c->overlay_dirty = 1;
    LeaveCriticalSection(&c->lock);
}

void comp_toggle_anim(Compositor *c)
{
    EnterCriticalSection(&c->lock);
    c->anim_enabled = !c->anim_enabled;
    c->overlay_dirty = 1;
    LeaveCriticalSection(&c->lock);
}

void comp_toggle_start_menu(Compositor *c)
{
    EnterCriticalSection(&c->lock);
    start_menu_toggle(&c->start_menu);
    if (c->start_menu.open) lh_media_play_sound(LH_SND_MENU);
    c->overlay_dirty = 1;
    LeaveCriticalSection(&c->lock);
}

int comp_sprite_count(Compositor *c)
{
    int i, n = 0;
    EnterCriticalSection(&c->lock);
    for (i = 0; i < LH_MAX_SPRITES; i++)
        if (c->sprites[i].used && c->sprites[i].visible && !c->sprites[i].closed_by_user) n++;
    LeaveCriticalSection(&c->lock);
    return n;
}

int comp_build_layers(Compositor *c, LhLayer *out, int max_out)
{
    Sprite *vis[LH_MAX_SPRITES];
    int n = 0, i, j, k = 0;
    DWORD now = GetTickCount();
    int ty = c->screen_h - PLEX_TASKBAR_H;

    EnterCriticalSection(&c->lock);

    /* Layer 0: Authentic Longhorn 4011 Bliss.bmp wallpaper */
    if (c->wallpaper && k < max_out) {
        out[k].px     = c->wallpaper;
        out[k].w      = c->screen_w;
        out[k].h      = c->screen_h;
        out[k].x      = 0;
        out[k].y      = 0;
        out[k].alpha  = 255;
        out[k].key    = 0xFFFFFFFCu;
        out[k].gen    = c->wallpaper_gen;
        out[k].scale  = 1.0f;
        out[k].tilt_x = 0.0f;
        k++;
    }

    /* Layer 1: Authentic Longhorn 4011 RSF1 Right-Docked Sidebar (behind floating windows or over wallpaper) */
    if (c->desktop.visible && k < max_out - 8) {
        desktop_render(&c->desktop, c->screen_w, c->screen_h);
        if (c->desktop.buf) {
            out[k].px = c->desktop.buf; out[k].w = c->desktop.buf_w; out[k].h = c->desktop.buf_h;
            out[k].x = 0; out[k].y = 0; out[k].alpha = 255;
            out[k].key = 0xFFFFFFFBu; out[k].gen = c->desktop.gen;
            out[k].scale = 1.0f; out[k].tilt_x = 0.0f; k++;
        }
    }

    if (c->sidebar.visible && ty > 0 && k < max_out - 2) {
        sidebar_render(&c->sidebar, ty, now, &c->cfg);
        if (c->sidebar.buf) {
            out[k].px     = c->sidebar.buf;
            out[k].w      = LH_SIDEBAR_W;
            out[k].h      = c->sidebar.buf_h;
            out[k].x      = c->screen_w - LH_SIDEBAR_W;
            out[k].y      = 0;
            out[k].alpha  = 255;
            out[k].key    = 0xFFFFFFFDu;
            out[k].gen    = c->sidebar.gen;
            out[k].scale  = 1.0f;
            out[k].tilt_x = 0.0f;
            k++;
        }
    }

    /* Window sprites sorted back-to-front by Z */
    for (i = 0; i < LH_MAX_SPRITES; i++) {
        Sprite *s = &c->sprites[i];
        if (!s->used || !s->visible || s->minimized || s->closed_by_user) continue;
        if (s->dirty || !s->image) rebuild_sprite_image(c, s);
        if (s->image) vis[n++] = s;
    }
    for (i = 1; i < n; i++) {
        Sprite *key = vis[i];
        j = i - 1;
        while (j >= 0 && vis[j]->z > key->z) { vis[j + 1] = vis[j]; j--; }
        vis[j + 1] = key;
    }
    for (i = 0; i < n && k < max_out - 2; i++) {
        float sc = 1.0f;
        uint32_t alpha = vis[i]->alpha;
        if (c->anim_enabled && vis[i]->anim_mode != ANIM_NONE) {
            float t = vis[i]->anim_t;
            if (vis[i]->anim_mode == ANIM_OPEN) {
                float e = 1.0f - (1.0f - t) * (1.0f - t); /* ease-out */
                sc = 0.94f + 0.06f * e;
                alpha = (uint32_t)((float)alpha * e);
            } else {
                float e = t * t; /* ease-in */
                sc = 1.0f - 0.08f * e;
                alpha = (uint32_t)((float)alpha * (1.0f - e));
            }
        }
        out[k].px     = vis[i]->image;
        out[k].w      = vis[i]->iw;
        out[k].h      = vis[i]->ih;
        out[k].x      = vis[i]->left;
        out[k].y      = vis[i]->top;
        out[k].alpha  = alpha;
        out[k].key    = vis[i]->id;
        out[k].gen    = vis[i]->gen;
        out[k].scale  = sc;
        out[k].tilt_x = c->anim_enabled ? vis[i]->tilt_x : 0.0f;
        k++;
    }

    /* Overlay layer: Authentic Plex taskbar + Start + live clock + HUD */
    if (c->overlay_dirty || (now - c->last_overlay_ms) >= 500u) {
        rebuild_overlay(c);
        c->last_overlay_ms = now;
    }
    if (c->overlay && k < max_out - 1) {
        out[k].px     = c->overlay;
        out[k].w      = c->screen_w;
        out[k].h      = c->screen_h;
        out[k].x      = 0;
        out[k].y      = 0;
        out[k].alpha  = 255;
        out[k].key    = 0xFFFFFFFEu;
        out[k].gen    = c->overlay_gen;
        out[k].scale  = 1.0f;
        out[k].tilt_x = 0.0f;
        k++;
    }

    if (c->start_menu.open && k < max_out) {
        start_menu_render(&c->start_menu);
        if (c->start_menu.buf) {
            out[k].px = c->start_menu.buf; out[k].w = LH_STARTMENU_W; out[k].h = LH_STARTMENU_H;
            out[k].x = 0; out[k].y = ty - LH_STARTMENU_H; out[k].alpha = 255;
            out[k].key = 0xFFFFFFFAu; out[k].gen = c->start_menu.gen; out[k].scale = 1.0f; out[k].tilt_x = 0.0f; k++;
        }
    }
    if (c->settings.open && k < max_out) {
        settings_panel_render(&c->settings, &c->cfg);
        if (c->settings.buf) {
            out[k].px = c->settings.buf; out[k].w = LH_SETWIN_W; out[k].h = LH_SETWIN_H;
            out[k].x = c->settings.x; out[k].y = c->settings.y; out[k].alpha = 255;
            out[k].key = 0xFFFFFFF9u; out[k].gen = c->settings.gen; out[k].scale = 1.0f; out[k].tilt_x = 0.0f; k++;
        }
    }
    if (c->winfs.open && k < max_out) {
        winfs_search_render(&c->winfs);
        if (c->winfs.buf) {
            out[k].px = c->winfs.buf; out[k].w = LH_WINFS_W; out[k].h = LH_WINFS_H;
            out[k].x = c->winfs.x; out[k].y = c->winfs.y; out[k].alpha = 255;
            out[k].key = 0xFFFFFFF8u; out[k].gen = c->winfs.gen; out[k].scale = 1.0f; out[k].tilt_x = 0.0f; k++;
        }
    }
    if (c->desktop.ctx.open && k < max_out) {
        desktop_ctx_render(&c->desktop);
        if (c->desktop.ctx.buf) {
            out[k].px = c->desktop.ctx.buf; out[k].w = c->desktop.ctx.w; out[k].h = c->desktop.ctx.h;
            out[k].x = c->desktop.ctx.x; out[k].y = c->desktop.ctx.y; out[k].alpha = 255;
            out[k].key = 0xFFFFFFF7u; out[k].gen = c->desktop.ctx.gen; out[k].scale = 1.0f; out[k].tilt_x = 0.0f; k++;
        }
    }
    if (c->logoff.open && k < max_out) {
        logoff_dialog_render(&c->logoff);
        if (c->logoff.buf) {
            out[k].px = c->logoff.buf; out[k].w = LH_LOGOFF_W; out[k].h = LH_LOGOFF_H;
            out[k].x = c->logoff.x; out[k].y = c->logoff.y; out[k].alpha = 255;
            out[k].key = 0xFFFFFFF6u; out[k].gen = c->logoff.gen; out[k].scale = 1.0f; out[k].tilt_x = 0.0f; k++;
        }
    }

    LeaveCriticalSection(&c->lock);
    return k;
}

void comp_raster_layers(uint32_t *dst, int dw, int dh, const LhLayer *layers, int n, uint32_t bg)
{
    int i, y, x;
    uint32_t bg_px = 0xFF000000u | (bg & 0x00FFFFFFu);
    if (n == 0 || layers[0].w != dw || layers[0].h != dh || layers[0].x != 0 || layers[0].y != 0 || layers[0].alpha != 255) {
        for (i = 0; i < dw * dh; i++) dst[i] = bg_px;
    }
    for (i = 0; i < n; i++) {
        const LhLayer *L = &layers[i];
        int x0, y0, x1, y1;
        if (!L->px || L->w <= 0 || L->h <= 0 || L->alpha == 0) continue;
        x0 = L->x < 0 ? 0 : L->x;
        y0 = L->y < 0 ? 0 : L->y;
        x1 = L->x + L->w; if (x1 > dw) x1 = dw;
        y1 = L->y + L->h; if (y1 > dh) y1 = dh;
        if (x0 >= x1 || y0 >= y1) continue;

        if (i == 0 && L->alpha == 255 && x0 == 0 && y0 == 0 && x1 == dw && y1 == dh && L->x == 0 && L->y == 0) {
            memcpy(dst, L->px, (size_t)dw * (size_t)dh * 4);
            continue;
        }

        for (y = y0; y < y1; y++) {
            const uint32_t *sr = L->px + (y - L->y) * L->w - L->x;
            uint32_t *dr = dst + y * dw;
            for (x = x0; x < x1; x++) {
                uint32_t s = sr[x];
                uint32_t sa = ((s >> 24) * L->alpha + 127) / 255;
                if (sa == 0) continue;
                if (sa == 255) { dr[x] = 0xFF000000u | (s & 0x00FFFFFFu); continue; }
                {
                    uint32_t d = dr[x], ia = 255 - sa;
                    uint32_t r = (((s >> 16) & 255) * sa + ((d >> 16) & 255) * ia + 127) / 255;
                    uint32_t g = (((s >>  8) & 255) * sa + ((d >>  8) & 255) * ia + 127) / 255;
                    uint32_t b = (( s        & 255) * sa + ( d        & 255) * ia + 127) / 255;
                    dr[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
                }
            }
        }
    }
}
