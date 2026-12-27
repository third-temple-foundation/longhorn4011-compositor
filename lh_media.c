/* lh_media.c - Authentic Build 4011 Cursors & Dynamic winmm.dll!PlaySoundA wrapper. */
#include "lh_media.h"
#include <stdio.h>
#include <string.h>

typedef BOOL (WINAPI *PlaySoundA_t)(LPCSTR pszSound, HMODULE hmod, DWORD fdwSound);

#ifndef SND_ASYNC
#define SND_ASYNC     0x0001u
#define SND_NODEFAULT 0x0002u
#define SND_FILENAME  0x00020000u
#endif

static HCURSOR g_cursors[LH_CUR_COUNT];
static int     g_cursor_custom[LH_CUR_COUNT];
static char    g_sound_paths[LH_SND_COUNT][MAX_PATH * 2];
static HMODULE g_winmm;
static PlaySoundA_t g_play_sound;
static int     g_muted;

static const char *g_cur_files[LH_CUR_COUNT] = {
    "assets\\cursors\\arrow.cur",
    "assets\\cursors\\sizewe.cur",
    "assets\\cursors\\sizens.cur",
    "assets\\cursors\\sizenwse.cur",
    "assets\\cursors\\sizenesw.cur"
};

static const char *g_snd_files[LH_SND_COUNT] = {
    "assets\\sounds\\startup.wav",
    "assets\\sounds\\menu.wav",
    "assets\\sounds\\minimize.wav",
    "assets\\sounds\\restore.wav",
    "assets\\sounds\\ding.wav"
};

void lh_media_init(const char *base_dir)
{
    int i;
    const char *dir = (base_dir && base_dir[0]) ? base_dir : ".";
    LPCSTR fallbacks[LH_CUR_COUNT] = {
        IDC_ARROW, IDC_SIZEWE, IDC_SIZENS, IDC_SIZENWSE, IDC_SIZENESW
    };

    for (i = 0; i < LH_CUR_COUNT; i++) {
        char path[MAX_PATH * 2];
        HCURSOR h;
        snprintf(path, sizeof(path), "%s\\%s", dir, g_cur_files[i]);
        h = (HCURSOR)LoadImageA(NULL, path, IMAGE_CURSOR, 0, 0, LR_LOADFROMFILE);
        if (h) {
            g_cursors[i] = h;
            g_cursor_custom[i] = 1;
        } else {
            g_cursors[i] = LoadCursorA(NULL, fallbacks[i]);
            g_cursor_custom[i] = 0;
        }
    }

    for (i = 0; i < LH_SND_COUNT; i++) {
        snprintf(g_sound_paths[i], sizeof(g_sound_paths[i]), "%s\\%s", dir, g_snd_files[i]);
    }

    g_winmm = LoadLibraryA("winmm.dll");
    if (g_winmm) {
        g_play_sound = (PlaySoundA_t)(void *)GetProcAddress(g_winmm, "PlaySoundA");
    }
}

void lh_media_shutdown(void)
{
    int i;
    if (g_play_sound) g_play_sound(NULL, NULL, 0);
    if (g_winmm) { FreeLibrary(g_winmm); g_winmm = NULL; g_play_sound = NULL; }
    for (i = 0; i < LH_CUR_COUNT; i++) {
        if (g_cursor_custom[i] && g_cursors[i]) DestroyCursor(g_cursors[i]);
        g_cursors[i] = NULL;
        g_cursor_custom[i] = 0;
    }
}

HCURSOR lh_media_cursor(int cur_id)
{
    if (cur_id < 0 || cur_id >= LH_CUR_COUNT) cur_id = LH_CUR_ARROW;
    return g_cursors[cur_id] ? g_cursors[cur_id] : LoadCursorA(NULL, IDC_ARROW);
}

void lh_media_play_sound(int sound_id)
{
    if (g_muted || !g_play_sound) return;
    if (sound_id < 0 || sound_id >= LH_SND_COUNT) return;
    g_play_sound(g_sound_paths[sound_id], NULL, SND_ASYNC | SND_FILENAME | SND_NODEFAULT);
}

void lh_media_toggle_mute(void) { g_muted = !g_muted; }
int  lh_media_is_muted(void)    { return g_muted; }
