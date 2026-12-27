/* main.c - lh_compositor.exe (Phase 3: Full Authentic Longhorn 4011 Plex Desktop).
 * 240 Hz QPC delta-time animations, F11 borderless fullscreen, live Win32 capture & input
 * forwarding, RSF1 Sidebar + lh_sidebardata.exe (WM_COPYDATA 0x400), Plex Start Menu,
 * authentic Build 4011 cursors & sounds. */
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
static int  g_vsync = 0;         /* 0 = uncapped, 1 = VSync (240 Hz lock on AOC 27G11E) */
static int  g_w = 1280, g_h = 720;
static LhLayer g_layers[LH_MAX_LAYERS];
static int  g_ready;
static int  g_fullscreen;
static WINDOWPLACEMENT g_prev_wp;
static DWORD g_prev_style;

static void update_status(void)
{
    g_comp.backend_name  = g_use_d3d ? "D3D9" : "GDI-SW";
    g_comp.vsync         = g_vsync;
    g_comp.fullscreen    = g_fullscreen;
    g_comp.muted         = lh_media_is_muted();
    g_comp.overlay_dirty = 1;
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

static void toggle_vsync(void)
{
    g_vsync = !g_vsync;
    if (g_use_d3d) d3d9_backend_set_vsync(g_vsync);
    update_status();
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
        if (g_ready && LOWORD(lp) == HTCLIENT) {
            SetCursor(lh_media_cursor(comp_get_cursor(&g_comp)));
            return TRUE;
        }
        break;
    case WM_COPYDATA:
        if (g_ready && lp) {
            const COPYDATASTRUCT *cds = (const COPYDATASTRUCT *)lp;
            if (cds->dwData == (ULONG_PTR)LH_COPYDATA_SIDEBAR &&
                cds->cbData == sizeof(LhSidebarTelemetry) && cds->lpData) {
                comp_on_copydata(&g_comp, (const LhSidebarTelemetry *)cds->lpData);
                return TRUE;
            }
        }
        return FALSE;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        render_frame();
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE: {
        int w = LOWORD(lp), h = HIWORD(lp);
        if (g_ready && wp != SIZE_MINIMIZED && w > 0 && h > 0) {
            g_w = w; g_h = h;
            comp_resize(&g_comp, w, h);
            if (g_use_d3d) d3d9_backend_resize(w, h);
            else gdi_backend_resize(w, h);
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
        if (!g_ready) return 0;
        SetCapture(hwnd);
        comp_mouse_down(&g_comp, (short)LOWORD(lp), (short)HIWORD(lp));
        if (g_comp.want_exit) DestroyWindow(hwnd);
        return 0;
    case WM_MOUSEMOVE:
        if (!g_ready) return 0;
        comp_mouse_move(&g_comp, (short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_LBUTTONUP:
        if (!g_ready) return 0;
        comp_mouse_up(&g_comp, (short)LOWORD(lp), (short)HIWORD(lp));
        ReleaseCapture();
        return 0;
    case WM_RBUTTONDOWN:
        if (!g_ready) return 0;
        comp_mouse_rdown(&g_comp, (short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_RBUTTONUP:
        if (!g_ready) return 0;
        comp_mouse_rup(&g_comp, (short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_MOUSEWHEEL: {
        POINT pt;
        if (!g_ready) return 0;
        pt.x = (short)LOWORD(lp);
        pt.y = (short)HIWORD(lp);
        ScreenToClient(hwnd, &pt);
        comp_mouse_wheel(&g_comp, pt.x, pt.y, wp);
        return 0;
    }
    case WM_SYSKEYDOWN:
        if (g_ready && wp == VK_TAB) {
            comp_cycle_focus(&g_comp);
            return 0;
        }
        break;
    case WM_KEYDOWN:
        if (!g_ready) return 0;
        switch (wp) {
        case VK_F1:  toggle_backend(); return 0;
        case VK_F2:  comp_cycle_focus(&g_comp); return 0;
        case VK_F3:  comp_rescan_windows(&g_comp); return 0;
        case VK_F4:  comp_toggle_anim(&g_comp); return 0;
        case VK_F5:  comp_toggle_sidebar(&g_comp); return 0;
        case VK_F6:  toggle_vsync(); return 0;
        case VK_F7:  comp_toggle_hud(&g_comp); return 0;
        case VK_F8:  lh_media_toggle_mute(); update_status(); return 0;
        case VK_F9:  comp_adjust_alpha(&g_comp, -16); return 0;
        case VK_F10: comp_adjust_alpha(&g_comp, 16); return 0;
        case VK_F11: toggle_fullscreen(); return 0;
        case VK_ESCAPE:
            if (g_comp.start_menu.open) {
                comp_toggle_start_menu(&g_comp);
            } else {
                DestroyWindow(hwnd);
            }
            return 0;
        default:
            comp_forward_key(&g_comp, WM_KEYDOWN, wp, lp);
            return 0;
        }
    case WM_KEYUP:
        if (g_ready) comp_forward_key(&g_comp, WM_KEYUP, wp, lp);
        return 0;
    case WM_CHAR:
        if (g_ready) comp_forward_key(&g_comp, WM_CHAR, wp, lp);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    WNDCLASSA wc;
    MSG msg;
    int running = 1;
    DWORD fps_t0, frames = 0, start_ms;
    LARGE_INTEGER qpc_freq, qpc_prev;
    int force_sw = 0, start_full = 0, dump_startmenu = 0;
    int exit_after_ms = 0;
    char dump_path[MAX_PATH];
    RECT rc;
    (void)prev;

    dump_path[0] = 0;
    if (cmdline) {
        const char *p;
        if (strstr(cmdline, "--sw")) force_sw = 1;
        if (strstr(cmdline, "--vsync")) g_vsync = 1;
        if (strstr(cmdline, "--fullscreen")) start_full = 1;
        if (strstr(cmdline, "--dump-startmenu")) dump_startmenu = 1;
        p = strstr(cmdline, "--dump-frame");
        if (p) {
            p += 12;
            while (*p == ' ' || *p == '=') p++;
            if (*p) {
                int i = 0;
                while (*p && *p != ' ' && i < MAX_PATH - 1) dump_path[i++] = *p++;
                dump_path[i] = 0;
            }
            if (!exit_after_ms) exit_after_ms = 900;
        }
    }

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc   = wndproc;
    wc.hInstance     = inst;
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "Longhorn4011PlexCompositor";
    RegisterClassA(&wc);

    rc.left = 0; rc.top = 0; rc.right = g_w; rc.bottom = g_h;
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);

    g_hwnd = CreateWindowA(wc.lpszClassName,
                           "Longhorn 4011 Plex Desktop Compositor (Phase 3)",
                           WS_OVERLAPPEDWINDOW,
                           CW_USEDEFAULT, CW_USEDEFAULT,
                           rc.right - rc.left, rc.bottom - rc.top,
                           NULL, NULL, inst, NULL);
    if (!g_hwnd) return 1;

    comp_init(&g_comp, g_hwnd, g_w, g_h);
    if (!force_sw && d3d9_backend_init(g_hwnd, g_w, g_h, g_vsync)) {
        g_use_d3d = 1;
    } else {
        gdi_backend_init(g_hwnd, g_w, g_h);
        g_use_d3d = 0;
    }
    ipc_start(&g_ipc, &g_comp);
    g_ready = 1;
    update_status();

    ShowWindow(g_hwnd, show ? show : SW_SHOW);
    UpdateWindow(g_hwnd);
    if (start_full) toggle_fullscreen();
    if (!dump_path[0]) lh_media_play_sound(LH_SND_STARTUP);

    QueryPerformanceFrequency(&qpc_freq);
    QueryPerformanceCounter(&qpc_prev);
    fps_t0 = start_ms = GetTickCount();

    while (running) {
        DWORD now;
        LARGE_INTEGER qpc_now;
        float dt;

        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { running = 0; break; }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!running) break;

        QueryPerformanceCounter(&qpc_now);
        dt = (qpc_freq.QuadPart > 0)
             ? (float)((double)(qpc_now.QuadPart - qpc_prev.QuadPart) / (double)qpc_freq.QuadPart)
             : 0.016f;
        qpc_prev = qpc_now;

        now = GetTickCount();
        comp_tick_anim(&g_comp, dt);
        comp_capture_tick(&g_comp, now);
        render_frame();
        frames++;

        if (now - fps_t0 >= 500u) {
            g_comp.fps = (int)((frames * 1000u) / (now - fps_t0));
            g_comp.overlay_dirty = 1;
            fps_t0 = now;
            frames = 0;
        }

        if (dump_startmenu && !g_comp.start_menu.open && (int)(now - start_ms) >= 550) {
            comp_toggle_start_menu(&g_comp);
            dump_startmenu = 0;
        }

        if (exit_after_ms > 0 && (int)(now - start_ms) >= exit_after_ms) {
            if (dump_path[0]) dump_frame_bmp(dump_path);
            break;
        }

        if (!g_use_d3d) Sleep(1);
    }

    g_ready = 0;
    ipc_stop(&g_ipc);
    if (g_use_d3d) d3d9_backend_shutdown();
    else gdi_backend_shutdown();
    comp_shutdown(&g_comp);
    return 0;
}
