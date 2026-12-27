/* plex_theme.h - Verified Longhorn 4011 Plex (plex.msstyles NORMALBLUE) constants. */
#ifndef LH_PLEX_THEME_H
#define LH_PLEX_THEME_H

#define PLEX_RGB(r,g,b) (((unsigned long)(r) << 16) | ((unsigned long)(g) << 8) | (unsigned long)(b))

/* System colors from NORMALBLUE [sysmetrics] */
#define PLEX_BACKGROUND        PLEX_RGB( 43,  82, 134)
#define PLEX_ACTIVECAPTION     PLEX_RGB( 77, 133, 212)
#define PLEX_GRADACTIVE        PLEX_RGB(114, 178, 245)
#define PLEX_INACTIVECAPTION   PLEX_RGB( 77,  88, 186)
#define PLEX_GRADINACTIVE      PLEX_RGB(103, 161, 221)
#define PLEX_CAPTIONTEXT       PLEX_RGB(255, 255, 255)
#define PLEX_INACTIVETEXT      PLEX_RGB(189, 208, 238)
#define PLEX_CAPSHADOW_ACTIVE  PLEX_RGB( 35,  41, 137) /* [Window.CAPTION.ACTIVE] TEXTSHADOWCOLOR */
#define PLEX_CAPSHADOW_DEFAULT PLEX_RGB( 29,  47,  69) /* [Window] TEXTSHADOWCOLOR */
#define PLEX_STARTSHADOW       PLEX_RGB( 48,  95, 165) /* [Start::Button] TEXTSHADOWCOLOR */
#define PLEX_BTNFACE           PLEX_RGB(216, 230, 245)
#define PLEX_EDGEDKSHADOW      PLEX_RGB( 98,  96, 117)

/* Metrics from NORMALBLUE + authentic bitmap heights */
#define PLEX_CAPTION_H   29   /* res 230 state height (25 px caption + 4 px top border) */
#define PLEX_BORDER_W     4   /* res 239/240 left/right frame */
#define PLEX_BORDER_B     4   /* res 238 bottom frame */
#define PLEX_TASKBAR_H   30   /* res 202 TaskBar.BACKGROUNDBOTTOM height */
#define PLEX_START_W     99   /* res 289 Start::Button width */
#define PLEX_START_H     29   /* res 289 Start::Button state height */
#define PLEX_TRAY_W      92   /* TrayNotify clock area */
#define PLEX_BTN_W       21   /* res 232/247/258 caption button native size */
#define PLEX_BTN_H       21
#define PLEX_BTN_GAP      2
#define PLEX_BTN_RMARGIN  6
#define PLEX_BTN_Y        4

#endif
