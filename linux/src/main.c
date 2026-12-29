#include "lh_linux.h"
#include "lh_input.h"
#include "lh_compositor.h"
#include "lh_protocol.h"
#include "lh_client.h"
#include "lh_shell.h"
#include "lh_process.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void usage(const char *program)
{
    fprintf(stderr,
            "usage:\n"
            "  %s --self-test\n"
            "  %s --probe /dev/dri/cardN\n"
            "  %s --modeset-test /dev/dri/cardN [seconds]\n"
            "  %s --run /dev/dri/cardN\n"
            "  %s --input-list\n"
            "  %s --input-watch [seconds]\n",
            program, program, program, program, program, program);
}

static int parse_seconds(const char *text, unsigned int *value)
{
    char *end = NULL;
    unsigned long parsed;

    errno = 0;
    parsed = strtoul(text, &end, 10);
    if (errno || end == text || *end || !parsed || parsed > 60)
        return -1;
    *value = (unsigned int)parsed;
    return 0;
}

static int monotonic_ms(int64_t *value)
{
    struct timespec now;

    if (!value) {
        errno = EINVAL;
        return -1;
    }
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return -1;
    if (now.tv_sec < 0 ||
        now.tv_sec > (INT64_MAX - INT64_C(999)) / INT64_C(1000)) {
        errno = EOVERFLOW;
        return -1;
    }
    *value = (int64_t)now.tv_sec * INT64_C(1000) +
             (int64_t)now.tv_nsec / INT64_C(1000000);
    return 0;
}

/*
 * Return 1 while the deadline is active, 0 when expired, and -1 on invalid
 * input. The same absolute deadline is reused after every input event.
 */
static int input_watch_remaining_ms(int64_t deadline, int64_t now,
                                    int *timeout_ms)
{
    int64_t remaining;

    if (!timeout_ms || deadline < 0 || now < 0) {
        errno = EINVAL;
        return -1;
    }
    if (now >= deadline) {
        *timeout_ms = 0;
        return 0;
    }
    remaining = deadline - now;
    if (remaining > INT_MAX)
        remaining = INT_MAX;
    *timeout_ms = (int)remaining;
    return 1;
}

static int print_event(const LhInputEvent *event, void *context)
{
    (void)context;
    printf("INPUT kind=%u code=%u value=%" PRId32 " time_us=%" PRId64 "\n",
           (unsigned)event->kind, (unsigned)event->code,
           event->value, event->time_us);
    return 0;
}

static int input_list(void)
{
    LhInputDevice devices[LH_INPUT_MAX_DEVICES];
    int count = lh_input_discover(devices, LH_INPUT_MAX_DEVICES);
    int i;

    if (count < 0) {
        perror("evdev discovery");
        return 1;
    }
    printf("EVDEV_DEVICE_COUNT=%d\n", count);
    for (i = 0; i < count; ++i) {
        printf("DEVICE path=%s name=%s keyboard=%u pointer=%u\n",
               devices[i].path, devices[i].name,
               devices[i].keyboard, devices[i].pointer);
    }
    lh_input_devices_close(devices, (size_t)count);
    return 0;
}

static int input_has_open_device(const LhInputDevice *devices, int count)
{
    int i;

    for (i = 0; i < count; ++i) {
        if (devices[i].fd >= 0)
            return 1;
    }
    return 0;
}

static int input_watch(unsigned int seconds)
{
    LhInputDevice devices[LH_INPUT_MAX_DEVICES];
    int count;
    int64_t now;
    int64_t deadline;
    int64_t duration_ms;
    int result = 1;

    if (!seconds || seconds > 60) {
        errno = EINVAL;
        perror("input watch duration");
        return 2;
    }

    count = lh_input_discover(devices, LH_INPUT_MAX_DEVICES);
    if (count < 0) {
        perror("evdev discovery");
        return 1;
    }
    if (monotonic_ms(&now) != 0) {
        perror("clock_gettime(CLOCK_MONOTONIC)");
        lh_input_devices_close(devices, (size_t)count);
        return 1;
    }

    duration_ms = (int64_t)seconds * INT64_C(1000);
    if (now > INT64_MAX - duration_ms) {
        errno = EOVERFLOW;
        perror("input watch deadline");
        lh_input_devices_close(devices, (size_t)count);
        return 1;
    }
    deadline = now + duration_ms;

    printf("EVDEV_WATCH_DEVICES=%d duration=%u\n", count, seconds);
    fflush(stdout);

    for (;;) {
        int timeout_ms;
        int active;
        int remaining = input_watch_remaining_ms(deadline, now,
                                                 &timeout_ms);

        if (remaining < 0) {
            perror("input watch deadline");
            break;
        }
        if (remaining == 0) {
            result = 0;
            break;
        }

        active = input_has_open_device(devices, count);
        if (active) {
            if (lh_input_poll(devices, (size_t)count, timeout_ms,
                              print_event, NULL) < 0) {
                perror("evdev poll");
                break;
            }
        } else {
            int rc = poll(NULL, 0, timeout_ms);
            if (rc < 0 && errno != EINTR) {
                perror("poll without input devices");
                break;
            }
        }

        fflush(stdout);
        if (monotonic_ms(&now) != 0) {
            perror("clock_gettime(CLOCK_MONOTONIC)");
            break;
        }
    }

    lh_input_devices_close(devices, (size_t)count);
    return result;
}

static int input_watch_duration_self_test(void)
{
    static const struct {
        int64_t now;
        int expected_active;
        int expected_timeout;
    } cases[] = {
        {0, 1, 10000},
        {1, 1, 9999},
        {5000, 1, 5000},
        {9999, 1, 1},
        {10000, 0, 0},
        {10001, 0, 0}
    };
    size_t i;
    int timeout_ms = -1;
    int active;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        active = input_watch_remaining_ms(10000, cases[i].now,
                                          &timeout_ms);
        if (active != cases[i].expected_active ||
            timeout_ms != cases[i].expected_timeout) {
            fprintf(stderr,
                    "INPUT_WATCH_TIMING_FAIL case=%zu active=%d timeout=%d\n",
                    i, active, timeout_ms);
            return -1;
        }
    }

    /*
     * Model a continuous event stream where poll returns after each 1 ms.
     * Repeated early returns must not move the original 10-second deadline.
     */
    for (i = 0; i < 10000; ++i) {
        active = input_watch_remaining_ms(10000, (int64_t)i,
                                          &timeout_ms);
        if (active != 1 || timeout_ms != (int)(10000 - i)) {
            fprintf(stderr,
                    "INPUT_WATCH_EVENT_FLOOD_FAIL elapsed=%zu timeout=%d\n",
                    i, timeout_ms);
            return -1;
        }
    }
    if (input_watch_remaining_ms(10000, 10000, &timeout_ms) != 0 ||
        timeout_ms != 0) {
        fprintf(stderr, "INPUT_WATCH_EXPIRY_FAIL timeout=%d\n", timeout_ms);
        return -1;
    }

    errno = 0;
    if (input_watch_remaining_ms(-1, 0, &timeout_ms) != -1 ||
        errno != EINVAL) {
        fprintf(stderr, "INPUT_WATCH_INVALID_DEADLINE_FAIL errno=%d\n",
                errno);
        return -1;
    }
    return 0;
}

static int self_test(void)
{
    int failed = 0;

    if (input_watch_duration_self_test() == 0)
        puts("INPUT_WATCH_DURATION_TEST=PASS");
    else {
        puts("INPUT_WATCH_DURATION_TEST=FAIL");
        failed = 1;
    }

    if (lh_drm_self_test() == 0)
        puts("DRM_MEMORY_TEST=PASS");
    else {
        puts("DRM_MEMORY_TEST=FAIL");
        failed = 1;
    }
    if (lh_drm_scanout_copy_self_test() == 0)
        puts("DAMAGE_SCANOUT_TEST=PASS");
    else {
        puts("DAMAGE_SCANOUT_TEST=FAIL");
        failed = 1;
    }
    if (lh_drm_double_buffer_self_test() == 0)
        puts("DOUBLE_BUFFER_PARITY_TEST=PASS");
    else {
        puts("DOUBLE_BUFFER_PARITY_TEST=FAIL");
        failed = 1;
    }
    if (lh_drm_crtc_selection_self_test() == 0)
        puts("DRM_CRTC_SELECTION_TEST=PASS");
    else {
        puts("DRM_CRTC_SELECTION_TEST=FAIL");
        failed = 1;
    }
    if (lh_drm_desktop_input_self_test() == 0)
        puts("DESKTOP_INPUT_ROUTING_TEST=PASS");
    else {
        puts("DESKTOP_INPUT_ROUTING_TEST=FAIL");
        failed = 1;
    }
    if (lh_input_self_test() == 0)
        puts("EVDEV_STREAM_TEST=PASS");
    else {
        puts("EVDEV_STREAM_TEST=FAIL");
        failed = 1;
    }
    if (lh_surface_self_test() == 0)
        puts("SOFTWARE_SURFACE_TEST=PASS");
    else {
        puts("SOFTWARE_SURFACE_TEST=FAIL");
        failed = 1;
    }
    if (lh_compositor_self_test() == 0)
        puts("COMPOSITOR_SCENE_TEST=PASS");
    else {
        puts("COMPOSITOR_SCENE_TEST=FAIL");
        failed = 1;
    }
    if (lh_protocol_queue_self_test() == 0)
        puts("PROTOCOL_QUEUE_TEST=PASS");
    else {
        puts("PROTOCOL_QUEUE_TEST=FAIL");
        failed = 1;
    }
    if (lh_protocol_overflow_self_test() == 0)
        puts("PROTOCOL_OVERFLOW_TEST=PASS");
    else {
        puts("PROTOCOL_OVERFLOW_TEST=FAIL");
        failed = 1;
    }
    if (lh_client_transport_self_test() == 0)
        puts("CLIENT_TRANSPORT_TEST=PASS");
    else {
        puts("CLIENT_TRANSPORT_TEST=FAIL");
        failed = 1;
    }
    if (lh_protocol_self_test() == 0)
        puts("LOCAL_PROTOCOL_TEST=PASS");
    else {
        puts("LOCAL_PROTOCOL_TEST=FAIL");
        failed = 1;
    }
    if (lh_shell_self_test() == 0)
        puts("PLEX_SHELL_TEST=PASS");
    else {
        puts("PLEX_SHELL_TEST=FAIL");
        failed = 1;
    }
    if (lh_process_self_test() == 0)
        puts("PROCESS_SUPERVISOR_TEST=PASS");
    else {
        puts("PROCESS_SUPERVISOR_TEST=FAIL");
        failed = 1;
    }

    puts(failed ? "SELF_TEST=FAIL" : "SELF_TEST=PASS");
    return failed;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--self-test"))
        return self_test();
    if (argc == 2 && !strcmp(argv[1], "--input-list"))
        return input_list();
    if (argc == 3 && !strcmp(argv[1], "--run"))
        return lh_drm_compositor_run(argv[2]);
    if ((argc == 2 || argc == 3) && !strcmp(argv[1], "--input-watch")) {
        unsigned int seconds = 10;

        if (argc == 3 && parse_seconds(argv[2], &seconds) != 0) {
            fprintf(stderr, "seconds must be an integer from 1 to 60\n");
            return 2;
        }
        return input_watch(seconds);
    }
    if (argc == 3 && !strcmp(argv[1], "--probe"))
        return lh_drm_probe(argv[2]);
    if ((argc == 3 || argc == 4) &&
        !strcmp(argv[1], "--modeset-test")) {
        unsigned int seconds = 5;

        if (argc == 4 && parse_seconds(argv[3], &seconds) != 0) {
            fprintf(stderr, "seconds must be an integer from 1 to 60\n");
            return 2;
        }
        return lh_drm_modeset_test(argv[2], seconds);
    }

    usage(argv[0]);
    return 2;
}
