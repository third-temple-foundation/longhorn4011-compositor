/* winfs_search.h - Phase 5 Local File Index & Search modeled on verified Build 4011 WinFS schemas
 * (WINDOWS\system32\WinFS\schema\{Files,Documents,Images,Audio,Videos}_gen.txt).
 * NOTE: This is our own pure-C local indexer modeled on the verified schema tables, not Yukon SQL WinFS. */
#ifndef LH_WINFS_SEARCH_H
#define LH_WINFS_SEARCH_H

#include <windows.h>
#include <stdint.h>

#define LH_WINFS_W         560
#define LH_WINFS_H         440
#define LH_WINFS_MAX_ITEMS 2048
#define LH_WINFS_MAX_HITS  12

enum WinFsSchemaType {
    WFS_ALL      = 0,
    WFS_FILE     = 1,   /* [File!Table] */
    WFS_DOCUMENT = 2,   /* [Document!Table] */
    WFS_IMAGE    = 3,   /* [Image!Table] (SizeX, SizeY, BitDepth) */
    WFS_AUDIO    = 4,   /* [Audio!Table] / [Artist!Table] */
    WFS_VIDEO    = 5    /* [Video!Table] */
};

typedef struct WinFsItem {
    int       schema_type;
    wchar_t   name[96];
    wchar_t   path[MAX_PATH];
    uint64_t  size_bytes;
    int       img_w, img_h;     /* [Image!Table] SizeX / SizeY */
    char      meta[64];         /* Real extracted metadata summary */
} WinFsItem;

typedef struct LhWinFsSearch {
    CRITICAL_SECTION lock;
    HANDLE     thread;
    int        stop_flag;
    int        indexing;
    int        indexed_done;
    WinFsItem *items;
    int        item_count;
    int        open;
    int        x, y;
    int        filter_type;     /* enum WinFsSchemaType */
    char       query[64];
    int        query_len;
    int        hit_idx[LH_WINFS_MAX_HITS];
    int        hit_count;
    int        hover_hit;
    int        close_hover;
    uint32_t  *buf;
    uint32_t   gen;
    int        dirty;
} LhWinFsSearch;

void winfs_search_init(LhWinFsSearch *ws);
void winfs_search_shutdown(LhWinFsSearch *ws);
void winfs_search_open(LhWinFsSearch *ws, int screen_w, int screen_h);
void winfs_search_close(LhWinFsSearch *ws);
void winfs_search_render(LhWinFsSearch *ws);
void winfs_search_mouse_move(LhWinFsSearch *ws, int mx, int my);
int  winfs_search_mouse_click(LhWinFsSearch *ws, int mx, int my);
int  winfs_search_on_char(LhWinFsSearch *ws, WPARAM ch);

#endif
