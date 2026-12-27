/* ipc.h - named pipe server \\\\.\\pipe\\LonghornCompositor */
#ifndef LH_IPC_H
#define LH_IPC_H

#include "compositor.h"

typedef struct IpcServer {
    Compositor *comp;
    HANDLE      thread;
    HANDLE      stop_event;
    volatile LONG clients;
    volatile LONG running;
} IpcServer;

int  ipc_start(IpcServer *s, Compositor *c);
void ipc_stop(IpcServer *s);

#endif
