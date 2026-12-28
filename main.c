/* main.c - lh_compositor.exe (Phase 4 & 5: Full Authentic Longhorn 4011 Plex Desktop Shell).
 * Default VSync (240 Hz lock), reversible fullscreen Windows taskbar hiding (with atexit +
 * crash handler restoration; never touches registry), live Win32 capture & child-control
 * input forwarding, real Desktop icons + Plex context menus, RSF1 Sidebar + lh_sidebardata.exe,
 * Full Plex Start Menu, msgina.dll Logoff dialog, persistent Settings Panel, and WinFS Local Search. */
#include <windows.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "compositor.h"
#include "ipc.h"
#include "d3d9_backend.h"
#include "gdi_backend.h"
#include "plex_theme.h"

static Compositor g_comp;
static IpcServer  g_ipc;
static HWND g_hwnd;
static int  g_use_d3d;
static int  g_vsync = 1;         /* Default: VSync ON (240 Hz lock on AOC 27G11E) */
static int  g_w = 1280, g_h = 720;
static LhLayer g_layers[LH_MAX_LAYERS];
static int  g_ready;
static int  g_fullscreen;
static int  g_taskbar_hidden;
static WINDOWPLACEMENT g_prev_wp;
static DWORD g_prev_style;

/* ---- Safe, Reversible Windows Taskbar Hide/Restore (NEVER touches registry) ---- */
static void restore_win_taskbar(void)
{
    if (!g_taskbar_hidden) return;
    {
        HWND tb = FindWindowA("Shell_TrayWnd", NULL);
        HWND tb2 = FindWindowA("Shell_SecondaryTrayWnd", NULL);
        if (tb)  ShowWindow(tb, SW_SHOW);
        if (tb2) ShowWindow(tb2, SW_SHOW);
    }
    g_taskbar_hidden = 0;
}

static void sync_win_taskbar(void)
{
    int want_hide = (g_fullscreen && g_comp.cfg.hide_win_taskbar) ? 1 : 0;
    if (want_hide && !g_taskbar_hidden) {
        HWND tb = FindWindowA("Shell_TrayWnd", NULL);
        HWND tb2 = FindWindowA("Shell_SecondaryTrayWnd", NULL);
        if (tb)  ShowWindow(tb, SW_HIDE);
        if (tb2) ShowWindow(tb2, SW_HIDE);
        g_taskbar_hidden = 1;
    } else if (!want_hide && g_taskbar_hidden) {
        restore_win_taskbar();
    }
}

static BOOL WINAPI ctrl_handler(DWORD sig)
{
    (void)sig;
    restore_win_taskbar();
    return FALSE;
}

static LONG WINAPI crash_handler(EXCEPTION_POINTERS *ep)
{
    (void)ep;
    restore_win_taskbar();
    return EXCEPTION_CONTINUE_SEARCH;
}

static void update_status(void)
{
    g_comp.backend_name  = g_use_d3d ? "D3D9" : "GDI-SW";
    g_comp.vsync         = g_vsync;
    g_comp.fullscreen    = g_fullscreen;
    g_comp.muted         = lh_media_is_muted();
    g_comp.overlay_dirty = 1;
}

static void sync_pacing(void)
{
    g_vsync = (g_comp.cfg.frame_pacing == LH_PACE_VSYNC) ? 1 : 0;
    if (g_use_d3d) d3d9_backend_set_vsync(g_vsync);
    update_status();
}

static void render_frame(void)
{
    int n;
    if (!g_ready) return;
    n = comp_build_layers(&g_comp, g_layers, LH_MAX_LAYERS);
    if (g_use_d3d) {
        int r = d3d9_backend_draw(g_layers, n, g_w, g_h, PLEX_BACKGROUND);
        if (r < 0) {
            d3d9_backend_shutdown();
            g_use_d3d = 0;
            gdi_backend_init(g_hwnd, g_w, g_h);
            update_status();
        }
    } else {
        gdi_backend_draw(g_layers, n, g_w, g_h, PLEX_BACKGROUND);
    }
}

static void toggle_backend(void)
{
    if (g_use_d3d) {
        d3d9_backend_shutdown();
        g_use_d3d = 0;
        gdi_backend_init(g_hwnd, g_w, g_h);
    } else {
        gdi_backend_shutdown();
        if (d3d9_backend_init(g_hwnd, g_w, g_h, g_vsync)) {
            g_use_d3d = 1;
        } else {
            gdi_backend_init(g_hwnd, g_w, g_h);
        }
    }
    update_status();
}

static void cycle_pacing(void)
{
    g_comp.cfg.frame_pacing = (g_comp.cfg.frame_pacing + 1) % LH_PACE_COUNT;
    lh_config_save(&g_comp.cfg, plex_get_base_dir());
    sync_pacing();
}

static void toggle_fullscreen(void)
{
    if (!g_fullscreen) {
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        g_prev_style = (DWORD)GetWindowLongPtrA(g_hwnd, GWL_STYLE);
        g_prev_wp.length = sizeof(g_prev_wp);
        GetWindowPlacement(g_hwnd, &g_prev_wp);
        if (GetMonitorInfoA(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
            SetWindowLongPtrA(g_hwnd, GWL_STYLE, (LONG_PTR)((g_prev_style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP));
            SetWindowPos(g_hwnd, HWND_TOP,
                         mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            g_fullscreen = 1;
        }
    } else {
        SetWindowLongPtrA(g_hwnd, GWL_STYLE, (LONG_PTR)(g_prev_style | WS_OVERLAPPEDWINDOW));
        SetWindowPlacement(g_hwnd, &g_prev_wp);
        SetWindowPos(g_hwnd, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_fullscreen = 0;
    }
    sync_win_taskbar();
    update_status();
}

static void dump_frame_bmp(const char *path)
{
    uint32_t *buf = (uint32_t *)malloc((size_t)g_w * (size_t)g_h * 4);
    FILE *fp;
    int n, y;
    BITMAPFILEHEADER bf;
    BITMAPINFOHEADER bi;
    if (!buf) return;
    n = comp_build_layers(&g_comp, g_layers, LH_MAX_LAYERS);
    comp_raster_layers(buf, g_w, g_h, g_layers, n, PLEX_BACKGROUND);
    fp = fopen(path, "wb");
    if (fp) {
        memset(&bf, 0, sizeof(bf));
        memset(&bi, 0, sizeof(bi));
        bf.bfType = 0x4D42;
        bf.bfOffBits = sizeof(bf) + sizeof(bi);
        bf.bfSize = bf.bfOffBits + (DWORD)(g_w * g_h * 4);
        bi.biSize = sizeof(bi);
        bi.biWidth = g_w;
        bi.biHeight = g_h;
        bi.biPlanes = 1;
        bi.biBitCount = 32;
        bi.biCompression = BI_RGB;
        bi.biSizeImage = (DWORD)(g_w * g_h * 4);
        fwrite(&bf, 1, sizeof(bf), fp);
        fwrite(&bi, 1, sizeof(bi), fp);
        for (y = g_h - 1; y >= 0; y--)
            fwrite(buf + y * g_w, 4, (size_t)g_w, fp);
        fclose(fp);
    }
    free(buf);
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(lh_media_cursor(comp_get_cursor(&g_comp)));
            return TRUE;
        }
        break;
    case WM_COPYDATA: {
        const COPYDATASTRUCT *cds = (const COPYDATASTRUCT *)lp;
        if (cds && cds->dwData == LH_COPYDATA_SIDEBAR &&
            cds->cbData == sizeof(LhSidebarTelemetry) && cds->lpData) {
            comp_on_copydata(&g_comp, (const LhSidebarTelemetry *)cds->lpData);
            return TRUE;
        }
        break;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) {
            int nw = LOWORD(lp), nh = HIWORD(lp);
            if (nw > 0 && nh > 0 && (nw != g_w || nh != g_h)) {
                g_w = nw; g_h = nh;
                if (g_ready) {
                    comp_resize(&g_comp, g_w, g_h);
                    if (g_use_d3d) {
                        if (!d3d9_backend_resize(g_w, g_h)) {
                            d3d9_backend_shutdown();
                            g_use_d3d = 0;
                            gdi_backend_init(g_hwnd, g_w, g_h);
                            update_status();
                        }
                    } else {
                        gdi_backend_resize(g_w, g_h);
                    }
                }
            }
        }
        return 0;
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        comp_mouse_down(&g_comp, (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
        if (g_comp.want_pacing_sync) { g_comp.want_pacing_sync = 0; sync_pacing(); }
        if (g_comp.want_taskbar_sync) { g_comp.want_taskbar_sync = 0; sync_win_taskbar(); }
        if (g_comp.want_lock) { g_comp.want_lock = 0; LockWorkStation(); }
        if (g_comp.want_exit) { restore_win_taskbar(); PostQuitMessage(0); }
        return 0;
    case WM_MOUSEMOVE:
        comp_mouse_move(&g_comp, (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
        SetCursor(lh_media_cursor(comp_get_cursor(&g_comp)));
        return 0;
    case WM_LBUTTONUP:
        ReleaseCapture();
        comp_mouse_up(&g_comp, (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
        return 0;
    case WM_RBUTTONDOWN:
        comp_mouse_rdown(&g_comp, (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
        return 0;
    case WM_RBUTTONUP:
        comp_mouse_rup(&g_comp, (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
        return 0;
    case WM_MOUSEWHEEL:
        comp_mouse_wheel(&g_comp, (int)(short)LOWORD(lp), (int)(short)HIWORD(lp), wp);
        return 0;
    case WM_SYSKEYDOWN:
        if (wp == VK_TAB) { comp_cycle_focus(&g_comp); return 0; }
        if (wp == VK_F4)  { restore_win_taskbar(); PostQuitMessage(0); return 0; }
        break;
    case WM_KEYDOWN:
        if (wp == 'F' && (GetKeyState(VK_CONTROL) & 0x8000)) { comp_open_winfs(&g_comp); return 0; }
        switch (wp) {
        case VK_ESCAPE:
            if (!comp_close_top_modal(&g_comp)) comp_open_logoff(&g_comp);
            return 0;
        case VK_F1:  toggle_backend(); return 0;
        case VK_F2:  comp_open_settings(&g_comp); return 0;
        case VK_F3:  comp_rescan_windows(&g_comp); lh_media_play_sound(LH_SND_DING); return 0;
        case VK_F4:  comp_toggle_anim(&g_comp); return 0;
        case VK_F5:  comp_toggle_sidebar(&g_comp); return 0;
        case VK_F6:  cycle_pacing(); return 0;
        case VK_F7:  comp_toggle_hud(&g_comp); return 0;
        case VK_F8:  lh_media_toggle_mute(); g_comp.cfg.sounds_enabled = !lh_media_is_muted(); update_status(); return 0;
        case VK_F9:  comp_adjust_alpha(&g_comp, -20); return 0;
        case VK_F10: comp_adjust_alpha(&g_comp, +20); return 0;
        case VK_F11: toggle_fullscreen(); return 0;
        default:
            if (!g_comp.winfs.open && !g_comp.start_menu.open && !g_comp.settings.open && !g_comp.logoff.open)
                comp_forward_key(&g_comp, WM_KEYDOWN, wp, lp);
            return 0;
        }
    case WM_KEYUP:
        if (!g_comp.winfs.open && !g_comp.start_menu.open && !g_comp.settings.open && !g_comp.logoff.open)
            comp_forward_key(&g_comp, WM_KEYUP, wp, lp);
        return 0;
    case WM_CHAR:
        if (!comp_on_char(&g_comp, wp))
            comp_forward_key(&g_comp, WM_CHAR, wp, lp);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        render_frame();
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        restore_win_taskbar();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE prev, LPSTR cmdline, int show)
{
    WNDCLASSA wc;
    RECT wr = { 0, 0, 1280, 720 };
    MSG msg;
    LARGE_INTEGER freq, t_prev, t_now, fps_t0;
    int fps_frames = 0;
    int force_gdi = 0, start_fs = 0, exit_after_ms = 0;
    int open_start = 0, open_settings = 0, open_winfs = 0, open_logoff = 0, open_ctx = 0;
    char dump_path[MAX_PATH];
    DWORD t_start;
    (void)prev;

    atexit(restore_win_taskbar);
    SetConsoleCtrlHandler(ctrl_handler, TRUE);
    SetUnhandledExceptionFilter(crash_handler);

    dump_path[0] = '\0';
    if (cmdline) {
        const char *p;
        if (strstr(cmdline, "--gdi"))           force_gdi = 1;
        if (strstr(cmdline, "--fullscreen"))    start_fs = 1;
        if (strstr(cmdline, "--open-start"))    open_start = 1;
        if (strstr(cmdline, "--open-settings")) open_settings = 1;
        if (strstr(cmdline, "--open-winfs"))    open_winfs = 1;
        if (strstr(cmdline, "--open-logoff"))   open_logoff = 1;
        if (strstr(cmdline, "--open-ctx"))      open_ctx = 1;
        p = strstr(cmdline, "--exit-after=");
        if (p) exit_after_ms = atoi(p + 13);
        p = strstr(cmdline, "--dump-bmp=");
        if (p) {
            int i = 0;
            p += 11;
            while (p[i] && p[i] != ' ' && p[i] != '\t' && i < MAX_PATH - 1) {
                dump_path[i] = p[i]; i++;
            }
            dump_path[i] = '\0';
        }
    }

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc   = wndproc;
    wc.hInstance     = hinst;
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "LH4011PlexCompositor";
    RegisterClassA(&wc);

    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
    g_hwnd = CreateWindowA(wc.lpszClassName,
                           "Longhorn 4011 Plex Desktop Shell (Phase 4 & 5)",
                           WS_OVERLAPPEDWINDOW,
                           CW_USEDEFAULT, CW_USEDEFAULT,
                           wr.right - wr.left, wr.bottom - wr.top,
                           NULL, NULL, hinst, NULL);
    if (!g_hwnd) return 1;

    comp_init(&g_comp, g_hwnd, g_w, g_h);
    g_vsync = (g_comp.cfg.frame_pacing == LH_PACE_VSYNC) ? 1 : 0;

    if (!force_gdi && d3d9_backend_init(g_hwnd, g_w, g_h, g_vsync)) {
        g_use_d3d = 1;
    } else {
        g_use_d3d = 0;
        gdi_backend_init(g_hwnd, g_w, g_h);
    }
    g_ready = 1;
    update_status();

    ipc_start(&g_ipc, &g_comp);
    ShowWindow(g_hwnd, show ? show : SW_SHOW);
    UpdateWindow(g_hwnd);
    if (start_fs) toggle_fullscreen();
    if (open_start)    comp_toggle_start_menu(&g_comp);
    if (open_settings) comp_open_settings(&g_comp);
    if (open_winfs)    comp_open_winfs(&g_comp);
    if (open_logoff)   comp_open_logoff(&g_comp);
    if (open_ctx)      comp_mouse_rdown(&g_comp, 420, 260);
    if (!exit_after_ms) lh_media_play_sound(LH_SND_STARTUP);

    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t_prev);
    fps_t0 = t_prev;
    t_start = GetTickCount();

    for (;;) {
        DWORD now_ms;
        float dt;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) goto done;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        now_ms = GetTickCount();
        QueryPerformanceCounter(&t_now);
        dt = (freq.QuadPart > 0) ? (float)((double)(t_now.QuadPart - t_prev.QuadPart) / (double)freq.QuadPart) : 0.016f;
        t_prev = t_now;

        comp_tick_anim(&g_comp, dt);
        comp_capture_tick(&g_comp, now_ms);
        render_frame();
        fps_frames++;

        if (g_comp.cfg.frame_pacing == LH_PACE_60FPS) Sleep(15);
        else if (!g_use_d3d && g_vsync) Sleep(4);

        if (freq.QuadPart > 0 && (t_now.QuadPart - fps_t0.QuadPart) >= freq.QuadPart / 2) {
            double sec = (double)(t_now.QuadPart - fps_t0.QuadPart) / (double)freq.QuadPart;
            g_comp.fps = (int)((double)fps_frames / sec + 0.5);
            g_comp.overlay_dirty = 1;
            fps_frames = 0;
            fps_t0 = t_now;
        }
        if (exit_after_ms > 0 && (int)(now_ms - t_start) >= exit_after_ms) {
            if (dump_path[0]) dump_frame_bmp(dump_path);
            break;
        }
    }

done:
    restore_win_taskbar();
    ipc_stop(&g_ipc);
    if (g_use_d3d) d3d9_backend_shutdown();
    else gdi_backend_shutdown();
    comp_shutdown(&g_comp);
    return 0;
}
