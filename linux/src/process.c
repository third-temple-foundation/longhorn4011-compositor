#include "lh_process.h"

#include <errno.h>
#include <stdio.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <string.h>

void lh_process_supervisor_init(LhProcessSupervisor *supervisor)
{
    if (supervisor)
        memset(supervisor, 0, sizeof(*supervisor));
}

size_t lh_process_supervisor_count(const LhProcessSupervisor *supervisor)
{
    return supervisor ? supervisor->count : 0;
}

int lh_process_supervisor_spawn(LhProcessSupervisor *supervisor,
                                const char *path, char *const argv[])
{
    (void)supervisor;
    (void)path;
    (void)argv;
    errno = ENOSYS;
    return -1;
}

int lh_process_supervisor_reap(LhProcessSupervisor *supervisor,
                               LhProcessExitCallback callback,
                               void *context)
{
    (void)supervisor;
    (void)callback;
    (void)context;
    errno = ENOSYS;
    return -1;
}

int lh_process_supervisor_shutdown(LhProcessSupervisor *supervisor,
                                   unsigned int grace_ms,
                                   LhProcessExitCallback callback,
                                   void *context)
{
    (void)supervisor;
    (void)grace_ms;
    (void)callback;
    (void)context;
    errno = ENOSYS;
    return -1;
}

typedef struct ProcessTestExit {
    pid_t pid;
    int status;
    unsigned int called;
} ProcessTestExit;

static void process_test_exit(pid_t pid, int status, void *context)
{
    ProcessTestExit *result = context;

    result->pid = pid;
    result->status = status;
    ++result->called;
}

int lh_process_self_test(void)
{
    LhProcessSupervisor supervisor;
    ProcessTestExit exit_result = {0, 0, 0};
    char *arguments[] = {
        (char *)"/bin/sh", (char *)"-c", (char *)"exit 23", NULL
    };
    unsigned int attempt;

    lh_process_supervisor_init(&supervisor);
    if (lh_process_supervisor_spawn(&supervisor, "/bin/sh",
                                    arguments) != 0) {
        fprintf(stderr, "PROCESS_TEST_RED=spawn errno=%d (%s)\n",
                errno, strerror(errno));
        return 1;
    }
    for (attempt = 0; attempt < 200; ++attempt) {
        struct timespec delay = {0, 5000000L};

        if (lh_process_supervisor_reap(&supervisor,
                                       process_test_exit,
                                       &exit_result) < 0)
            return 1;
        if (exit_result.called)
            break;
        (void)nanosleep(&delay, NULL);
    }
    if (exit_result.called != 1 ||
        !WIFEXITED(exit_result.status) ||
        WEXITSTATUS(exit_result.status) != 23 ||
        lh_process_supervisor_count(&supervisor) != 0)
        return 1;
    return 0;
}
