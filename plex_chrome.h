/* plex_chrome.h - Authentic Longhorn 4011 Plex BMP asset loader, 9-slice chrome, shell icons & wallpapers. */
#ifndef LH_PLEX_CHROME_H
#define LH_PLEX_CHROME_H

#include <stdint.h>
#include "plex_assets_meta.h"

typedef struct PlexImage {
    uint32_t *px;   /* top-down BGRA32 */
    int       w, h;
} PlexImage;

enum PlexBtnVis {
    PLEX_BTN_NORMAL  = 0,
    PLEX_BTN_HOT     = 1,
    PLEX_BTN_PRESSED = 2
};

enum LhShellIconId {
    LH_ICON_COMPUTER      = 0,
    LH_ICON_DOCUMENTS     = 1,
    LH_ICON_NETWORK       = 2,
    LH_ICON_RECYCLE_EMPTY = 3,
    LH_ICON_RECYCLE_FULL  = 4,
    LH_ICON_CONTROL_PANEL = 5,
    LH_ICON_FOLDER        = 6,
    LH_ICON_DOCUMENT      = 7,
    LH_ICON_SEARCH        = 8,
    LH_ICON_RUN           = 9,
    LH_ICON_SHUTDOWN      = 10,
    LH_ICON_LOGOFF        = 11,
    LH_ICON_SETTINGS      = 12,
    LH_ICON_DESKTOP       = 13,
    LH_ICON_SHELL_COUNT   = 14
};

int  plex_assets_init(void);
void plex_assets_shutdown(void);
int  plex_assets_loaded_count(void);
int  plex_wallpaper_loaded(void);
const char *plex_get_base_dir(void);

int  plex_load_bmp_rel(const char *rel_path, PlexImage *out);
int  plex_set_wallpaper_file(const char *rel_path);
int  plex_set_userpic_file(const char *rel_path);

void plex_blit_icon16(uint32_t *dst, int dw, int dh, int dx, int dy, const uint32_t *icon16);
void plex_blit_bgra_scaled(uint32_t *dst, int dw, int dh,
                           const uint32_t *src, int sw, int sh,
                           int dx, int dy, int rw, int rh);
void plex_blit_shell_icon(uint32_t *dst, int dw, int dh, int icon_id, int dx, int dy, int sz);
void plex_blit_userpic(uint32_t *dst, int dw, int dh, int dx, int dy, int sz);

void plex_render_wallpaper(uint32_t *dst, int w, int h);
void plex_blit_9slice(uint32_t *dst, int dw, int dh,
                      int asset_id, int state,
                      int dx, int dy, int rw, int rh);
void plex_blit_centered(uint32_t *dst, int dw, int dh,
                        int asset_id, int state,
                        int dx, int dy, int rw, int rh);
void plex_paint_window_chrome(uint32_t *dst, int fw, int fh,
                              const wchar_t *title,
                              const uint32_t *icon16,
                              int active, int maximized,
                              int min_vis, int max_vis, int close_vis);

#endif
