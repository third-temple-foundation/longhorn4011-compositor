/* client_demo.c - lh_client.exe: out-of-process demo client.
 * Creates a 360x240 BGRA32 shared section Local\\LH_Surf_<pid>, connects to
 * \\\\.\\pipe\\LonghornCompositor, sends LH_OP_CREATE and streams ~60 FPS
 * Frutiger-Aero/Plex plasma + uptime bar via LH_OP_UPDATE. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "protocol.h"

#define CW 360
#define CH 240

static volatile LONG g_quit = 0;

static BOOL WINAPI ctrl_handler(DWORD type)
{
    (void)type;
    InterlockedExchange(&g_quit, 1);
    return TRUE;
}

static int read_full(HANDLE h, void *buf, DWORD len)
{
    DWORD got = 0;
    while (got < len) {
        DWORD n = 0;
        if (!ReadFile(h, (char *)buf + got, len - got, &n, NULL) || n == 0) return 0;
        got += n;
    }
    return 1;
}

static int request(HANDLE pipe, LhMsg *m)
{
    DWORD n = 0;
    LhMsg r;
    if (!WriteFile(pipe, m, sizeof(*m), &n, NULL) || n != sizeof(*m)) return -1;
    if (!read_full(pipe, &r, sizeof(r))) return -1;
    return (int)r.flags;
}

static HANDLE connect_pipe(void)
{
    int tries;
    for (tries = 0; tries < 50 && !g_quit; tries++) {
        HANDLE h = CreateFileA(LH_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD mode = PIPE_READMODE_MESSAGE;
            SetNamedPipeHandleState(h, &mode, NULL, NULL);
            return h;
        }
        if (GetLastError() == ERROR_PIPE_BUSY) WaitNamedPipeA(LH_PIPE_NAME, 1000);
        else Sleep(200);
    }
    return INVALID_HANDLE_VALUE;
}

static float g_sin[4096];
static float fsin(double rad)
{
    int i = (int)(rad * (4096.0 / 6.283185307179586)) & 4095;
    return g_sin[i];
}

static uint32_t plasma(int x, int y, double t)
{
    double v = fsin(x * 0.030 + t * 1.9) + fsin(y * 0.040 - t * 1.1)
             + fsin((x + y) * 0.020 + t * 0.8)
             + fsin(sqrt((double)((x - CW / 2) * (x - CW / 2) + (y - CH / 2) * (y - CH / 2))) * 0.045 - t * 2.2);
    double k = (v + 4.0) / 8.0;           /* 0..1 */
    int r = (int)(40 + 150 * k * k);
    int g = (int)(110 + 130 * k);
    int b = (int)(200 + 55 * k);
    /* glossy highlight band */
    if (y < CH / 3) { r += (CH / 3 - y) / 2; g += (CH / 3 - y) / 2; b += (CH / 3 - y) / 3; }
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

int main(int argc, char **argv)
{
    HANDLE map, pipe;
    uint32_t *px;
    char name[64];
    uint32_t id = GetCurrentProcessId();
    LhMsg m;
    DWORD t0 = GetTickCount();
    int frames = 0, pos_x = 420, pos_y = 160;
    int rc;

    if (argc >= 3) { pos_x = atoi(argv[1]); pos_y = atoi(argv[2]); }
    {
        int i;
        for (i = 0; i < 4096; i++) g_sin[i] = (float)sin(i * 6.283185307179586 / 4096.0);
    }
    SetConsoleCtrlHandler(ctrl_handler, TRUE);

    snprintf(name, sizeof(name), LH_SURF_PREFIX "%lu", (unsigned long)id);
    map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, CW * CH * 4, name);
    if (!map) { printf("CreateFileMapping failed %lu\n", (unsigned long)GetLastError()); return 1; }
    px = (uint32_t *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, CW * CH * 4);
    if (!px) { printf("MapViewOfFile failed\n"); CloseHandle(map); return 1; }

    printf("lh_client: surface %s (%dx%d BGRA32)\n", name, CW, CH);
    pipe = connect_pipe();
    if (pipe == INVALID_HANDLE_VALUE) {
        printf("lh_client: cannot connect to %s - start lh_compositor.exe first\n", LH_PIPE_NAME);
        UnmapViewOfFile(px); CloseHandle(map);
        return 1;
    }

    memset(&m, 0, sizeof(m));
    m.opcode = LH_OP_CREATE;
    m.id = id;
    m.left = pos_x;
    m.top = pos_y;
    m.alpha = 255;
    m.width = CW;
    m.height = CH;
    strncpy(m.title, "lh_client plasma", sizeof(m.title) - 1);
    rc = request(pipe, &m);
    if (rc != LH_OK) {
        printf("lh_client: CREATE rejected, status %d\n", rc);
        CloseHandle(pipe); UnmapViewOfFile(px); CloseHandle(map);
        return 1;
    }
    printf("lh_client: created sprite id %lu, streaming. Ctrl+C to quit.\n", (unsigned long)id);

    while (!g_quit) {
        DWORD now = GetTickCount();
        double t = (now - t0) / 1000.0;
        int x, y;
        int bar = (int)((now - t0) / 6 % CW);
        for (y = 0; y < CH; y++)
            for (x = 0; x < CW; x++)
                px[y * CW + x] = plasma(x, y, t);
        /* live uptime bar along the bottom */
        for (y = CH - 14; y < CH - 4; y++)
            for (x = 4; x < CW - 4; x++)
                px[y * CW + x] = (x - 4 < bar) ? 0xFF78DC5Au : 0xFF1E3C6Eu;

        memset(&m, 0, sizeof(m));
        m.opcode = LH_OP_UPDATE;
        m.id = id;
        m.flags = LH_UPD_REFRESH | LH_UPD_DIRTY;
        if (request(pipe, &m) < 0) { printf("lh_client: compositor disconnected\n"); break; }
        frames++;
        if (frames % 300 == 0) printf("lh_client: %d frames, uptime %.1fs\n", frames, t);
        Sleep(16);
    }

    memset(&m, 0, sizeof(m));
    m.opcode = LH_OP_DESTROY;
    m.id = id;
    request(pipe, &m);
    CloseHandle(pipe);
    UnmapViewOfFile(px);
    CloseHandle(map);
    printf("lh_client: destroyed sprite, exit.\n");
    return 0;
}
