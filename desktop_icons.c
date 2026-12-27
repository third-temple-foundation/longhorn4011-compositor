/* desktop_icons.c - Real Windows Desktop Icons + Authentic Plex Menu.POPUP* Context Menu. */
#include "desktop_icons.h"
#include "plex_chrome.h"
#include "text_gdi.h"
#include "lh_media.h"
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void extract_hicon_32(HICON hicon, uint32_t out[32 * 32], int *ok)
{
    BITMAPINFO bi;
    HDC hdc, mem;
    HBITMAP hbm, old;
    void *bits = NULL;
    uint32_t *px;
    int i, any_alpha = 0;
    *ok = 0;
    if (!hicon) return;

    hdc = GetDC(NULL);
    mem = CreateCompatibleDC(hdc);
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 32;
    bi.bmiHeader.biHeight = -32;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    hbm = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (hbm && bits) {
        old = (HBITMAP)SelectObject(mem, hbm);
        memset(bits, 0, 32 * 32 * 4);
        DrawIconEx(mem, 0, 0, hicon, 32, 32, 0, NULL, DI_NORMAL);
        px = (uint32_t *)bits;
        for (i = 0; i < 32 * 32; i++) {
            if ((px[i] >> 24) != 0) { any_alpha = 1; break; }
        }
        if (any_alpha) {
            memcpy(out, px, 32 * 32 * 4);
            *ok = 1;
        } else {
            /* Recover binary mask via black/white draw */
            uint32_t on_blk[32 * 32];
            memcpy(on_blk, px, sizeof(on_blk));
            memset(bits, 0xFF, 32 * 32 * 4);
            DrawIconEx(mem, 0, 0, hicon, 32, 32, 0, NULL, DI_NORMAL);
            for (i = 0; i < 32 * 32; i++) {
                uint32_t b = on_blk[i] & 0x00FFFFFFu;
                uint32_t w = px[i] & 0x00FFFFFFu;
                if (b == 0 && w == 0x00FFFFFFu) out[i] = 0;
                else out[i] = 0xFF000000u | b;
            }
            *ok = 1;
        }
        SelectObject(mem, old);
        DeleteObject(hbm);
    }
    DeleteDC(mem);
    ReleaseDC(NULL, hdc);
}

static int query_recycle_full(void)
{
    SHQUERYRBINFO q;
    memset(&q, 0, sizeof(q));
    q.cbSize = sizeof(q);
    if (SHQueryRecycleBinW(NULL, &q) == S_OK && q.i64NumItems > 0)
        return 1;
    return 0;
}

static void add_system_icon(LhDesktop *d, int kind, const wchar_t *label, const wchar_t *path, int sh_id)
{
    DesktopIcon *ic;
    if (d->count >= LH_MAX_DESKTOP_ICONS) return;
    ic = &d->icons[d->count++];
    memset(ic, 0, sizeof(*ic));
    ic->kind = kind;
    wcsncpy(ic->label, label, 63);
    wcsncpy(ic->path, path, MAX_PATH - 1);
    ic->shell_icon_id = sh_id;
}

static void scan_desktop_folder(LhDesktop *d, const wchar_t *dir)
{
    wchar_t pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE hf;

    if (!dir || !dir[0]) return;
    _snwprintf(pat, MAX_PATH - 1, L"%ls\\*", dir);
    pat[MAX_PATH - 1] = 0;

    hf = FindFirstFileW(pat, &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    do {
        DesktopIcon *ic;
        SHFILEINFOW sfi;
        if (d->count >= LH_MAX_DESKTOP_ICONS) break;
        if (fd.cFileName[0] == L'.') continue;
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        if (_wcsicmp(fd.cFileName, L"desktop.ini") == 0) continue;

        ic = &d->icons[d->count++];
        memset(ic, 0, sizeof(*ic));
        ic->kind = DICON_FILE;
        ic->is_dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        ic->shell_icon_id = ic->is_dir ? LH_ICON_FOLDER : LH_ICON_DOCUMENT;

        /* Strip .lnk extension for display label */
        wcsncpy(ic->label, fd.cFileName, 63);
        {
            size_t len = wcslen(ic->label);
            if (len > 4 && _wcsicmp(ic->label + len - 4, L".lnk") == 0)
                ic->label[len - 4] = 0;
        }
        _snwprintf(ic->path, MAX_PATH - 1, L"%ls\\%ls", dir, fd.cFileName);
        ic->path[MAX_PATH - 1] = 0;

        memset(&sfi, 0, sizeof(sfi));
        if (SHGetFileInfoW(ic->path, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
            extract_hicon_32(sfi.hIcon, ic->icon32, &ic->has_custom_icon);
            DestroyIcon(sfi.hIcon);
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
}

static void layout_icons(LhDesktop *d, int screen_w, int screen_h)
{
    int cell_w = d->icon_px + 34;
    int cell_h = d->icon_px + 34;
    int max_y = screen_h - 42 - cell_h;
    int x = 14, y = 42, i;
    (void)screen_w;
    if (max_y < cell_h) max_y = cell_h;

    for (i = 0; i < d->count; i++) {
        d->icons[i].x = x;
        d->icons[i].y = y;
        y += cell_h;
        if (y > max_y) {
            y = 42;
            x += cell_w;
        }
    }
}

void desktop_init(LhDesktop *d, int screen_w, int screen_h, int icon_px)
{
    memset(d, 0, sizeof(*d));
    d->selected = -1;
    d->drag_idx = -1;
    d->last_click_idx = -1;
    d->icon_px = (icon_px == 32 || icon_px == 64) ? icon_px : 48;
    d->visible = 1;
    d->ctx.hover = -1;
    d->ctx.target_icon = -1;
    desktop_refresh(d, screen_w, screen_h);
}

void desktop_shutdown(LhDesktop *d)
{
    free(d->buf); d->buf = NULL;
    free(d->ctx.buf); d->ctx.buf = NULL;
}

void desktop_refresh(LhDesktop *d, int screen_w, int screen_h)
{
    wchar_t dir[MAX_PATH], docs[MAX_PATH], pub[MAX_PATH];
    d->count = 0;
    d->selected = -1;
    d->recycle_full = query_recycle_full();

    add_system_icon(d, DICON_COMPUTER, L"My Computer", L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", LH_ICON_COMPUTER);

    if (GetEnvironmentVariableW(L"USERPROFILE", dir, MAX_PATH) > 0) {
        _snwprintf(docs, MAX_PATH - 1, L"%ls\\Documents", dir);
        docs[MAX_PATH - 1] = 0;
        add_system_icon(d, DICON_DOCUMENTS, L"My Documents", docs, LH_ICON_DOCUMENTS);
    }
    add_system_icon(d, DICON_RECYCLE, L"Recycle Bin", L"::{645FF040-5081-101B-9F08-00AA002F954E}",
                    d->recycle_full ? LH_ICON_RECYCLE_FULL : LH_ICON_RECYCLE_EMPTY);
    add_system_icon(d, DICON_CONTROLPANEL, L"Control Panel", L"control.exe", LH_ICON_CONTROL_PANEL);

    if (GetEnvironmentVariableW(L"USERPROFILE", dir, MAX_PATH) > 0) {
        wchar_t udesk[MAX_PATH];
        _snwprintf(udesk, MAX_PATH - 1, L"%ls\\Desktop", dir);
        udesk[MAX_PATH - 1] = 0;
        scan_desktop_folder(d, udesk);
    }
    if (GetEnvironmentVariableW(L"PUBLIC", pub, MAX_PATH) > 0) {
        wchar_t pdesk[MAX_PATH];
        _snwprintf(pdesk, MAX_PATH - 1, L"%ls\\Desktop", pub);
        pdesk[MAX_PATH - 1] = 0;
        scan_desktop_folder(d, pdesk);
    }

    layout_icons(d, screen_w, screen_h);
    d->dirty = 1;
}

void desktop_set_icon_size(LhDesktop *d, int icon_px, int screen_w, int screen_h)
{
    d->icon_px = (icon_px == 32 || icon_px == 64) ? icon_px : 48;
    layout_icons(d, screen_w, screen_h);
    d->dirty = 1;
}

static void blend_rect(uint32_t *dst, int dw, int dh, int x, int y, int w, int h, uint32_t bgra)
{
    int ix, iy;
    uint32_t sa = bgra >> 24, ia = 255 - sa;
    uint32_t sr = (bgra >> 16) & 255, sg = (bgra >> 8) & 255, sb = bgra & 255;
    for (iy = y; iy < y + h; iy++) {
        if (iy < 0 || iy >= dh) continue;
        for (ix = x; ix < x + w; ix++) {
            uint32_t s, dr, dg, db, da, oa;
            if (ix < 0 || ix >= dw) continue;
            s = dst[iy * dw + ix];
            da = s >> 24;
            dr = (s >> 16) & 255; dg = (s >> 8) & 255; db = s & 255;
            oa = sa + ((da * ia + 127) / 255);
            if (oa > 255) oa = 255;
            dst[iy * dw + ix] = (oa << 24) |
                (((sr * sa + dr * ia + 127) / 255) << 16) |
                (((sg * sa + dg * ia + 127) / 255) << 8) |
                ((sb * sa + db * ia + 127) / 255);
        }
    }
}

void desktop_render(LhDesktop *d, int screen_w, int screen_h)
{
    int i, cell_w, cell_h;
    if (!d->visible || screen_w <= 0 || screen_h <= 0) return;
    if (d->buf_w != screen_w || d->buf_h != screen_h) {
        free(d->buf);
        d->buf = (uint32_t *)malloc((size_t)screen_w * (size_t)screen_h * 4);
        d->buf_w = screen_w;
        d->buf_h = screen_h;
        d->dirty = 1;
    }
    if (!d->buf || !d->dirty) return;
    memset(d->buf, 0, (size_t)screen_w * (size_t)screen_h * 4);

    cell_w = d->icon_px + 30;
    cell_h = d->icon_px + 28;
    for (i = 0; i < d->count; i++) {
        const DesktopIcon *ic = &d->icons[i];
        int ix = ic->x + (cell_w - d->icon_px) / 2;
        int iy = ic->y + 4;

        if (i == d->selected) {
            blend_rect(d->buf, screen_w, screen_h, ic->x, ic->y, cell_w, cell_h, 0x883366CCu);
            blend_rect(d->buf, screen_w, screen_h, ic->x, ic->y, cell_w, 1, 0xCC99CCFFu);
            blend_rect(d->buf, screen_w, screen_h, ic->x, ic->y + cell_h - 1, cell_w, 1, 0xCC99CCFFu);
            blend_rect(d->buf, screen_w, screen_h, ic->x, ic->y, 1, cell_h, 0xCC99CCFFu);
            blend_rect(d->buf, screen_w, screen_h, ic->x + cell_w - 1, ic->y, 1, cell_h, 0xCC99CCFFu);
        }

        if (ic->has_custom_icon) {
            plex_blit_bgra_scaled(d->buf, screen_w, screen_h, ic->icon32, 32, 32,
                                  ix, iy, d->icon_px, d->icon_px);
        } else {
            plex_blit_shell_icon(d->buf, screen_w, screen_h, ic->shell_icon_id,
                                 ix, iy, d->icon_px);
        }

        text_gdi_draw_w(d->buf, screen_w, screen_h,
                        ic->x - 4, iy + d->icon_px + 3, cell_w + 8, 18,
                        ic->label, PLEX_FONT_TASKBAR, 0xFFFFFFu, 1, 1, 1, 0x0A1530u);
    }

    d->gen++;
    d->dirty = 0;
}

static int hit_icon(const LhDesktop *d, int x, int y)
{
    int cell_w = d->icon_px + 30;
    int cell_h = d->icon_px + 28;
    int i;
    for (i = d->count - 1; i >= 0; i--) {
        const DesktopIcon *ic = &d->icons[i];
        if (x >= ic->x && x < ic->x + cell_w && y >= ic->y && y < ic->y + cell_h)
            return i;
    }
    return -1;
}

static void launch_icon(const DesktopIcon *ic)
{
    if (!ic) return;
    lh_media_play_sound(LH_SND_MENU);
    if (ic->kind == DICON_COMPUTER || ic->kind == DICON_RECYCLE) {
        ShellExecuteW(NULL, L"open", L"explorer.exe", ic->path, NULL, SW_SHOWNORMAL);
    } else if (ic->kind == DICON_CONTROLPANEL) {
        ShellExecuteW(NULL, L"open", L"control.exe", NULL, NULL, SW_SHOWNORMAL);
    } else {
        ShellExecuteW(NULL, L"open", ic->path, NULL, NULL, SW_SHOWNORMAL);
    }
}

int desktop_mouse_down(LhDesktop *d, int x, int y, DWORD now_ms)
{
    int idx;
    if (!d->visible) return 0;
    idx = hit_icon(d, x, y);
    if (idx < 0) {
        if (d->selected != -1) { d->selected = -1; d->dirty = 1; }
        return 0;
    }
    if (idx == d->last_click_idx && (now_ms - d->last_click_ms) < 450) {
        launch_icon(&d->icons[idx]);
        d->last_click_idx = -1;
        d->dragging = 0;
        return 1;
    }
    d->selected = idx;
    d->last_click_idx = idx;
    d->last_click_ms = now_ms;
    d->dragging = 1;
    d->drag_idx = idx;
    d->drag_dx = x - d->icons[idx].x;
    d->drag_dy = y - d->icons[idx].y;
    d->dirty = 1;
    return 1;
}

int desktop_mouse_move(LhDesktop *d, int x, int y)
{
    if (d->ctx.open) {
        int lx = x - d->ctx.x;
        int ly = y - d->ctx.y;
        int nh = -1;
        if (lx >= 4 && lx < d->ctx.w - 4 && ly >= 4 && ly < d->ctx.h - 4) {
            int cy = 4, i;
            for (i = 0; i < d->ctx.count; i++) {
                int ih = d->ctx.is_sep[i] ? 7 : 22;
                if (!d->ctx.is_sep[i] && ly >= cy && ly < cy + ih) { nh = i; break; }
                cy += ih;
            }
        }
        if (nh != d->ctx.hover) { d->ctx.hover = nh; d->ctx.dirty = 1; }
        return 1;
    }
    if (d->dragging && d->drag_idx >= 0 && d->drag_idx < d->count) {
        d->icons[d->drag_idx].x = x - d->drag_dx;
        d->icons[d->drag_idx].y = y - d->drag_dy;
        d->dirty = 1;
        return 1;
    }
    return 0;
}

int desktop_mouse_up(LhDesktop *d, int x, int y)
{
    (void)x; (void)y;
    if (d->dragging && d->drag_idx >= 0 && d->drag_idx < d->count) {
        /* Gentle 16px grid snap */
        int gx = ((d->icons[d->drag_idx].x + 8) / 16) * 16;
        int gy = ((d->icons[d->drag_idx].y + 8) / 16) * 16;
        if (gx < 8) gx = 8;
        if (gy < 8) gy = 8;
        d->icons[d->drag_idx].x = gx;
        d->icons[d->drag_idx].y = gy;
        d->dragging = 0;
        d->drag_idx = -1;
        d->dirty = 1;
        return 1;
    }
    return 0;
}

static void ctx_add(LhContextMenu *m, const char *label, int action, int sep)
{
    if (m->count >= LH_CTX_MAX_ITEMS) return;
    m->labels[m->count] = label;
    m->actions[m->count] = action;
    m->is_sep[m->count] = sep;
    m->count++;
}

void desktop_mouse_rdown(LhDesktop *d, int x, int y, int screen_w, int screen_h)
{
    LhContextMenu *m = &d->ctx;
    int idx = d->visible ? hit_icon(d, x, y) : -1;
    int i, h = 8;

    m->count = 0;
    m->hover = -1;
    m->target_icon = idx;
    if (idx >= 0) {
        d->selected = idx;
        d->dirty = 1;
        ctx_add(m, "Open", DCTX_OPEN_ITEM, 0);
        if (d->icons[idx].kind == DICON_RECYCLE) {
            ctx_add(m, NULL, 0, 1);
            ctx_add(m, "Empty Recycle Bin", DCTX_EMPTY_RECYCLE, 0);
        } else if (d->icons[idx].kind == DICON_FILE) {
            ctx_add(m, "Open Folder in Explorer", DCTX_OPEN_PARENT, 0);
        }
        ctx_add(m, NULL, 0, 1);
        ctx_add(m, "Refresh Desktop", DCTX_REFRESH, 0);
    } else {
        ctx_add(m, "Refresh Desktop", DCTX_REFRESH, 0);
        ctx_add(m, "New Folder on Desktop", DCTX_NEW_FOLDER, 0);
        ctx_add(m, NULL, 0, 1);
        ctx_add(m, "Open PowerShell Here", DCTX_POWERSHELL, 0);
        ctx_add(m, "WinFS Local Search (Ctrl+F)", DCTX_WINFS_SEARCH, 0);
        ctx_add(m, "Toggle Sidebar (F5)", DCTX_TOGGLE_SB, 0);
        ctx_add(m, NULL, 0, 1);
        ctx_add(m, "Display Properties (F2)...", DCTX_SETTINGS, 0);
    }

    for (i = 0; i < m->count; i++) h += m->is_sep[i] ? 7 : 22;
    m->w = 210;
    m->h = h;
    m->x = x;
    m->y = y;
    if (m->x + m->w > screen_w - 4) m->x = screen_w - m->w - 4;
    if (m->y + m->h > screen_h - 36) m->y = screen_h - 36 - m->h;
    if (m->x < 4) m->x = 4;
    if (m->y < 4) m->y = 4;
    m->open = 1;
    m->dirty = 1;
    lh_media_play_sound(LH_SND_MENU);
}

void desktop_ctx_render(LhDesktop *d)
{
    LhContextMenu *m = &d->ctx;
    int cy, i;
    if (!m->open || m->w <= 0 || m->h <= 0) return;
    if (m->buf_w != m->w || m->buf_h != m->h) {
        free(m->buf);
        m->buf = (uint32_t *)malloc((size_t)m->w * (size_t)m->h * 4);
        m->buf_w = m->w;
        m->buf_h = m->h;
        m->dirty = 1;
    }
    if (!m->buf || !m->dirty) return;

    /* Authentic plex.msstyles Menu.POPUPBACKGROUND (276) + Menu.POPUPBORDERS (277) */
    plex_blit_9slice(m->buf, m->w, m->h, PLEX_ASSET_MENU_BG, 0, 0, 0, m->w, m->h);
    plex_blit_9slice(m->buf, m->w, m->h, PLEX_ASSET_MENU_BORDER, 0, 0, 0, m->w, m->h);

    cy = 4;
    for (i = 0; i < m->count; i++) {
        if (m->is_sep[i]) {
            plex_blit_9slice(m->buf, m->w, m->h, PLEX_ASSET_MENU_SEP, 0, 8, cy + 2, m->w - 16, 2);
            cy += 7;
        } else {
            if (i == m->hover) {
                /* Menu.POPUPITEM (278) state 1 = HOT */
                plex_blit_9slice(m->buf, m->w, m->h, PLEX_ASSET_MENU_ITEM, 1, 4, cy, m->w - 8, 22);
            }
            text_gdi_draw_a(m->buf, m->w, m->h, 14, cy + 4, m->w - 24, 16,
                            m->labels[i], PLEX_FONT_TASKBAR, (i == m->hover) ? 0xFFFFFFu : 0x102448u, 0, 0, 0, 0);
            cy += 22;
        }
    }

    m->gen++;
    m->dirty = 0;
}

int desktop_ctx_click(LhDesktop *d, int x, int y)
{
    LhContextMenu *m = &d->ctx;
    int lx, ly, cy, i, act = DCTX_NONE;
    if (!m->open) return DCTX_NONE;
    lx = x - m->x;
    ly = y - m->y;
    m->open = 0;
    if (lx < 0 || lx >= m->w || ly < 0 || ly >= m->h) return DCTX_NONE;

    cy = 4;
    for (i = 0; i < m->count; i++) {
        int ih = m->is_sep[i] ? 7 : 22;
        if (!m->is_sep[i] && ly >= cy && ly < cy + ih) {
            act = m->actions[i];
            break;
        }
        cy += ih;
    }

    if (act == DCTX_OPEN_ITEM && m->target_icon >= 0 && m->target_icon < d->count) {
        launch_icon(&d->icons[m->target_icon]);
        return DCTX_NONE;
    }
    if (act == DCTX_OPEN_PARENT && m->target_icon >= 0 && m->target_icon < d->count) {
        wchar_t arg[MAX_PATH + 16];
        _snwprintf(arg, MAX_PATH + 15, L"/select,\"%ls\"", d->icons[m->target_icon].path);
        arg[MAX_PATH + 15] = 0;
        ShellExecuteW(NULL, L"open", L"explorer.exe", arg, NULL, SW_SHOWNORMAL);
        return DCTX_NONE;
    }
    if (act == DCTX_EMPTY_RECYCLE) {
        SHEmptyRecycleBinW(NULL, NULL, 0);
        return DCTX_REFRESH;
    }
    if (act == DCTX_NEW_FOLDER) {
        wchar_t uprof[MAX_PATH], nf[MAX_PATH];
        if (GetEnvironmentVariableW(L"USERPROFILE", uprof, MAX_PATH) > 0) {
            int k;
            for (k = 1; k < 100; k++) {
                if (k == 1) _snwprintf(nf, MAX_PATH - 1, L"%ls\\Desktop\\New Folder", uprof);
                else _snwprintf(nf, MAX_PATH - 1, L"%ls\\Desktop\\New Folder (%d)", uprof, k);
                nf[MAX_PATH - 1] = 0;
                if (CreateDirectoryW(nf, NULL)) break;
            }
        }
        return DCTX_REFRESH;
    }
    return act;
}

void desktop_ctx_close(LhDesktop *d)
{
    d->ctx.open = 0;
}
