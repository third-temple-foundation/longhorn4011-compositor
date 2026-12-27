/* win_capture.h - Live Windows 11 top-level Win32 window enumeration, PrintWindow capture & HICON extraction. */
#ifndef LH_WIN_CAPTURE_H
#define LH_WIN_CAPTURE_H

#include <windows.h>
#include <stdint.h>

#define LH_MAX_WINCAP 32

typedef struct WinCapInfo {
    HWND    hwnd;
    wchar_t title[128];
    int     x, y, w, h;
} WinCapInfo;

void wincap_init(void);
void wincap_shutdown(void);

/* Enumerate real visible non-minimized non-cloaked top-level Win32 windows. */
int  wincap_enumerate(HWND self_hwnd, WinCapInfo *out, int max_out);

/* Capture live pixels of hwnd into *out_px (realloc'd BGRA32, opaque alpha). Returns 1 on success. */
int  wincap_capture(HWND hwnd, uint32_t **out_px, int *out_w, int *out_h);

/* Extract real 16x16 BGRA32 app icon from hwnd via WM_GETICON / GCLP_HICONSM with clean alpha recovery. */
int  wincap_get_icon(HWND hwnd, uint32_t out_icon[16 * 16]);

#endif
