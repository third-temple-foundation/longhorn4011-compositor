/* lh_media.h - Authentic Build 4011 Cursors (3 schemes) & System Sounds (8 .wavs) from INSTALL.WIM.
 * winmm.dll!PlaySoundA is loaded dynamically (zero static winmm.lib import). */
#ifndef LH_MEDIA_H
#define LH_MEDIA_H

#include <windows.h>

enum LhCursorId {
    LH_CUR_ARROW    = 0,
    LH_CUR_SIZEWE   = 1,
    LH_CUR_SIZENS   = 2,
    LH_CUR_SIZENWSE = 3,
    LH_CUR_SIZENESW = 4,
    LH_CUR_COUNT    = 5
};

enum LhCursorScheme {
    LH_CURSCHEME_DEFAULT = 0,  /* arrow_r / size1..4_r */
    LH_CURSCHEME_3DWHITE = 1,  /* 3dwarro / 3dgwe..3dgnesw */
    LH_CURSCHEME_LARGE   = 2,  /* arrow_l / size1..4_l */
    LH_CURSCHEME_COUNT   = 3
};

enum LhSoundId {
    LH_SND_STARTUP  = 0,
    LH_SND_MENU     = 1,
    LH_SND_MINIMIZE = 2,
    LH_SND_RESTORE  = 3,
    LH_SND_DING     = 4,
    LH_SND_LOGOFF   = 5,
    LH_SND_BALLOON  = 6,
    LH_SND_CRITICAL = 7,
    LH_SND_COUNT    = 8
};

void    lh_media_init(const char *base_dir);
void    lh_media_shutdown(void);
void    lh_media_set_cursor_scheme(int scheme);
int     lh_media_get_cursor_scheme(void);
const char *lh_media_cursor_scheme_name(int scheme);
HCURSOR lh_media_cursor(int cur_id);
void    lh_media_play_sound(int sound_id);
void    lh_media_set_muted(int muted);
void    lh_media_toggle_mute(void);
int     lh_media_is_muted(void);
int     lh_media_get_system_volume_pct(void);

#endif
