/* plex_chrome.h - Authentic Longhorn 4011 Plex BMP asset loader & 9-slice chrome renderer. */
#ifndef LH_PLEX_CHROME_H
#define LH_PLEX_CHROME_H

#include <stdint.h>
#include "plex_assets_meta.h"

typedef struct PlexImage {
    uint32_t *px;   /* top-down BGRA32 */
    int       w, h;
} PlexImage;

/* Button visual state for interactive Plex chrome (matches 8-state UxTheme strips) */
enum PlexBtnVis {
    PLEX_BTN_NORMAL  = 0,
    PLEX_BTN_HOT     = 1,
    PLEX_BTN_PRESSED = 2
};

int  plex_assets_init(void);
void plex_assets_shutdown(void);
int  plex_assets_loaded_count(void);
int  plex_wallpaper_loaded(void);
const char *plex_get_base_dir(void);
void plex_blit_icon16(uint32_t *dst, int dw, int dh, int dx, int dy, const uint32_t *icon16);

/* Render authentic Bliss.bmp scaled (aspect-fill bilinear) into dst (w x h BGRA32). */
void plex_render_wallpaper(uint32_t *dst, int w, int h);

/* Exact 9-slice blitter for a vertical multi-state Plex asset strip. */
void plex_blit_9slice(uint32_t *dst, int dw, int dh,
                      int asset_id, int state,
                      int dx, int dy, int rw, int rh);

/* Blit a single state of an asset centered inside (dx, dy, rw, rh). */
void plex_blit_centered(uint32_t *dst, int dw, int dh,
                        int asset_id, int state,
                        int dx, int dy, int rw, int rh);

/* Paint complete authentic Plex window frame + caption + 3 buttons + Tahoma title. */
void plex_paint_window_chrome(uint32_t *dst, int fw, int fh,
                              const wchar_t *title,
                              const uint32_t *icon16,
                              int active, int maximized,
                              int min_vis, int max_vis, int close_vis);

#endif
