/* ipc.c - background named pipe server, one thread per client connection.
 * Each client owns the sprites it created; when its pipe breaks they are dropped. */
#include "ipc.h"
#include "protocol.h"
#include <string.h>

#define LH_MAX_OWNED 32

typedef struct ClientCtx {
    IpcServer *srv;
    HANDLE     pipe;
} ClientCtx;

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

static int write_full(HANDLE h, const void *buf, DWORD len)
{
    DWORD put = 0;
    while (put < len) {
        DWORD n = 0;
        if (!WriteFile(h, (const char *)buf + put, len - put, &n, NULL) || n == 0) return 0;
        put += n;
    }
    return 1;
}

static void own_add(uint32_t *ids, int *n, uint32_t id)
{
    int i;
    for (i = 0; i < *n; i++) if (ids[i] == id) return;
    if (*n < LH_MAX_OWNED) ids[(*n)++] = id;
}

static void own_remove(uint32_t *ids, int *n, uint32_t id)
{
    int i;
    for (i = 0; i < *n; i++)
        if (ids[i] == id) { ids[i] = ids[--(*n)]; return; }
}

static DWORD WINAPI client_thread(LPVOID param)
{
    ClientCtx *ctx = (ClientCtx *)param;
    Compositor *c = ctx->srv->comp;
    uint32_t owned[LH_MAX_OWNED];
    int nowned = 0;

    InterlockedIncrement(&ctx->srv->clients);
    for (;;) {
        LhMsg m, r;
        int status;
        memset(&m, 0, sizeof(m));
        if (!read_full(ctx->pipe, &m, sizeof(m))) break;
        switch (m.opcode) {
        case LH_OP_CREATE:
            status = comp_remote_create(c, &m);
            if (status == LH_OK) own_add(owned, &nowned, m.id);
            break;
        case LH_OP_DESTROY:
            status = comp_remote_destroy(c, m.id);
            own_remove(owned, &nowned, m.id);
            break;
        case LH_OP_UPDATE:    status = comp_remote_update(c, &m); break;
        case LH_OP_ZORDER:    status = comp_remote_zorder(c, &m); break;
        case LH_OP_SHOW:      status = comp_remote_show(c, &m); break;
        case LH_OP_SET_ALPHA: status = comp_remote_alpha(c, &m); break;
        case LH_OP_PING:      status = LH_OK; break;
        default:              status = LH_ERR_BAD_OPCODE; break;
        }
        r = m;
        r.flags = (uint32_t)status;
        if (!write_full(ctx->pipe, &r, sizeof(r))) break;
    }
    comp_remote_drop_owner(c, owned, nowned);
    FlushFileBuffers(ctx->pipe);
    DisconnectNamedPipe(ctx->pipe);
    CloseHandle(ctx->pipe);
    InterlockedDecrement(&ctx->srv->clients);
    HeapFree(GetProcessHeap(), 0, ctx);
    return 0;
}

static DWORD WINAPI server_thread(LPVOID param)
{
    IpcServer *s = (IpcServer *)param;
    while (WaitForSingleObject(s->stop_event, 0) != WAIT_OBJECT_0) {
        HANDLE pipe = CreateNamedPipeA(LH_PIPE_NAME,
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES, 4096, 4096, 0, NULL);
        HANDLE th;
        ClientCtx *ctx;
        int connected = 0;
        if (pipe == INVALID_HANDLE_VALUE) { Sleep(100); continue; }
        /* blocking accept; ipc_stop() wakes it with a dummy self-connection */
        if (ConnectNamedPipe(pipe, NULL) || GetLastError() == ERROR_PIPE_CONNECTED)
            connected = 1;
        if (!connected) { CloseHandle(pipe); continue; }

        ctx = (ClientCtx *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*ctx));
        if (!ctx) { DisconnectNamedPipe(pipe); CloseHandle(pipe); continue; }
        ctx->srv = s;
        ctx->pipe = pipe;
        th = CreateThread(NULL, 0, client_thread, ctx, 0, NULL);
        if (th) CloseHandle(th);
        else { DisconnectNamedPipe(pipe); CloseHandle(pipe); HeapFree(GetProcessHeap(), 0, ctx); }
    }
    s->running = 0;
    return 0;
}

int ipc_start(IpcServer *s, Compositor *c)
{
    memset(s, 0, sizeof(*s));
    s->comp = c;
    s->stop_event = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!s->stop_event) return 0;
    s->running = 1;
    s->thread = CreateThread(NULL, 0, server_thread, s, 0, NULL);
    return s->thread != NULL;
}

void ipc_stop(IpcServer *s)
{
    if (s->stop_event) SetEvent(s->stop_event);
    if (s->thread) {
        /* unblock the blocking ConnectNamedPipe */
        int tries;
        for (tries = 0; tries < 40 && WaitForSingleObject(s->thread, 50) == WAIT_TIMEOUT; tries++) {
            HANDLE wake = CreateFileA(LH_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
            if (wake != INVALID_HANDLE_VALUE) CloseHandle(wake);
        }
        WaitForSingleObject(s->thread, 2000);
        CloseHandle(s->thread);
        s->thread = NULL;
    }
    if (s->stop_event) { CloseHandle(s->stop_event); s->stop_event = NULL; }
}
