/* lh_sidebardata.c - Out-of-process Sidebar Data Host modeled on Build 4011 SidebarData.exe
 * (SHELL32.DLL ord #233). Receives compositor HWND in decimal ("%lu") on command line,
 * watches parent process via OpenProcess(SYNCHRONIZE), samples real Windows CPU/RAM/Desktop
 * telemetry every 1s, and delivers it over WM_COPYDATA (dwData = 0x400). */
#define _WIN32_WINNT 0x0501
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "sidebardata_proto.h"

static uint64_t ft_to_u64(const FILETIME *ft)
{
    return ((uint64_t)ft->dwHighDateTime << 32) | (uint64_t)ft->dwLowDateTime;
}

static uint32_t sample_cpu_pct(uint64_t *prev_idle, uint64_t *prev_kern, uint64_t *prev_user, int *has_prev)
{
    FILETIME fi, fk, fu;
    uint64_t idle, kern, user;
    if (!GetSystemTimes(&fi, &fk, &fu)) return 0;
    idle = ft_to_u64(&fi);
    kern = ft_to_u64(&fk);
    user = ft_to_u64(&fu);
    if (!*has_prev) {
        *prev_idle = idle;
        *prev_kern = kern;
        *prev_user = user;
        *has_prev = 1;
        return 0;
    }
    {
        uint64_t di = idle - *prev_idle;
        uint64_t dk = kern - *prev_kern;
        uint64_t du = user - *prev_user;
        uint64_t total = dk + du;
        *prev_idle = idle;
        *prev_kern = kern;
        *prev_user = user;
        if (total == 0) return 0;
        if (di >= total) return 0;
        return (uint32_t)(((total - di) * 100ULL) / total);
    }
}

static void sample_ram(LhSidebarTelemetry *t)
{
    MEMORYSTATUSEX ms;
    memset(&ms, 0, sizeof(ms));
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        uint64_t total_mb = ms.ullTotalPhys / (1024ULL * 1024ULL);
        uint64_t avail_mb = ms.ullAvailPhys / (1024ULL * 1024ULL);
        t->ram_total_mb = (uint32_t)total_mb;
        t->ram_used_mb  = (uint32_t)(total_mb > avail_mb ? (total_mb - avail_mb) : 0);
        t->ram_pct      = (uint32_t)ms.dwMemoryLoad;
    }
}

static void sample_desktop_files(LhSidebarTelemetry *t)
{
    wchar_t prof[MAX_PATH], pattern[MAX_PATH + 16];
    WIN32_FIND_DATAW fd;
    HANDLE hf;
    DWORD n;

    t->file_count = 0;
    n = GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;

    wcsncpy(pattern, prof, MAX_PATH - 1);
    pattern[MAX_PATH - 1] = 0;
    wcscat(pattern, L"\\Desktop\\*");

    hf = FindFirstFileW(pattern, &fd);
    if (hf == INVALID_HANDLE_VALUE) return;

    do {
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0)))
            continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)
            continue;
        if (t->file_count < LH_SIDEBAR_MAX_FILES) {
            wcsncpy(t->files[t->file_count], fd.cFileName, 39);
            t->files[t->file_count][39] = 0;
            t->file_count++;
        }
    } while (t->file_count < LH_SIDEBAR_MAX_FILES && FindNextFileW(hf, &fd));

    FindClose(hf);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    HWND parent_hwnd = NULL;
    DWORD parent_pid = 0;
    HANDLE hparent = NULL;
    uint64_t prev_idle = 0, prev_kern = 0, prev_user = 0;
    int has_prev = 0;
    (void)inst; (void)prev; (void)show;

    if (!cmdline || !cmdline[0]) return 1;
    parent_hwnd = (HWND)(uintptr_t)_strtoui64(cmdline, NULL, 10);
    if (!parent_hwnd || !IsWindow(parent_hwnd)) return 2;

    GetWindowThreadProcessId(parent_hwnd, &parent_pid);
    if (parent_pid) hparent = OpenProcess(SYNCHRONIZE, FALSE, parent_pid);

    /* Prime CPU baseline */
    sample_cpu_pct(&prev_idle, &prev_kern, &prev_user, &has_prev);
    Sleep(120);

    for (;;) {
        LhSidebarTelemetry tel;
        COPYDATASTRUCT cds;
        DWORD_PTR res = 0;

        if (!IsWindow(parent_hwnd)) break;
        if (hparent && WaitForSingleObject(hparent, 0) == WAIT_OBJECT_0) break;

        memset(&tel, 0, sizeof(tel));
        tel.magic      = LH_SIDEBARDATA_MAGIC;
        tel.cpu_pct    = sample_cpu_pct(&prev_idle, &prev_kern, &prev_user, &has_prev);
        sample_ram(&tel);
        tel.uptime_sec = GetTickCount() / 1000u;
        sample_desktop_files(&tel);

        cds.dwData = (ULONG_PTR)LH_COPYDATA_SIDEBAR;
        cds.cbData = (DWORD)sizeof(tel);
        cds.lpData = &tel;

        SendMessageTimeoutW(parent_hwnd, WM_COPYDATA, 0, (LPARAM)&cds,
                            SMTO_ABORTIFHUNG | SMTO_NORMAL, 500, &res);

        if (hparent) {
            if (WaitForSingleObject(hparent, 1000) == WAIT_OBJECT_0) break;
        } else {
            Sleep(1000);
        }
    }

    if (hparent) CloseHandle(hparent);
    return 0;
}
