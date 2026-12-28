/* winfs_search.c - Pure-C Local File Indexer & Search modeled on Build 4011 WinFS schemas. */
#include "winfs_search.h"
#include "plex_chrome.h"
#include "text_gdi.h"
#include "lh_media.h"
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static int classify_ext(const wchar_t *name)
{
    const wchar_t *dot = wcsrchr(name, L'.');
    if (!dot) return WFS_FILE;
    if (_wcsicmp(dot, L".bmp") == 0 || _wcsicmp(dot, L".png") == 0 ||
        _wcsicmp(dot, L".jpg") == 0 || _wcsicmp(dot, L".jpeg") == 0 ||
        _wcsicmp(dot, L".gif") == 0 || _wcsicmp(dot, L".ico") == 0)
        return WFS_IMAGE;
    if (_wcsicmp(dot, L".txt") == 0 || _wcsicmp(dot, L".md") == 0 ||
        _wcsicmp(dot, L".pdf") == 0 || _wcsicmp(dot, L".doc") == 0 ||
        _wcsicmp(dot, L".docx") == 0 || _wcsicmp(dot, L".c") == 0 ||
        _wcsicmp(dot, L".h") == 0 || _wcsicmp(dot, L".py") == 0 ||
        _wcsicmp(dot, L".ini") == 0 || _wcsicmp(dot, L".log") == 0)
        return WFS_DOCUMENT;
    if (_wcsicmp(dot, L".wav") == 0 || _wcsicmp(dot, L".mp3") == 0 ||
        _wcsicmp(dot, L".flac") == 0 || _wcsicmp(dot, L".ogg") == 0)
        return WFS_AUDIO;
    if (_wcsicmp(dot, L".mp4") == 0 || _wcsicmp(dot, L".mkv") == 0 ||
        _wcsicmp(dot, L".avi") == 0 || _wcsicmp(dot, L".mov") == 0 ||
        _wcsicmp(dot, L".wmv") == 0)
        return WFS_VIDEO;
    return WFS_FILE;
}

/* Pure-C real header metadata parser for [Image!Table] (BMP/PNG) and [Audio!Table] (WAV). */
static void extract_real_metadata(WinFsItem *it)
{
    FILE *fp = _wfopen(it->path, L"rb");
    uint8_t hdr[64];
    size_t n;
    it->meta[0] = '\0';
    if (!fp) return;
    n = fread(hdr, 1, sizeof(hdr), fp);
    fclose(fp);

    if (it->schema_type == WFS_IMAGE && n >= 26) {
        if (hdr[0] == 'B' && hdr[1] == 'M') {
            int32_t w = (int32_t)(hdr[18] | (hdr[19] << 8) | (hdr[20] << 16) | (hdr[21] << 24));
            int32_t h = (int32_t)(hdr[22] | (hdr[23] << 8) | (hdr[24] << 16) | (hdr[25] << 24));
            if (h < 0) h = -h;
            it->img_w = w; it->img_h = h;
            _snprintf(it->meta, sizeof(it->meta) - 1, "Image %dx%d BMP", w, h);
        } else if (hdr[0] == 0x89 && hdr[1] == 'P' && hdr[2] == 'N' && hdr[3] == 'G') {
            int w = (hdr[16] << 24) | (hdr[17] << 16) | (hdr[18] << 8) | hdr[19];
            int h = (hdr[20] << 24) | (hdr[21] << 16) | (hdr[22] << 8) | hdr[23];
            it->img_w = w; it->img_h = h;
            _snprintf(it->meta, sizeof(it->meta) - 1, "Image %dx%d PNG", w, h);
        }
    } else if (it->schema_type == WFS_AUDIO && n >= 36) {
        if (memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr + 8, "WAVE", 4) == 0) {
            uint16_t ch = (uint16_t)(hdr[22] | (hdr[23] << 8));
            uint32_t sr = (uint32_t)(hdr[24] | (hdr[25] << 8) | (hdr[26] << 16) | (hdr[27] << 24));
            _snprintf(it->meta, sizeof(it->meta) - 1, "Audio %uHz %uch WAV", (unsigned)sr, (unsigned)ch);
        }
    }

    if (!it->meta[0]) {
        if (it->size_bytes >= 1024u * 1024u)
            _snprintf(it->meta, sizeof(it->meta) - 1, "%.1f MB", (double)it->size_bytes / (1024.0 * 1024.0));
        else if (it->size_bytes >= 1024u)
            _snprintf(it->meta, sizeof(it->meta) - 1, "%u KB", (unsigned)(it->size_bytes / 1024u));
        else
            _snprintf(it->meta, sizeof(it->meta) - 1, "%u B", (unsigned)it->size_bytes);
    }
    it->meta[sizeof(it->meta) - 1] = '\0';
}

static void walk_dir(LhWinFsSearch *ws, const wchar_t *dir, int depth)
{
    wchar_t pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE hf;

    if (depth > 3 || ws->stop_flag) return;
    _snwprintf(pat, MAX_PATH - 1, L"%ls\\*", dir);
    pat[MAX_PATH - 1] = 0;

    hf = FindFirstFileW(pat, &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    do {
        wchar_t full[MAX_PATH];
        if (ws->stop_flag) break;
        if (fd.cFileName[0] == L'.') continue;
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;

        _snwprintf(full, MAX_PATH - 1, L"%ls\\%ls", dir, fd.cFileName);
        full[MAX_PATH - 1] = 0;

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            walk_dir(ws, full, depth + 1);
        } else {
            WinFsItem tmp;
            memset(&tmp, 0, sizeof(tmp));
            tmp.schema_type = classify_ext(fd.cFileName);
            wcsncpy(tmp.name, fd.cFileName, 95);
            wcsncpy(tmp.path, full, MAX_PATH - 1);
            tmp.size_bytes = ((uint64_t)fd.nFileSizeHigh << 32) | (uint64_t)fd.nFileSizeLow;
            extract_real_metadata(&tmp);

            EnterCriticalSection(&ws->lock);
            if (ws->item_count < LH_WINFS_MAX_ITEMS) {
                ws->items[ws->item_count++] = tmp;
            }
            LeaveCriticalSection(&ws->lock);
            if (ws->item_count >= LH_WINFS_MAX_ITEMS) break;
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
}

static DWORD WINAPI index_thread_proc(LPVOID arg)
{
    static const wchar_t *subs[4] = { L"Desktop", L"Documents", L"Downloads", L"Pictures" };
    LhWinFsSearch *ws = (LhWinFsSearch *)arg;
    wchar_t uprof[MAX_PATH], dir[MAX_PATH];
    int i;

    if (GetEnvironmentVariableW(L"USERPROFILE", uprof, MAX_PATH) > 0) {
        for (i = 0; i < 4 && !ws->stop_flag; i++) {
            _snwprintf(dir, MAX_PATH - 1, L"%ls\\%ls", uprof, subs[i]);
            dir[MAX_PATH - 1] = 0;
            walk_dir(ws, dir, 0);
        }
    }
    EnterCriticalSection(&ws->lock);
    ws->indexing = 0;
    ws->indexed_done = 1;
    ws->dirty = 1;
    LeaveCriticalSection(&ws->lock);
    return 0;
}

static int ci_contains_w(const wchar_t *hay, const char *needle)
{
    size_t nlen = strlen(needle), i;
    if (nlen == 0) return 1;
    for (; *hay; hay++) {
        for (i = 0; i < nlen; i++) {
            wchar_t hc = hay[i];
            if (!hc) return 0;
            if (tolower((unsigned char)(hc & 0xFF)) != tolower((unsigned char)needle[i]))
                break;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

static void refresh_hits_locked(LhWinFsSearch *ws)
{
    int i;
    ws->hit_count = 0;
    for (i = 0; i < ws->item_count && ws->hit_count < LH_WINFS_MAX_HITS; i++) {
        const WinFsItem *it = &ws->items[i];
        if (ws->filter_type != WFS_ALL && it->schema_type != ws->filter_type)
            continue;
        if (!ci_contains_w(it->name, ws->query))
            continue;
        ws->hit_idx[ws->hit_count++] = i;
    }
}

void winfs_search_init(LhWinFsSearch *ws)
{
    memset(ws, 0, sizeof(*ws));
    InitializeCriticalSection(&ws->lock);
    ws->items = (WinFsItem *)calloc(LH_WINFS_MAX_ITEMS, sizeof(WinFsItem));
    ws->buf   = (uint32_t *)malloc((size_t)LH_WINFS_W * LH_WINFS_H * 4);
    ws->hover_hit = -1;
    ws->indexing = 1;
    ws->dirty = 1;
    ws->thread = CreateThread(NULL, 0, index_thread_proc, ws, 0, NULL);
}

void winfs_search_shutdown(LhWinFsSearch *ws)
{
    ws->stop_flag = 1;
    if (ws->thread) {
        WaitForSingleObject(ws->thread, 1500);
        CloseHandle(ws->thread);
        ws->thread = NULL;
    }
    DeleteCriticalSection(&ws->lock);
    free(ws->items); ws->items = NULL;
    free(ws->buf);   ws->buf = NULL;
}

void winfs_search_open(LhWinFsSearch *ws, int screen_w, int screen_h)
{
    EnterCriticalSection(&ws->lock);
    ws->open = 1;
    ws->x = (screen_w - LH_WINFS_W) / 2;
    ws->y = (screen_h - LH_WINFS_H) / 2;
    if (ws->x < 10) ws->x = 10;
    if (ws->y < 10) ws->y = 10;
    ws->hover_hit = -1;
    ws->close_hover = 0;
    refresh_hits_locked(ws);
    ws->dirty = 1;
    LeaveCriticalSection(&ws->lock);
    lh_media_play_sound(LH_SND_MENU);
}

void winfs_search_close(LhWinFsSearch *ws)
{
    ws->open = 0;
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

void winfs_search_render(LhWinFsSearch *ws)
{
    static const char *tabs[6] = { "All", "File", "Document", "Image", "Audio", "Video" };
    char hdr[128], qdisp[80];
    int i;
    if (!ws->buf || !ws->dirty) return;

    EnterCriticalSection(&ws->lock);
    refresh_hits_locked(ws);

    fill_r(ws->buf, LH_WINFS_W, LH_WINFS_H, 0, 0, LH_WINFS_W, LH_WINFS_H, 0xFFD8E6F5u);
    plex_paint_window_chrome(ws->buf, LH_WINFS_W, LH_WINFS_H,
                             L"WinFS Schema Local Search (Ctrl+F) - 4011 Schema Model",
                             NULL, 1, 0,
                             PLEX_BTN_NORMAL, PLEX_BTN_NORMAL,
                             ws->close_hover ? PLEX_BTN_HOT : PLEX_BTN_NORMAL);

    /* Query input box */
    fill_r(ws->buf, LH_WINFS_W, LH_WINFS_H, 12, 38, LH_WINFS_W - 24, 26, 0xFFFFFFFFu);
    fill_r(ws->buf, LH_WINFS_W, LH_WINFS_H, 12, 38, LH_WINFS_W - 24, 1, 0xFF4D77B8u);
    fill_r(ws->buf, LH_WINFS_W, LH_WINFS_H, 12, 63, LH_WINFS_W - 24, 1, 0xFF4D77B8u);
    _snprintf(qdisp, sizeof(qdisp) - 1, "Search: %s_", ws->query);
    qdisp[sizeof(qdisp) - 1] = '\0';
    text_gdi_draw_a(ws->buf, LH_WINFS_W, LH_WINFS_H, 18, 44, LH_WINFS_W - 36, 16,
                    qdisp, PLEX_FONT_BOLD11, 0x102850u, 0, 0, 0, 0);

    /* Schema type filter tabs */
    for (i = 0; i < 6; i++) {
        int tx = 12 + i * 89;
        uint32_t bg = (ws->filter_type == i) ? 0xFF4D85D4u : 0xFFC0D6F0u;
        uint32_t fg = (ws->filter_type == i) ? 0xFFFFFFu : 0x1B3166u;
        fill_r(ws->buf, LH_WINFS_W, LH_WINFS_H, tx, 70, 84, 22, bg);
        text_gdi_draw_a(ws->buf, LH_WINFS_W, LH_WINFS_H, tx, 74, 84, 16,
                        tabs[i], PLEX_FONT_BOLD11, fg, 1, 0, 0, 0);
    }

    /* Status line */
    _snprintf(hdr, sizeof(hdr) - 1, "Indexed %d local items%s | Showing %d hits (click to open)",
              ws->item_count, ws->indexing ? " (scanning...)" : "", ws->hit_count);
    hdr[sizeof(hdr) - 1] = '\0';
    text_gdi_draw_a(ws->buf, LH_WINFS_W, LH_WINFS_H, 14, 98, LH_WINFS_W - 28, 16,
                    hdr, PLEX_FONT_TASKBAR, 0x345080u, 0, 0, 0, 0);

    /* Results list */
    for (i = 0; i < ws->hit_count; i++) {
        const WinFsItem *it = &ws->items[ws->hit_idx[i]];
        int ry = 118 + i * 24;
        uint32_t rbg = (i == ws->hover_hit) ? 0xFFAECFF8u : ((i & 1) ? 0xFFCFE0F4u : 0xFFE3EEFBu);
        fill_r(ws->buf, LH_WINFS_W, LH_WINFS_H, 12, ry, LH_WINFS_W - 24, 22, rbg);
        text_gdi_draw_w(ws->buf, LH_WINFS_W, LH_WINFS_H, 18, ry + 4, 340, 16,
                        it->name, PLEX_FONT_TASKBAR, 0x0E2450u, 0, 0, 0, 0);
        text_gdi_draw_a(ws->buf, LH_WINFS_W, LH_WINFS_H, 365, ry + 4, 175, 16,
                        it->meta, PLEX_FONT_TASKBAR, 0x3A5584u, 0, 0, 0, 0);
    }

    text_gdi_draw_a(ws->buf, LH_WINFS_W, LH_WINFS_H, 14, LH_WINFS_H - 22, LH_WINFS_W - 28, 16,
                    "Schemas: [File!Table] [Document!Table] [Image!Table] [Audio!Table] [Video!Table]",
                    PLEX_FONT_TASKBAR, 0x456290u, 1, 0, 0, 0);

    ws->gen++;
    ws->dirty = 0;
    LeaveCriticalSection(&ws->lock);
}

void winfs_search_mouse_move(LhWinFsSearch *ws, int mx, int my)
{
    int lx, ly, hh = -1, ch = 0;
    if (!ws->open) return;
    lx = mx - ws->x; ly = my - ws->y;
    if (lx >= LH_WINFS_W - 27 && lx < LH_WINFS_W - 4 && ly >= 4 && ly < 26) ch = 1;
    else if (lx >= 12 && lx < LH_WINFS_W - 12 && ly >= 118) {
        int idx = (ly - 118) / 24;
        if (idx >= 0 && idx < ws->hit_count) hh = idx;
    }
    if (hh != ws->hover_hit || ch != ws->close_hover) {
        ws->hover_hit = hh;
        ws->close_hover = ch;
        ws->dirty = 1;
    }
}

int winfs_search_mouse_click(LhWinFsSearch *ws, int mx, int my)
{
    int lx, ly, i;
    if (!ws->open) return 0;
    lx = mx - ws->x; ly = my - ws->y;
    if (lx < 0 || lx >= LH_WINFS_W || ly < 0 || ly >= LH_WINFS_H) {
        ws->open = 0; return 1;
    }
    if (lx >= LH_WINFS_W - 27 && lx < LH_WINFS_W - 4 && ly >= 4 && ly < 26) {
        ws->open = 0; return 1;
    }
    /* Filter tabs */
    if (ly >= 70 && ly < 92) {
        for (i = 0; i < 6; i++) {
            int tx = 12 + i * 89;
            if (lx >= tx && lx < tx + 84) {
                ws->filter_type = i;
                ws->dirty = 1;
                lh_media_play_sound(LH_SND_MENU);
                return 1;
            }
        }
    }
    /* Result row click -> open real file */
    if (lx >= 12 && lx < LH_WINFS_W - 12 && ly >= 118) {
        int idx = (ly - 118) / 24;
        if (idx >= 0 && idx < ws->hit_count) {
            wchar_t path[MAX_PATH];
            EnterCriticalSection(&ws->lock);
            wcsncpy(path, ws->items[ws->hit_idx[idx]].path, MAX_PATH - 1);
            path[MAX_PATH - 1] = 0;
            LeaveCriticalSection(&ws->lock);
            lh_media_play_sound(LH_SND_MENU);
            ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOWNORMAL);
            return 1;
        }
    }
    return 1;
}

int winfs_search_on_char(LhWinFsSearch *ws, WPARAM ch)
{
    if (!ws->open) return 0;
    if (ch == 27) { ws->open = 0; return 1; }
    if (ch == 8) {
        if (ws->query_len > 0) {
            ws->query[--ws->query_len] = '\0';
            ws->dirty = 1;
        }
        return 1;
    }
    if (ch == 13) {
        if (ws->hit_count > 0) {
            wchar_t path[MAX_PATH];
            EnterCriticalSection(&ws->lock);
            wcsncpy(path, ws->items[ws->hit_idx[0]].path, MAX_PATH - 1);
            path[MAX_PATH - 1] = 0;
            LeaveCriticalSection(&ws->lock);
            ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOWNORMAL);
        }
        return 1;
    }
    if (ch >= 32 && ch < 127 && ws->query_len < 62) {
        ws->query[ws->query_len++] = (char)ch;
        ws->query[ws->query_len] = '\0';
        ws->dirty = 1;
        return 1;
    }
    return 1;
}
