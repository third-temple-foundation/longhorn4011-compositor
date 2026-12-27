/* lh_media.h - Authentic Build 4011 Cursors (.cur) & System Sounds (.wav) from INSTALL.WIM.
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

enum LhSoundId {
    LH_SND_STARTUP  = 0,
    LH_SND_MENU     = 1,
    LH_SND_MINIMIZE = 2,
    LH_SND_RESTORE  = 3,
    LH_SND_DING     = 4,
    LH_SND_COUNT    = 5
};

void    lh_media_init(const char *base_dir);
void    lh_media_shutdown(void);
HCURSOR lh_media_cursor(int cur_id);
void    lh_media_play_sound(int sound_id);
void    lh_media_toggle_mute(void);
int     lh_media_is_muted(void);

#endif
