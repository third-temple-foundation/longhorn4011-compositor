/* text_gdi.h - Real Windows TrueType font rendering (Tahoma / Franklin Gothic) into BGRA32. */
#ifndef LH_TEXT_GDI_H
#define LH_TEXT_GDI_H

#include <windows.h>
#include <stdint.h>

enum PlexFontId {
    PLEX_FONT_CAPTION  = 0,  /* Tahoma 13px Bold */
    PLEX_FONT_TASKBAR  = 1,  /* Tahoma 11px Regular (NORMALBLUE exact) */
    PLEX_FONT_START    = 2,  /* Franklin Gothic Medium / Tahoma 18px Bold Italic */
    PLEX_FONT_HUD      = 3,  /* Tahoma 12px Regular */
    PLEX_FONT_USERPANE = 4,  /* Tahoma 21px Bold (StartPanel.USERPANE) */
    PLEX_FONT_BOLD11   = 5,  /* Tahoma 11px Bold (Sidebar/StartMenu headers) */
    PLEX_FONT_COUNT    = 6
};

void text_gdi_init(void);
void text_gdi_shutdown(void);

/* Draw UTF-16 text into BGRA32 buffer with optional drop shadow (shadow_dx/dy=0 disables). */
void text_gdi_draw_w(uint32_t *dst, int dw, int dh,
                     int x, int y, int max_w, int max_h,
                     const wchar_t *text, int font_id,
                     uint32_t rgb, int align_center,
                     int shadow_dx, int shadow_dy, uint32_t shadow_rgb);

/* Convenience ANSI wrapper. */
void text_gdi_draw_a(uint32_t *dst, int dw, int dh,
                     int x, int y, int max_w, int max_h,
                     const char *text, int font_id,
                     uint32_t rgb, int align_center,
                     int shadow_dx, int shadow_dy, uint32_t shadow_rgb);

#endif
