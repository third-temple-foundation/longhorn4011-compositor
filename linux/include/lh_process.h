#ifndef LH_PROCESS_H
#define LH_PROCESS_H

#include <stddef.h>
#include <sys/types.h>

#define LH_PROCESS_MAX_CHILDREN 16u

typedef struct LhProcessSupervisor {
    pid_t pids[LH_PROCESS_MAX_CHILDREN];
    size_t count;
} LhProcessSupervisor;

typedef void (*LhProcessExitCallback)(pid_t pid, int wait_status,
                                      void *context);

void lh_process_supervisor_init(LhProcessSupervisor *supervisor);
size_t lh_process_supervisor_count(const LhProcessSupervisor *supervisor);
int lh_process_supervisor_spawn(LhProcessSupervisor *supervisor,
                                const char *path, char *const argv[]);
int lh_process_supervisor_reap(LhProcessSupervisor *supervisor,
                               LhProcessExitCallback callback,
                               void *context);
int lh_process_supervisor_shutdown(LhProcessSupervisor *supervisor,
                                   unsigned int grace_ms,
                                   LhProcessExitCallback callback,
                                   void *context);
int lh_process_self_test(void);

#endif
