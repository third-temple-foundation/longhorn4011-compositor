/* start_menu.c - Phase 4 Full Authentic Longhorn 4011 Plex Start Menu. */
#include "start_menu.h"
#include "plex_chrome.h"
#include "text_gdi.h"
#include "lh_media.h"
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void scan_start_dir(LhStartMenu *sm, const wchar_t *dir, int depth)
{
    wchar_t pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE hf;

    if (depth > 2 || sm->prog_count >= LH_SM_MAX_PROGS) return;
    _snwprintf(pat, MAX_PATH - 1, L"%ls\\*", dir);
    pat[MAX_PATH - 1] = 0;

    hf = FindFirstFileW(pat, &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    do {
        wchar_t full[MAX_PATH];
        if (sm->prog_count >= LH_SM_MAX_PROGS) break;
        if (fd.cFileName[0] == L'.') continue;
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        _snwprintf(full, MAX_PATH - 1, L"%ls\\%ls", dir, fd.cFileName);
        full[MAX_PATH - 1] = 0;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            scan_start_dir(sm, full, depth + 1);
        } else {
            size_t len = wcslen(fd.cFileName);
            if (len > 4 && (_wcsicmp(fd.cFileName + len - 4, L".lnk") == 0 ||
                            _wcsicmp(fd.cFileName + len - 4, L".exe") == 0)) {
                StartProgEntry *e = &sm->progs[sm->prog_count++];
                wcsncpy(e->name, fd.cFileName, 63);
                e->name[63] = 0;
                if (wcslen(e->name) > 4) e->name[wcslen(e->name) - 4] = 0;
                wcsncpy(e->path, full, MAX_PATH - 1);
                e->path[MAX_PATH - 1] = 0;
            }
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
}

static void scan_installed_programs(LhStartMenu *sm)
{
    wchar_t base[MAX_PATH], dir[MAX_PATH];
    sm->prog_count = 0;
    if (GetEnvironmentVariableW(L"APPDATA", base, MAX_PATH) > 0) {
        _snwprintf(dir, MAX_PATH - 1, L"%ls\\Microsoft\\Windows\\Start Menu\\Programs", base);
        dir[MAX_PATH - 1] = 0;
        scan_start_dir(sm, dir, 0);
    }
    if (GetEnvironmentVariableW(L"ProgramData", base, MAX_PATH) > 0) {
        _snwprintf(dir, MAX_PATH - 1, L"%ls\\Microsoft\\Windows\\Start Menu\\Programs", base);
        dir[MAX_PATH - 1] = 0;
        scan_start_dir(sm, dir, 0);
    }
}

void start_menu_init(LhStartMenu *sm)
{
    DWORD sz = sizeof(sm->username);
    memset(sm, 0, sizeof(*sm));
    sm->hover_item = -1;
    if (!GetUserNameA(sm->username, &sz) || !sm->username[0])
        strcpy(sm->username, "User");
    sm->buf = (uint32_t *)malloc((size_t)LH_STARTMENU_W * LH_STARTMENU_H * 4);
    scan_installed_programs(sm);
    sm->dirty = 1;
}

void start_menu_shutdown(LhStartMenu *sm)
{
    free(sm->buf);
    sm->buf = NULL;
}

void start_menu_toggle(LhStartMenu *sm)
{
    sm->open = !sm->open;
    sm->hover_item = -1;
    if (sm->open) {
        sm->show_all_progs = 0;
        sm->prog_page = 0;
        sm->dirty = 1;
        lh_media_play_sound(LH_SND_MENU);
    }
}

void start_menu_close(LhStartMenu *sm)
{
    sm->open = 0;
    sm->hover_item = -1;
}

static void fill_r(uint32_t *dst, int dw, int dh, int x, int y, int w, int h, uint32_t col)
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

static const char *g_pinned_names[7] = {
    "Windows PowerShell",
    "Command Prompt",
    "Notepad",
    "File Explorer",
    "Calculator",
    "Task Manager",
    "Rescan Open Windows"
};

static const wchar_t *g_pinned_cmds[7] = {
    L"powershell.exe",
    L"cmd.exe",
    L"notepad.exe",
    L"explorer.exe",
    L"calc.exe",
    L"taskmgr.exe",
    NULL
};

static const char *g_places_names[6] = {
    "My Documents",
    "My Computer",
    "Control Panel",
    "WinFS Local Search",
    "Shell Properties",
    "Toggle Sidebar"
};

static const int g_places_icons[6] = {
    LH_ICON_DOCUMENTS,
    LH_ICON_COMPUTER,
    LH_ICON_CONTROL_PANEL,
    LH_ICON_SEARCH,
    LH_ICON_SETTINGS,
    LH_ICON_DESKTOP
};

void start_menu_render(LhStartMenu *sm)
{
    const int user_h = 63, logoff_h = 39, more_h = 28, run_h = 26;
    const int body_y = user_h;
    const int body_h = LH_STARTMENU_H - user_h - logoff_h;
    const int left_w = 196;
    const int right_x = left_w;
    const int right_w = LH_STARTMENU_W - left_w;
    char rdisp[80];
    int i;

    if (!sm->buf || !sm->dirty) return;
    memset(sm->buf, 0, (size_t)LH_STARTMENU_W * LH_STARTMENU_H * 4);

    /* 1. StartPanel.USERPANE (185) + USERPICTURE frame (186) + authentic 48x48 user picture */
    plex_blit_9slice(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, PLEX_ASSET_START_USERPANE, 0,
                     0, 0, LH_STARTMENU_W, user_h);
    plex_blit_9slice(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, PLEX_ASSET_START_USERPIC_FRAME, 0,
                     8, 4, 54, 54);
    plex_blit_userpic(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 13, 9, 44);
    text_gdi_draw_a(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 70, 18, LH_STARTMENU_W - 80, 28,
                    sm->username, PLEX_FONT_USERPANE, 0xFFFFFFu, 0, 1, 1, 0x10285Au);

    /* 2. Left column: StartPanel.PROGLIST (183) + MOREPROGRAMS (178) */
    plex_blit_9slice(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, PLEX_ASSET_START_PROGLIST, 0,
                     0, body_y, left_w, body_h - more_h - run_h);

    if (!sm->show_all_progs) {
        for (i = 0; i < 7; i++) {
            int iy = body_y + 8 + i * 38;
            if (sm->hover_item == i)
                fill_r(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 6, iy, left_w - 12, 32, 0xFF4D85D4u);
            plex_blit_shell_icon(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H,
                                 (i == 3) ? LH_ICON_FOLDER : LH_ICON_RUN, 10, iy + 6, 20);
            text_gdi_draw_a(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 36, iy + 9, left_w - 44, 18,
                            g_pinned_names[i], PLEX_FONT_TASKBAR,
                            (sm->hover_item == i) ? 0xFFFFFFu : 0x102448u, 0, 0, 0, 0);
        }
    } else {
        int base_idx = sm->prog_page * 7;
        for (i = 0; i < 7; i++) {
            int pi = base_idx + i;
            int iy = body_y + 8 + i * 38;
            if (pi >= sm->prog_count) break;
            if (sm->hover_item == i)
                fill_r(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 6, iy, left_w - 12, 32, 0xFF4D85D4u);
            plex_blit_shell_icon(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, LH_ICON_DOCUMENT, 10, iy + 6, 20);
            text_gdi_draw_w(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 36, iy + 9, left_w - 44, 18,
                            sm->progs[pi].name, PLEX_FONT_TASKBAR,
                            (sm->hover_item == i) ? 0xFFFFFFu : 0x102448u, 0, 0, 0, 0);
        }
    }

    /* Run / Quick Search bar */
    {
        int ry = body_y + body_h - more_h - run_h;
        fill_r(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 0, ry, left_w, run_h, 0xFFDCE9F8u);
        fill_r(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 6, ry + 3, left_w - 12, 20, 0xFFFFFFFFu);
        fill_r(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 6, ry + 3, left_w - 12, 1, 0xFF6B93C8u);
        if (sm->run_len > 0)
            _snprintf(rdisp, sizeof(rdisp) - 1, "%s_", sm->run_buf);
        else
            _snprintf(rdisp, sizeof(rdisp) - 1, "Type command + Enter...");
        rdisp[sizeof(rdisp) - 1] = '\0';
        text_gdi_draw_a(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 10, ry + 6, left_w - 20, 16,
                        rdisp, PLEX_FONT_TASKBAR, sm->run_len ? 0x102448u : 0x7088A8u, 0, 0, 0, 0);
    }

    /* All Programs bar (StartPanel.MOREPROGRAMS 178 + MOREPROGRAMSARROW 179/180) */
    {
        int my = body_y + body_h - more_h;
        int hot = (sm->hover_item == 20);
        plex_blit_9slice(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, PLEX_ASSET_START_MOREPROG, 0,
                         0, my, left_w, more_h);
        text_gdi_draw_a(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, 14, my + 7, left_w - 42, 16,
                        sm->show_all_progs ? "Back / Next Page" : "All Programs",
                        PLEX_FONT_BOLD11, hot ? 0xFFFFFFu : 0x10285Au, 0, 0, 0, 0);
        plex_blit_centered(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H,
                           hot ? PLEX_ASSET_START_MOREPROG_ARROW_HOT : PLEX_ASSET_START_MOREPROG_ARROW,
                           0, left_w - 28, my + 4, 20, 20);
    }

    /* 3. Right column: StartPanel.PLACESLIST (181) */
    plex_blit_9slice(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, PLEX_ASSET_START_PLACESLIST, 0,
                     right_x, body_y, right_w, body_h);
    for (i = 0; i < 6; i++) {
        int iy = body_y + 12 + i * 42;
        int hot = (sm->hover_item == 10 + i);
        if (hot)
            fill_r(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, right_x + 6, iy, right_w - 12, 34, 0xFF3E6BB8u);
        plex_blit_shell_icon(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, g_places_icons[i],
                             right_x + 12, iy + 5, 24);
        text_gdi_draw_a(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, right_x + 42, iy + 10, right_w - 48, 18,
                        g_places_names[i], PLEX_FONT_BOLD11, 0xFFFFFFu, 0, 1, 1, 0x182A5Eu);
        if (i == 2) {
            plex_blit_9slice(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, PLEX_ASSET_START_PLACESSEP, 0,
                             right_x + 14, iy + 38, right_w - 28, 2);
        }
    }

    /* 4. Bottom footer: StartPanel.LOGOFF (175) + LOGOFFBUTTONS (176/177) */
    {
        int ly = LH_STARTMENU_H - logoff_h;
        int hot = (sm->hover_item == 21);
        plex_blit_9slice(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, PLEX_ASSET_START_LOGOFF, 0,
                         0, ly, LH_STARTMENU_W, logoff_h);
        plex_blit_shell_icon(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, LH_ICON_SHUTDOWN,
                             LH_STARTMENU_W - 156, ly + 8, 22);
        text_gdi_draw_a(sm->buf, LH_STARTMENU_W, LH_STARTMENU_H, LH_STARTMENU_W - 128, ly + 12, 120, 18,
                        "Turn Off / Exit", PLEX_FONT_BOLD11, hot ? 0xFFE880u : 0xFFFFFFu, 0, 1, 1, 0x102448u);
    }

    sm->gen++;
    sm->dirty = 0;
}

static int hit_test(const LhStartMenu *sm, int lx, int ly)
{
    const int user_h = 63, logoff_h = 39, more_h = 28;
    const int body_y = user_h;
    const int body_h = LH_STARTMENU_H - user_h - logoff_h;
    const int left_w = 196;
    int i;
    (void)sm;

    if (lx < 0 || lx >= LH_STARTMENU_W || ly < 0 || ly >= LH_STARTMENU_H) return -1;
    if (ly >= LH_STARTMENU_H - logoff_h) {
        if (lx >= LH_STARTMENU_W - 160) return 21;
        return -1;
    }
    if (lx < left_w) {
        if (ly >= body_y + body_h - more_h) return 20;
        for (i = 0; i < 7; i++) {
            int iy = body_y + 8 + i * 38;
            if (ly >= iy && ly < iy + 32) return i;
        }
    } else {
        for (i = 0; i < 6; i++) {
            int iy = body_y + 12 + i * 42;
            if (ly >= iy && ly < iy + 34) return 10 + i;
        }
    }
    return -1;
}

void start_menu_mouse_move(LhStartMenu *sm, int lx, int ly)
{
    int h;
    if (!sm->open) return;
    h = hit_test(sm, lx, ly);
    if (h != sm->hover_item) {
        sm->hover_item = h;
        sm->dirty = 1;
    }
}

int start_menu_mouse_click(LhStartMenu *sm, int lx, int ly)
{
    int h;
    if (!sm->open) return SM_ACT_NONE;
    h = hit_test(sm, lx, ly);
    if (h < 0) return SM_ACT_NONE;
    lh_media_play_sound(LH_SND_MENU);

    if (h == 20) {
        if (!sm->show_all_progs) {
            sm->show_all_progs = 1;
            sm->prog_page = 0;
        } else if ((sm->prog_page + 1) * 7 < sm->prog_count) {
            sm->prog_page++;
        } else {
            sm->show_all_progs = 0;
            sm->prog_page = 0;
        }
        sm->dirty = 1;
        return SM_ACT_NONE;
    }
    if (h == 21) {
        sm->open = 0;
        return SM_ACT_LOGOFF_DIALOG;
    }
    if (h >= 0 && h < 7) {
        sm->open = 0;
        if (!sm->show_all_progs) {
            if (h == 6) return SM_ACT_RESCAN;
            if (g_pinned_cmds[h])
                ShellExecuteW(NULL, L"open", g_pinned_cmds[h], NULL, NULL, SW_SHOWNORMAL);
            return SM_ACT_LAUNCHED;
        } else {
            int pi = sm->prog_page * 7 + h;
            if (pi < sm->prog_count) {
                ShellExecuteW(NULL, L"open", sm->progs[pi].path, NULL, NULL, SW_SHOWNORMAL);
                return SM_ACT_LAUNCHED;
            }
        }
    }
    if (h >= 10 && h < 16) {
        int idx = h - 10;
        sm->open = 0;
        if (idx == 0) {
            wchar_t up[MAX_PATH], docs[MAX_PATH];
            if (GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH) > 0) {
                _snwprintf(docs, MAX_PATH - 1, L"%ls\\Documents", up);
                docs[MAX_PATH - 1] = 0;
                ShellExecuteW(NULL, L"open", docs, NULL, NULL, SW_SHOWNORMAL);
            }
            return SM_ACT_LAUNCHED;
        }
        if (idx == 1) {
            ShellExecuteW(NULL, L"open", L"explorer.exe", L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", NULL, SW_SHOWNORMAL);
            return SM_ACT_LAUNCHED;
        }
        if (idx == 2) {
            ShellExecuteW(NULL, L"open", L"control.exe", NULL, NULL, SW_SHOWNORMAL);
            return SM_ACT_LAUNCHED;
        }
        if (idx == 3) return SM_ACT_WINFS_SEARCH;
        if (idx == 4) return SM_ACT_SETTINGS;
        if (idx == 5) return SM_ACT_TOGGLE_SIDEBAR;
    }
    return SM_ACT_NONE;
}

int start_menu_on_char(LhStartMenu *sm, WPARAM ch)
{
    if (!sm->open) return 0;
    if (ch == 27) { sm->open = 0; return 1; }
    if (ch == 8) {
        if (sm->run_len > 0) { sm->run_buf[--sm->run_len] = '\0'; sm->dirty = 1; }
        return 1;
    }
    if (ch == 13) {
        if (sm->run_len > 0) {
            ShellExecuteA(NULL, "open", sm->run_buf, NULL, NULL, SW_SHOWNORMAL);
            sm->run_len = 0;
            sm->run_buf[0] = '\0';
            sm->open = 0;
            lh_media_play_sound(LH_SND_MENU);
        }
        return 1;
    }
    if (ch >= 32 && ch < 127 && sm->run_len < 62) {
        sm->run_buf[sm->run_len++] = (char)ch;
        sm->run_buf[sm->run_len] = '\0';
        sm->dirty = 1;
        return 1;
    }
    return 1;
}
