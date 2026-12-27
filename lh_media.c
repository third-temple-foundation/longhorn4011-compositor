/* lh_media.c - Authentic Build 4011 Cursors (3 schemes) & System Sounds (8 .wavs). */
#include "lh_media.h"
#include <stdio.h>
#include <string.h>

typedef BOOL (WINAPI *PFN_PlaySoundA)(LPCSTR pszSound, HMODULE hmod, DWORD fdwSound);
typedef UINT (WINAPI *PFN_waveOutGetVolume)(HANDLE hwo, LPDWORD pdwVolume);

static HMODULE              g_winmm = NULL;
static PFN_PlaySoundA       g_play_sound = NULL;
static PFN_waveOutGetVolume g_wave_get_vol = NULL;
static HCURSOR              g_cursors[LH_CURSCHEME_COUNT][LH_CUR_COUNT];
static int                  g_cur_scheme = LH_CURSCHEME_DEFAULT;
static char                 g_sounds[LH_SND_COUNT][MAX_PATH];
static int                  g_muted = 0;

static const char *g_cur_files[LH_CURSCHEME_COUNT][LH_CUR_COUNT] = {
    { "assets\\cursors\\arrow.cur",    "assets\\cursors\\sizewe.cur",    "assets\\cursors\\sizens.cur",    "assets\\cursors\\sizenwse.cur",    "assets\\cursors\\sizenesw.cur" },
    { "assets\\cursors\\3d_arrow.cur", "assets\\cursors\\3d_sizewe.cur", "assets\\cursors\\3d_sizens.cur", "assets\\cursors\\3d_sizenwse.cur", "assets\\cursors\\3d_sizenesw.cur" },
    { "assets\\cursors\\lg_arrow.cur", "assets\\cursors\\lg_sizewe.cur", "assets\\cursors\\lg_sizens.cur", "assets\\cursors\\lg_sizenwse.cur", "assets\\cursors\\lg_sizenesw.cur" },
};

static const char *g_scheme_names[LH_CURSCHEME_COUNT] = {
    "Longhorn Default",
    "3D White (4011)",
    "Large (4011)"
};

static LPCSTR g_cur_fallback[LH_CUR_COUNT] = {
    IDC_ARROW, IDC_SIZEWE, IDC_SIZENS, IDC_SIZENWSE, IDC_SIZENESW
};

static const char *g_snd_files[LH_SND_COUNT] = {
    "assets\\sounds\\startup.wav",
    "assets\\sounds\\menu.wav",
    "assets\\sounds\\minimize.wav",
    "assets\\sounds\\restore.wav",
    "assets\\sounds\\ding.wav",
    "assets\\sounds\\logoff.wav",
    "assets\\sounds\\balloon.wav",
    "assets\\sounds\\critical.wav"
};

void lh_media_init(const char *base_dir)
{
    int s, i;
    char full[MAX_PATH];

    g_winmm = LoadLibraryA("winmm.dll");
    if (g_winmm) {
        g_play_sound   = (PFN_PlaySoundA)(void *)GetProcAddress(g_winmm, "PlaySoundA");
        g_wave_get_vol = (PFN_waveOutGetVolume)(void *)GetProcAddress(g_winmm, "waveOutGetVolume");
    }

    for (s = 0; s < LH_CURSCHEME_COUNT; s++) {
        for (i = 0; i < LH_CUR_COUNT; i++) {
            g_cursors[s][i] = NULL;
            if (base_dir && base_dir[0])
                _snprintf(full, sizeof(full) - 1, "%s\\%s", base_dir, g_cur_files[s][i]);
            else
                _snprintf(full, sizeof(full) - 1, "%s", g_cur_files[s][i]);
            full[sizeof(full) - 1] = '\0';
            g_cursors[s][i] = LoadCursorFromFileA(full);
            if (!g_cursors[s][i])
                g_cursors[s][i] = LoadCursorA(NULL, g_cur_fallback[i]);
        }
    }

    for (i = 0; i < LH_SND_COUNT; i++) {
        if (base_dir && base_dir[0])
            _snprintf(g_sounds[i], sizeof(g_sounds[i]) - 1, "%s\\%s", base_dir, g_snd_files[i]);
        else
            _snprintf(g_sounds[i], sizeof(g_sounds[i]) - 1, "%s", g_snd_files[i]);
        g_sounds[i][sizeof(g_sounds[i]) - 1] = '\0';
    }
}

void lh_media_shutdown(void)
{
    if (g_play_sound) g_play_sound(NULL, NULL, 0);
    if (g_winmm) {
        FreeLibrary(g_winmm);
        g_winmm = NULL;
        g_play_sound = NULL;
        g_wave_get_vol = NULL;
    }
}

void lh_media_set_cursor_scheme(int scheme)
{
    if (scheme < 0) scheme = 0;
    if (scheme >= LH_CURSCHEME_COUNT) scheme = LH_CURSCHEME_COUNT - 1;
    g_cur_scheme = scheme;
}

int lh_media_get_cursor_scheme(void) { return g_cur_scheme; }

const char *lh_media_cursor_scheme_name(int scheme)
{
    if (scheme < 0 || scheme >= LH_CURSCHEME_COUNT) return g_scheme_names[0];
    return g_scheme_names[scheme];
}

HCURSOR lh_media_cursor(int cur_id)
{
    if (cur_id < 0 || cur_id >= LH_CUR_COUNT) cur_id = LH_CUR_ARROW;
    return g_cursors[g_cur_scheme][cur_id] ? g_cursors[g_cur_scheme][cur_id] : LoadCursorA(NULL, IDC_ARROW);
}

void lh_media_play_sound(int sound_id)
{
    if (g_muted || !g_play_sound) return;
    if (sound_id < 0 || sound_id >= LH_SND_COUNT) return;
    if (!g_sounds[sound_id][0]) return;
    g_play_sound(g_sounds[sound_id], NULL, 0x00020001u | 0x00000002u); /* SND_FILENAME|SND_ASYNC|SND_NODEFAULT */
}

void lh_media_set_muted(int muted) { g_muted = muted ? 1 : 0; }
void lh_media_toggle_mute(void)    { g_muted = !g_muted; }
int  lh_media_is_muted(void)       { return g_muted; }

int lh_media_get_system_volume_pct(void)
{
    DWORD vol = 0xFFFFFFFFu;
    if (g_muted) return 0;
    if (g_wave_get_vol && g_wave_get_vol(NULL, &vol) == 0) {
        unsigned int l = vol & 0xFFFFu;
        unsigned int r = (vol >> 16) & 0xFFFFu;
        return (int)(((l + r) * 100u) / 131070u);
    }
    return 100;
}
