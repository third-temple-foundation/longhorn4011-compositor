#include "lh_process.h"

#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static int supervisor_track(LhProcessSupervisor *supervisor, pid_t pid)
{
    size_t i;

    if (!supervisor || pid <= 0) {
        errno = EINVAL;
        return -1;
    }
    if (supervisor->count >= LH_PROCESS_MAX_CHILDREN) {
        errno = EAGAIN;
        return -1;
    }
    for (i = 0; i < supervisor->count; ++i) {
        if (supervisor->pids[i] == pid) {
            errno = EEXIST;
            return -1;
        }
    }
    supervisor->pids[supervisor->count++] = pid;
    return 0;
}

static void supervisor_remove(LhProcessSupervisor *supervisor, size_t index)
{
    if (index + 1 < supervisor->count) {
        supervisor->pids[index] =
            supervisor->pids[supervisor->count - 1];
    }
    --supervisor->count;
    supervisor->pids[supervisor->count] = 0;
}

static void report_exit(LhProcessExitCallback callback, void *context,
                        pid_t pid, int status)
{
    if (callback)
        callback(pid, status, context);
}

static int monotonic_ms(int64_t *value)
{
    struct timespec now;

    if (!value || clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return -1;
    if (now.tv_sec > INT64_MAX / INT64_C(1000)) {
        errno = EOVERFLOW;
        return -1;
    }
    *value = (int64_t)now.tv_sec * INT64_C(1000) +
             (int64_t)now.tv_nsec / INT64_C(1000000);
    return 0;
}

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
    pid_t pid;
    int rc;

    if (!supervisor || !path || !path[0] || !argv || !argv[0]) {
        errno = EINVAL;
        return -1;
    }
    if (supervisor->count >= LH_PROCESS_MAX_CHILDREN) {
        errno = EAGAIN;
        return -1;
    }

    rc = posix_spawn(&pid, path, NULL, NULL, argv, environ);
    if (rc != 0) {
        errno = rc;
        return -1;
    }
    if (supervisor_track(supervisor, pid) != 0) {
        int saved = errno;
        (void)kill(pid, SIGKILL);
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
            ;
        errno = saved;
        return -1;
    }
    return 0;
}

int lh_process_supervisor_reap(LhProcessSupervisor *supervisor,
                               LhProcessExitCallback callback,
                               void *context)
{
    size_t index;
    int reaped = 0;

    if (!supervisor || supervisor->count > LH_PROCESS_MAX_CHILDREN) {
        errno = EINVAL;
        return -1;
    }

    index = 0;
    while (index < supervisor->count) {
        pid_t pid = supervisor->pids[index];
        int status = 0;
        pid_t rc;

        do {
            rc = waitpid(pid, &status, WNOHANG);
        } while (rc < 0 && errno == EINTR);

        if (rc == 0) {
            ++index;
            continue;
        }
        if (rc == pid) {
            supervisor_remove(supervisor, index);
            report_exit(callback, context, pid, status);
            ++reaped;
            continue;
        }
        if (rc < 0 && errno == ECHILD) {
            supervisor_remove(supervisor, index);
            report_exit(callback, context, pid, -1);
            ++reaped;
            continue;
        }
        return -1;
    }
    return reaped;
}

int lh_process_supervisor_shutdown(LhProcessSupervisor *supervisor,
                                   unsigned int grace_ms,
                                   LhProcessExitCallback callback,
                                   void *context)
{
    size_t i;
    int failed = 0;
    int64_t now = 0;
    int64_t deadline = 0;

    if (!supervisor || supervisor->count > LH_PROCESS_MAX_CHILDREN ||
        grace_ms > 60000u) {
        errno = EINVAL;
        return -1;
    }
    if (!supervisor->count)
        return 0;

    for (i = 0; i < supervisor->count; ++i) {
        if (kill(supervisor->pids[i], SIGTERM) != 0 && errno != ESRCH)
            failed = 1;
    }

    if (monotonic_ms(&now) != 0) {
        failed = 1;
        deadline = 0;
    } else {
        deadline = now + (int64_t)grace_ms;
    }

    while (supervisor->count) {
        struct timespec delay = {0, 10000000L};

        if (lh_process_supervisor_reap(supervisor, callback, context) < 0) {
            failed = 1;
            break;
        }
        if (!supervisor->count)
            return failed ? -1 : 0;
        if (monotonic_ms(&now) != 0) {
            failed = 1;
            break;
        }
        if (now >= deadline)
            break;
        (void)nanosleep(&delay, NULL);
    }

    for (i = 0; i < supervisor->count; ++i) {
        if (kill(supervisor->pids[i], SIGKILL) != 0 && errno != ESRCH)
            failed = 1;
    }

    while (supervisor->count) {
        pid_t pid = supervisor->pids[supervisor->count - 1];
        int status = 0;
        pid_t rc;

        do {
            rc = waitpid(pid, &status, 0);
        } while (rc < 0 && errno == EINTR);

        if (rc == pid) {
            supervisor_remove(supervisor, supervisor->count - 1);
            report_exit(callback, context, pid, status);
        } else if (rc < 0 && errno == ECHILD) {
            supervisor_remove(supervisor, supervisor->count - 1);
            report_exit(callback, context, pid, -1);
        } else {
            failed = 1;
            break;
        }
    }

    if (failed) {
        errno = EIO;
        return -1;
    }
    return 0;
}

typedef struct ProcessTestExit {
    pid_t pids[LH_PROCESS_MAX_CHILDREN + 2u];
    int statuses[LH_PROCESS_MAX_CHILDREN + 2u];
    unsigned int called;
} ProcessTestExit;

static void process_test_exit(pid_t pid, int status, void *context)
{
    ProcessTestExit *result = context;

    if (result->called < LH_PROCESS_MAX_CHILDREN + 2u) {
        result->pids[result->called] = pid;
        result->statuses[result->called] = status;
    }
    ++result->called;
}

int lh_process_self_test(void)
{
    LhProcessSupervisor supervisor;
    ProcessTestExit exits;
    char *arguments[] = {
        (char *)"/bin/sh", (char *)"-c", (char *)"exit 23", NULL
    };
    char *missing_arguments[] = {
        (char *)"/nonexistent/longhorn-test", NULL
    };
    char *sleep_arguments[] = {
        (char *)"/bin/sleep", (char *)"30", NULL
    };
    unsigned int attempt;
    size_t i;
    pid_t child;
    int ready_pipe[2] = {-1, -1};
    char ready = 0;
    ssize_t ready_count;
    struct sigaction ignore_term;
    const char *stage = "init";

    memset(&exits, 0, sizeof(exits));
    lh_process_supervisor_init(&supervisor);

    stage = "spawn-exit-23";
    if (lh_process_supervisor_spawn(&supervisor, "/bin/sh",
                                    arguments) != 0)
        goto fail;
    stage = "spawn-count";
    if (lh_process_supervisor_count(&supervisor) != 1)
        goto fail;

    stage = "reap-exit-23";
    for (attempt = 0; attempt < 200; ++attempt) {
        struct timespec delay = {0, 5000000L};

        if (lh_process_supervisor_reap(&supervisor,
                                       process_test_exit,
                                       &exits) < 0)
            goto fail;
        if (exits.called)
            break;
        (void)nanosleep(&delay, NULL);
    }
    stage = "exit-status-23";
    if (exits.called != 1 || exits.statuses[0] < 0 ||
        !WIFEXITED(exits.statuses[0]) ||
        WEXITSTATUS(exits.statuses[0]) != 23 ||
        lh_process_supervisor_count(&supervisor) != 0)
        goto fail;

    stage = "spawn-missing-executable";
    errno = 0;
    if (lh_process_supervisor_spawn(&supervisor,
            "/nonexistent/longhorn-test", missing_arguments) == 0 ||
        errno != ENOENT ||
        lh_process_supervisor_count(&supervisor) != 0)
        goto fail;

    stage = "create-readiness-pipe";
    if (pipe(ready_pipe) != 0)
        goto fail;
    stage = "fork-termination-child";
    child = fork();
    if (child < 0)
        goto fail;
    if (child == 0) {
        char child_ready = 'R';

        close(ready_pipe[0]);
        memset(&ignore_term, 0, sizeof(ignore_term));
        ignore_term.sa_handler = SIG_IGN;
        sigemptyset(&ignore_term.sa_mask);
        if (sigaction(SIGTERM, &ignore_term, NULL) != 0)
            _exit(126);
        if (write(ready_pipe[1], &child_ready, 1) != 1)
            _exit(125);
        close(ready_pipe[1]);
        for (;;)
            (void)pause();
    }

    close(ready_pipe[1]);
    ready_pipe[1] = -1;
    stage = "wait-child-readiness";
    do {
        ready_count = read(ready_pipe[0], &ready, 1);
    } while (ready_count < 0 && errno == EINTR);
    close(ready_pipe[0]);
    ready_pipe[0] = -1;
    if (ready_count != 1 || ready != 'R') {
        (void)kill(child, SIGKILL);
        while (waitpid(child, NULL, 0) < 0 && errno == EINTR)
            ;
        goto fail;
    }

    stage = "track-termination-child";
    if (supervisor_track(&supervisor, child) != 0) {
        (void)kill(child, SIGKILL);
        while (waitpid(child, NULL, 0) < 0 && errno == EINTR)
            ;
        goto fail;
    }

    stage = "bounded-term-to-kill";
    if (lh_process_supervisor_shutdown(&supervisor, 25,
                                       process_test_exit, &exits) != 0)
        goto fail;
    stage = "verify-kill-and-reap";
    if (lh_process_supervisor_count(&supervisor) != 0 ||
        exits.called != 2 || exits.pids[1] != child ||
        exits.statuses[1] < 0 ||
        !WIFSIGNALED(exits.statuses[1]) ||
        WTERMSIG(exits.statuses[1]) != SIGKILL)
        goto fail;

    /*
     * Exercise the exact configured ceiling, reject the next process before
     * spawning it, then prove normal SIGTERM shutdown reaps every child.
     */
    stage = "fill-process-table";
    for (i = 0; i < LH_PROCESS_MAX_CHILDREN; ++i) {
        if (lh_process_supervisor_spawn(&supervisor, "/bin/sleep",
                                        sleep_arguments) != 0)
            goto fail;
        if (lh_process_supervisor_count(&supervisor) != i + 1)
            goto fail;
    }

    stage = "reject-seventeenth-child";
    errno = 0;
    if (lh_process_supervisor_spawn(&supervisor, "/bin/sleep",
                                    sleep_arguments) == 0 ||
        errno != EAGAIN ||
        lh_process_supervisor_count(&supervisor) !=
            LH_PROCESS_MAX_CHILDREN)
        goto fail;

    stage = "graceful-term-all-children";
    if (lh_process_supervisor_shutdown(&supervisor, 1000,
                                       process_test_exit, &exits) != 0)
        goto fail;
    stage = "verify-all-children-reaped";
    if (lh_process_supervisor_count(&supervisor) != 0 ||
        exits.called != LH_PROCESS_MAX_CHILDREN + 2u)
        goto fail;
    for (i = 2; i < LH_PROCESS_MAX_CHILDREN + 2u; ++i) {
        if (exits.statuses[i] < 0 ||
            !WIFSIGNALED(exits.statuses[i]) ||
            WTERMSIG(exits.statuses[i]) != SIGTERM)
            goto fail;
    }

    stage = "reject-invalid-grace";
    errno = 0;
    if (lh_process_supervisor_shutdown(&supervisor, 60001,
                                       process_test_exit, &exits) == 0 ||
        errno != EINVAL)
        goto fail;
    return 0;

fail:
    fprintf(stderr, "PROCESS_TEST_FAIL=%s errno=%d (%s)\n",
            stage, errno, strerror(errno));
    if (ready_pipe[0] >= 0)
        close(ready_pipe[0]);
    if (ready_pipe[1] >= 0)
        close(ready_pipe[1]);
    (void)lh_process_supervisor_shutdown(&supervisor, 0,
                                         process_test_exit, &exits);
    return 1;
}
