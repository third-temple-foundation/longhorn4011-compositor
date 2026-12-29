#include "lh_linux.h"
#include "lh_compositor.h"
#include "lh_input.h"
#include "lh_protocol.h"
#include "lh_shell.h"
#include "lh_process.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/inotify.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <drm_fourcc.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

typedef struct DrmPick {
    uint32_t connector_id;
    uint32_t crtc_id;
    drmModeModeInfo mode;
} DrmPick;

typedef struct DrmDisplay {
    int fd;
    uint32_t crtc_id;
    drmModeCrtc *old_crtc;
    uint32_t *old_connectors;
    int old_connector_count;
    uint32_t connector_id;
    uint32_t fb_id;
    uint32_t handle;
    uint32_t pitch;
    uint64_t size;
    void *map;
    uint32_t back_fb_id;
    uint32_t back_handle;
    uint32_t back_pitch;
    uint64_t back_size;
    void *back_map;
    unsigned int front_buffer;
    unsigned int pending_buffer;
    unsigned int page_flip_pending;
    LhRect pending_damage[LH_COMPOSITOR_MAX_DAMAGE];
    size_t pending_damage_count;
    int modeset_active;
    int restore_deferred;
} DrmDisplay;

static int copy_compositor_to_scanout_buffer(const LhCompositor *compositor,
                                              void *map, uint32_t pitch,
                                              uint64_t size,
                                              const LhRect *damage,
                                              size_t damage_count);
static int copy_compositor_to_scanout(const LhCompositor *compositor,
                                      DrmDisplay *display,
                                      const LhRect *damage,
                                      size_t damage_count);
static void page_flip_handler(int fd, unsigned int sequence,
                              unsigned int seconds,
                              unsigned int microseconds, void *user_data);
static int dispatch_page_flip(DrmDisplay *display,
                              drmEventContext *event_context, int timeout_ms);
static int synchronize_back_buffer(const LhCompositor *compositor,
                                   DrmDisplay *display);

static volatile sig_atomic_t g_stop_requested;
static volatile sig_atomic_t g_vt_release_requested;
static volatile sig_atomic_t g_vt_acquire_requested;

static void on_signal(int signo)
{
    (void)signo;
    g_stop_requested = 1;
}

static void on_vt_release(int signo)
{
    (void)signo;
    g_vt_release_requested = 1;
}

static void on_vt_acquire(int signo)
{
    (void)signo;
    g_vt_acquire_requested = 1;
}

static void page_flip_handler(int fd, unsigned int sequence,
                              unsigned int seconds,
                              unsigned int microseconds, void *user_data)
{
    DrmDisplay *display = user_data;

    (void)fd;
    (void)sequence;
    (void)seconds;
    (void)microseconds;
    if (!display || !display->page_flip_pending)
        return;
    display->front_buffer = display->pending_buffer;
    display->page_flip_pending = 0;
}

static int drm_monotonic_ms(int64_t *value);

static int dispatch_page_flip(DrmDisplay *display,
                              drmEventContext *event_context, int timeout_ms)
{
    struct pollfd descriptor;
    int64_t deadline_ms;
    int64_t now_ms;
    int first_poll = 1;
    int rc;

    if (!display || !event_context || timeout_ms < 0) {
        errno = EINVAL;
        return -1;
    }
    if (!display->page_flip_pending)
        return 0;
    if (drm_monotonic_ms(&now_ms) != 0)
        return -1;
    if (now_ms > INT64_MAX - (int64_t)timeout_ms) {
        errno = EOVERFLOW;
        return -1;
    }
    deadline_ms = now_ms + (int64_t)timeout_ms;

    descriptor.fd = display->fd;
    descriptor.events = POLLIN;
    descriptor.revents = 0;
    for (;;) {
        int remaining_ms;

        if (drm_monotonic_ms(&now_ms) != 0)
            return -1;
        if (now_ms >= deadline_ms) {
            if (!first_poll)
                return 0;
            remaining_ms = 0;
        } else {
            remaining_ms = (int)(deadline_ms - now_ms);
        }
        rc = poll(&descriptor, 1, remaining_ms);
        first_poll = 0;
        if (rc < 0 && errno == EINTR)
            continue;
        break;
    }
    if (rc < 0)
        return -1;
    if (rc == 0)
        return 0;
    if (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) {
        errno = EIO;
        return -1;
    }
    if (descriptor.revents & POLLIN)
        return drmHandleEvent(display->fd, event_context);
    return 0;
}

static volatile sig_atomic_t g_page_flip_test_signals;

static void on_page_flip_test_signal(int signo)
{
    (void)signo;
    ++g_page_flip_test_signals;
}

static int drm_monotonic_ms(int64_t *value)
{
    struct timespec now;

    if (!value || clock_gettime(CLOCK_MONOTONIC, &now) != 0)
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

/* Repeated signals must not restart the page-flip poll timeout. */
static int page_flip_eintr_deadline_self_test(void)
{
    int event_pipe[2] = {-1, -1};
    int ready_pipe[2] = {-1, -1};
    int go_pipe[2] = {-1, -1};
    struct sigaction action;
    struct sigaction old_action;
    DrmDisplay display;
    drmEventContext event_context;
    pid_t child = -1;
    pid_t waited;
    int child_status = 0;
    int action_installed = 0;
    int64_t start_ms = 0;
    int64_t end_ms = 0;
    int elapsed_ms = -1;
    char marker = 'R';
    int rc = -1;
    int result = 1;
    const char *stage;

    memset(&display, 0, sizeof(display));
    memset(&event_context, 0, sizeof(event_context));
    event_context.version = DRM_EVENT_CONTEXT_VERSION;
    event_context.page_flip_handler = page_flip_handler;
    display.fd = -1;
    display.page_flip_pending = 1;
    g_page_flip_test_signals = 0;

    stage = "create event pipe";
    if (pipe(event_pipe) != 0)
        goto done;
    stage = "create ready pipe";
    if (pipe(ready_pipe) != 0)
        goto done;
    stage = "create go pipe";
    if (pipe(go_pipe) != 0)
        goto done;

    memset(&action, 0, sizeof(action));
    action.sa_handler = on_page_flip_test_signal;
    sigemptyset(&action.sa_mask);
    stage = "install test signal handler";
    if (sigaction(SIGALRM, &action, &old_action) != 0)
        goto done;
    action_installed = 1;

    stage = "fork signal source";
    child = fork();
    if (child < 0)
        goto done;
    if (child == 0) {
        struct timespec delay = {0, 10000000L};
        pid_t parent = getppid();
        unsigned int i;
        ssize_t count;

        close(event_pipe[0]);
        close(ready_pipe[0]);
        close(go_pipe[1]);
        if (write(ready_pipe[1], &marker, 1) != 1)
            _exit(2);
        do {
            count = read(go_pipe[0], &marker, 1);
        } while (count < 0 && errno == EINTR);
        close(ready_pipe[1]);
        close(go_pipe[0]);
        if (count != 1)
            _exit(3);
        for (i = 0; i < 80; ++i) {
            struct timespec remaining = delay;
            while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR)
                ;
            if (kill(parent, SIGALRM) != 0)
                _exit(4);
        }
        for (;;)
            (void)pause();
    }

    close(ready_pipe[1]);
    ready_pipe[1] = -1;
    close(go_pipe[0]);
    go_pipe[0] = -1;

    stage = "wait for signal source";
    {
        ssize_t count;
        do {
            count = read(ready_pipe[0], &marker, 1);
        } while (count < 0 && errno == EINTR);
        if (count != 1 || marker != 'R')
            goto done;
    }

    display.fd = event_pipe[0];
    stage = "measure start";
    if (drm_monotonic_ms(&start_ms) != 0)
        goto done;
    stage = "start signal source";
    marker = 'G';
    if (write(go_pipe[1], &marker, 1) != 1)
        goto done;
    rc = dispatch_page_flip(&display, &event_context, 60);
    stage = "measure end";
    if (drm_monotonic_ms(&end_ms) != 0)
        goto done;
    elapsed_ms = (int)(end_ms - start_ms);
    stage = "verify timeout result";
    if (rc != 0 || !display.page_flip_pending ||
        g_page_flip_test_signals == 0 || elapsed_ms > 250) {
        fprintf(stderr,
            "PAGE_FLIP_EINTR_DEADLINE_FAIL rc=%d pending=%u signals=%d elapsed_ms=%d\n",
            rc, display.page_flip_pending,
            (int)g_page_flip_test_signals, elapsed_ms);
        goto done;
    }

    (void)kill(child, SIGTERM);
    do {
        waited = waitpid(child, &child_status, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited != child) {
        child = -1;
        fprintf(stderr, "PAGE_FLIP_TEST_CHILD_REAP_FAIL errno=%d\n", errno);
        goto done;
    }
    child = -1;

    {
        struct drm_event_vblank flip_event;

        memset(&flip_event, 0, sizeof(flip_event));
        flip_event.base.type = DRM_EVENT_FLIP_COMPLETE;
        flip_event.base.length = sizeof(flip_event);
        flip_event.user_data = (uint64_t)(uintptr_t)&display;
        display.front_buffer = 0;
        display.pending_buffer = 1;
        display.page_flip_pending = 1;
        stage = "write nonblocking flip event";
        if (write(event_pipe[1], &flip_event, sizeof(flip_event)) !=
            (ssize_t)sizeof(flip_event))
            goto done;
        stage = "dispatch nonblocking flip event";
        rc = dispatch_page_flip(&display, &event_context, 0);
        if (rc != 0 || display.front_buffer != 1 ||
            display.page_flip_pending) {
            fprintf(stderr,
                "PAGE_FLIP_NONBLOCKING_EVENT_FAIL rc=%d front=%u pending=%u\n",
                rc, display.front_buffer, display.page_flip_pending);
            goto done;
        }
    }
    printf("PAGE_FLIP_EINTR_DEADLINE_TEST=PASS elapsed_ms=%d signals=%d\n",
           elapsed_ms, (int)g_page_flip_test_signals);
    result = 0;

done:
    if (child > 0) {
        (void)kill(child, SIGTERM);
        do {
            waited = waitpid(child, &child_status, 0);
        } while (waited < 0 && errno == EINTR);
        if (waited != child) {
            fprintf(stderr, "PAGE_FLIP_TEST_CHILD_REAP_FAIL errno=%d\n", errno);
            result = 1;
        }
    }
    if (action_installed && sigaction(SIGALRM, &old_action, NULL) != 0) {
        perror("restore SIGALRM handler after page-flip test");
        result = 1;
    }
    if (event_pipe[0] >= 0) close(event_pipe[0]);
    if (event_pipe[1] >= 0) close(event_pipe[1]);
    if (ready_pipe[0] >= 0) close(ready_pipe[0]);
    if (ready_pipe[1] >= 0) close(ready_pipe[1]);
    if (go_pipe[0] >= 0) close(go_pipe[0]);
    if (go_pipe[1] >= 0) close(go_pipe[1]);
    if (result != 0 && stage)
        fprintf(stderr, "PAGE_FLIP_EINTR_TEST_SETUP_FAIL stage=%s errno=%d (%s)\n",
                stage, errno, strerror(errno));
    return result;
}

static void print_drm_error(const char *operation, int rc)
{
    int error_number = rc < 0 ? -rc : errno;
    if (error_number <= 0)
        error_number = EIO;
    fprintf(stderr, "%s: %s (rc=%d)\n",
            operation, strerror(error_number), rc);
}

static int crtc_index(const drmModeRes *resources, uint32_t crtc_id)
{
    int i;

    for (i = 0; i < resources->count_crtcs; ++i) {
        if (resources->crtcs[i] == crtc_id)
            return i;
    }
    return -1;
}

static int crtc_is_in_use(int fd, const drmModeRes *resources, uint32_t crtc_id)
{
    int i;

    for (i = 0; i < resources->count_connectors; ++i) {
        drmModeConnector *connector =
            drmModeGetConnector(fd, resources->connectors[i]);
        drmModeEncoder *encoder;
        int in_use = 0;

        if (!connector)
            continue;

        if (connector->encoder_id == 0) {
            drmModeFreeConnector(connector);
            continue;
        }

        encoder = drmModeGetEncoder(fd, connector->encoder_id);
        if (encoder) {
            in_use = encoder->crtc_id == crtc_id;
            drmModeFreeEncoder(encoder);
        }
        drmModeFreeConnector(connector);

        if (in_use)
            return 1;
    }

    return 0;
}

static int select_mode(const drmModeConnector *connector, drmModeModeInfo *out)
{
    int i;
    int selected = -1;
    uint64_t selected_area = 0;

    if (!connector || !out || connector->count_modes <= 0)
        return -1;

    for (i = 0; i < connector->count_modes; ++i) {
        const drmModeModeInfo *mode = &connector->modes[i];
        uint64_t area = (uint64_t)mode->hdisplay * (uint64_t)mode->vdisplay;

        if (mode->type & DRM_MODE_TYPE_PREFERRED) {
            selected = i;
            break;
        }
        if (selected < 0 || area > selected_area) {
            selected = i;
            selected_area = area;
        }
    }

    if (selected < 0)
        return -1;

    *out = connector->modes[selected];
    return 0;
}

static int crtc_has_other_connector(int fd,
                                      const drmModeRes *resources,
                                      uint32_t crtc_id,
                                      uint32_t selected_connector_id)
{
    int i;

    for (i = 0; i < resources->count_connectors; ++i) {
        drmModeConnector *connector;
        drmModeEncoder *encoder;
        int in_use = 0;

        if (resources->connectors[i] == selected_connector_id)
            continue;
        connector = drmModeGetConnector(fd, resources->connectors[i]);
        if (!connector)
            continue;
        if (connector->encoder_id != 0) {
            encoder = drmModeGetEncoder(fd, connector->encoder_id);
            if (encoder) {
                in_use = encoder->crtc_id == crtc_id;
                drmModeFreeEncoder(encoder);
            }
        }
        drmModeFreeConnector(connector);
        if (in_use)
            return 1;
    }
    return 0;
}

static int choose_free_crtc_index(uint32_t possible_crtcs,
                                  uint32_t busy_crtcs,
                                  int crtc_count)
{
    int index;

    if (crtc_count < 0)
        return -1;
    if (crtc_count > 32)
        crtc_count = 32;
    for (index = 0; index < crtc_count; ++index) {
        uint32_t mask = UINT32_C(1) << (unsigned int)index;
        if ((possible_crtcs & mask) && !(busy_crtcs & mask))
            return index;
    }
    return -1;
}

int lh_drm_crtc_selection_self_test(void)
{
    if (choose_free_crtc_index(UINT32_C(0x0f), UINT32_C(0x05), 4) != 1 ||
        choose_free_crtc_index(UINT32_C(0x03), UINT32_C(0x03), 2) != -1 ||
        choose_free_crtc_index(UINT32_C(0x80000000), 0, 32) != 31 ||
        choose_free_crtc_index(UINT32_MAX, UINT32_MAX, 32) != -1 ||
        choose_free_crtc_index(UINT32_C(0x80000000), 0, 31) != -1 ||
        choose_free_crtc_index(UINT32_MAX, 0, 0) != -1)
        return 1;
    return 0;
}

static int select_crtc_for_connector(int fd,
                                     const drmModeRes *resources,
                                     const drmModeConnector *connector,
                                     uint32_t *out_crtc_id)
{
    drmModeEncoder *encoder;
    uint32_t busy_crtcs = 0;
    int i;

    if (!resources || !connector || !out_crtc_id ||
        resources->count_crtcs < 0 || resources->count_crtcs > 32) {
        errno = EINVAL;
        return -1;
    }

    if (connector->encoder_id != 0) {
        encoder = drmModeGetEncoder(fd, connector->encoder_id);
        if (encoder) {
            int active_index = crtc_index(resources, encoder->crtc_id);
            uint32_t active_crtc = encoder->crtc_id;
            drmModeFreeEncoder(encoder);
            if (active_index >= 0 &&
                !crtc_has_other_connector(fd, resources, active_crtc,
                                          connector->connector_id)) {
                *out_crtc_id = active_crtc;
                return 0;
            }
        }
    }

    for (i = 0; i < resources->count_crtcs; ++i) {
        if (crtc_is_in_use(fd, resources, resources->crtcs[i]))
            busy_crtcs |= UINT32_C(1) << (unsigned int)i;
    }

    for (i = 0; i < connector->count_encoders; ++i) {
        int free_index;
        encoder = drmModeGetEncoder(fd, connector->encoders[i]);
        if (!encoder)
            continue;

        free_index = choose_free_crtc_index(encoder->possible_crtcs,
                                            busy_crtcs,
                                            resources->count_crtcs);
        drmModeFreeEncoder(encoder);
        if (free_index >= 0) {
            *out_crtc_id = resources->crtcs[free_index];
            return 0;
        }
    }

    /* Never steal a CRTC that is still routed to another connector. */
    errno = EBUSY;
    return -1;
}

static int select_display(int fd, const drmModeRes *resources, DrmPick *pick)
{
    int i;

    for (i = 0; i < resources->count_connectors; ++i) {
        drmModeConnector *connector =
            drmModeGetConnector(fd, resources->connectors[i]);

        if (!connector)
            continue;

        if (connector->connection == DRM_MODE_CONNECTED &&
            connector->count_modes > 0 &&
            select_crtc_for_connector(fd, resources, connector,
                                      &pick->crtc_id) == 0 &&
            select_mode(connector, &pick->mode) == 0) {
            pick->connector_id = connector->connector_id;
            drmModeFreeConnector(connector);
            return 0;
        }

        drmModeFreeConnector(connector);
    }

    return -1;
}

static int save_old_connectors(DrmDisplay *display,
                              const drmModeRes *resources)
{
    int i;

    display->old_connectors = calloc((size_t)resources->count_connectors,
                                     sizeof(*display->old_connectors));
    if (!display->old_connectors)
        return -1;

    for (i = 0; i < resources->count_connectors; ++i) {
        drmModeConnector *connector =
            drmModeGetConnector(display->fd, resources->connectors[i]);
        drmModeEncoder *encoder;

        if (!connector)
            continue;

        if (connector->encoder_id == 0) {
            drmModeFreeConnector(connector);
            continue;
        }

        encoder = drmModeGetEncoder(display->fd, connector->encoder_id);
        if (encoder) {
            if (encoder->crtc_id == display->crtc_id)
                display->old_connectors[display->old_connector_count++] =
                    connector->connector_id;
            drmModeFreeEncoder(encoder);
        }
        drmModeFreeConnector(connector);
    }

    return 0;
}

static void fill_test_pattern(uint32_t *pixels,
                              uint32_t width,
                              uint32_t height,
                              uint32_t pitch_bytes)
{
    static const uint32_t bars[8] = {
        0x00FFFFFFu, 0x00FFFF00u, 0x0000FFFFu, 0x0000FF00u,
        0x00FF00FFu, 0x00FF0000u, 0x000000FFu, 0x00000000u
    };
    uint32_t pitch_pixels = pitch_bytes / sizeof(uint32_t);
    uint32_t y;
    
    for (y = 0; y < height; ++y) {
        uint32_t x;
        uint32_t *row = pixels + (size_t)y * pitch_pixels;

        for (x = 0; x < width; ++x) {
            uint32_t bar = (uint32_t)(((uint64_t)x * 8u) / width);
            uint32_t color = bars[bar];
            uint32_t fade = height > 1
                ? (uint32_t)(((uint64_t)y * 72u) / (height - 1u))
                : 0u;
            uint32_t r = ((color >> 16) & 255u);
            uint32_t g = ((color >> 8) & 255u);
            uint32_t b = color & 255u;

            r = r > fade ? r - fade : 0;
            g = g > fade ? g - fade : 0;
            b = b > fade ? b - fade : 0;
            row[x] = (r << 16) | (g << 8) | b;
        }
    }
}

int lh_drm_self_test(void)
{
    enum { WIDTH = 8, HEIGHT = 5, PITCH_PIXELS = 11 };
    const uint32_t guard = UINT32_C(0xA5A5A5A5);
    uint32_t storage[HEIGHT * PITCH_PIXELS];
    uint32_t y;

    for (y = 0; y < (uint32_t)(HEIGHT * PITCH_PIXELS); ++y)
        storage[y] = guard;

    fill_test_pattern(storage, WIDTH, HEIGHT, PITCH_PIXELS * sizeof(uint32_t));

    for (y = 0; y < HEIGHT; ++y) {
        uint32_t x;
        for (x = WIDTH; x < PITCH_PIXELS; ++x) {
            if (storage[y * PITCH_PIXELS + x] != guard)
                return 1;
        }
    }

    if (storage[0] != 0x00FFFFFFu)
        return 1;
    if (storage[WIDTH - 1] != 0x00000000u)
        return 1;

    return 0;
}

int lh_drm_scanout_copy_self_test(void)
{
    enum { WIDTH = 4, HEIGHT = 3, SOURCE_STRIDE = 5,
           DEST_PITCH_PIXELS = 7 };
    const uint32_t guard = UINT32_C(0xA5A5A5A5);
    LhCompositor compositor;
    DrmDisplay display;
    uint32_t source[HEIGHT * SOURCE_STRIDE];
    uint32_t destination[HEIGHT * DEST_PITCH_PIXELS];
    uint32_t secondary[HEIGHT * DEST_PITCH_PIXELS];
    LhRect damage = {1, 1, 2, 1};
    uint32_t y, x;
    int result = 1;

    memset(&compositor, 0, sizeof(compositor));
    memset(&display, 0, sizeof(display));
    for (y = 0; y < HEIGHT * SOURCE_STRIDE; ++y)
        source[y] = UINT32_C(0x00100000) + y;
    for (y = 0; y < HEIGHT * DEST_PITCH_PIXELS; ++y) {
        destination[y] = guard;
        secondary[y] = guard;
    }

    compositor.output.width = WIDTH;
    compositor.output.height = HEIGHT;
    compositor.output.stride = SOURCE_STRIDE;
    compositor.output.pixels = source;
    display.map = destination;
    display.pitch = DEST_PITCH_PIXELS * sizeof(uint32_t);
    display.size = sizeof(destination);

    if (copy_compositor_to_scanout(&compositor, &display, &damage, 1) != 0 ||
        copy_compositor_to_scanout_buffer(&compositor, secondary,
            DEST_PITCH_PIXELS * sizeof(uint32_t), sizeof(secondary),
            &damage, 1) != 0 ||
        memcmp(destination, secondary, sizeof(destination)) != 0)
        goto done;
    for (y = 0; y < HEIGHT; ++y) {
        for (x = 0; x < DEST_PITCH_PIXELS; ++x) {
            uint32_t expected = guard;
            if (y == 1 && (x == 1 || x == 2))
                expected = source[SOURCE_STRIDE + x];
            if (destination[y * DEST_PITCH_PIXELS + x] != expected)
                goto done;
        }
    }

    display.size = (uint64_t)display.pitch +
                   2u * sizeof(uint32_t);
    errno = 0;
    if (copy_compositor_to_scanout(&compositor, &display, &damage, 1) == 0 ||
        errno != ERANGE)
        goto done;

    damage = (LhRect){-1, 0, 1, 1};
    display.size = sizeof(destination);
    errno = 0;
    if (copy_compositor_to_scanout(&compositor, &display, &damage, 1) == 0 ||
        errno != ERANGE)
        goto done;

    {
        DrmDisplay flip;

        memset(&flip, 0, sizeof(flip));
        flip.front_buffer = 0;
        flip.pending_buffer = 1;
        flip.page_flip_pending = 1;
        page_flip_handler(0, 1, 2, 3, &flip);
        if (flip.front_buffer != 1 || flip.page_flip_pending != 0)
            goto done;
    }
    if (page_flip_eintr_deadline_self_test() != 0)
        goto done;
    result = 0;
done:
    return result;
}


int lh_drm_double_buffer_self_test(void)
{
    enum { WIDTH = 4, HEIGHT = 3, PITCH_PIXELS = 6 };
    const uint32_t guard = UINT32_C(0xA5A5A5A5);
    const LhRect damage[3] = {
        {0, 0, 1, 1}, {3, 2, 1, 1}, {1, 1, 2, 1}
    };
    const uint32_t values[3] = {
        UINT32_C(0x00112233), UINT32_C(0x00445566), UINT32_C(0x00778899)
    };
    LhCompositor compositor;
    DrmDisplay display;
    uint32_t source[WIDTH * HEIGHT];
    uint32_t first[HEIGHT * PITCH_PIXELS];
    uint32_t second[HEIGHT * PITCH_PIXELS];
    uint32_t frame, x, y;

    memset(&compositor, 0, sizeof(compositor));
    memset(&display, 0, sizeof(display));
    memset(source, 0, sizeof(source));
    for (y = 0; y < HEIGHT; ++y) {
        for (x = 0; x < PITCH_PIXELS; ++x) {
            uint32_t value = x < WIDTH ? 0 : guard;
            first[y * PITCH_PIXELS + x] = value;
            second[y * PITCH_PIXELS + x] = value;
        }
    }

    compositor.output.width = WIDTH;
    compositor.output.height = HEIGHT;
    compositor.output.stride = WIDTH;
    compositor.output.pixels = source;
    display.map = first;
    display.pitch = PITCH_PIXELS * sizeof(uint32_t);
    display.size = sizeof(first);
    display.back_map = second;
    display.back_pitch = PITCH_PIXELS * sizeof(uint32_t);
    display.back_size = sizeof(second);
    display.front_buffer = 0;

    for (frame = 0; frame < 3; ++frame) {
        unsigned int back = display.front_buffer ^ 1u;
        void *back_map = back == 0 ? display.map : display.back_map;
        uint32_t back_pitch = back == 0 ? display.pitch : display.back_pitch;
        uint64_t back_size = back == 0 ? display.size : display.back_size;

        for (x = 0; x < damage[frame].width; ++x) {
            size_t index = (size_t)damage[frame].y * WIDTH +
                           (uint32_t)damage[frame].x + x;
            source[index] = values[frame] + x;
        }
        if (copy_compositor_to_scanout_buffer(
                &compositor, back_map, back_pitch, back_size,
                &damage[frame], 1) != 0)
            return 1;

        display.pending_damage[0] = damage[frame];
        display.pending_damage_count = 1;
        display.pending_buffer = back;
        display.page_flip_pending = 1;
        errno = 0;
        if (synchronize_back_buffer(&compositor, &display) == 0 ||
            errno != EBUSY)
            return 1;

        page_flip_handler(0, frame + 1, 0, 0, &display);
        if (display.front_buffer != back || display.page_flip_pending ||
            synchronize_back_buffer(&compositor, &display) != 0 ||
            display.pending_damage_count != 0)
            return 1;

        for (y = 0; y < HEIGHT; ++y) {
            for (x = 0; x < WIDTH; ++x) {
                uint32_t expected = source[(size_t)y * WIDTH + x];
                if (first[(size_t)y * PITCH_PIXELS + x] != expected ||
                    second[(size_t)y * PITCH_PIXELS + x] != expected)
                    return 1;
            }
            for (x = WIDTH; x < PITCH_PIXELS; ++x) {
                if (first[(size_t)y * PITCH_PIXELS + x] != guard ||
                    second[(size_t)y * PITCH_PIXELS + x] != guard)
                    return 1;
            }
        }
    }
    return 0;
}

int lh_drm_probe(const char *path)
{
    int fd;
    drmModeRes *resources;
    int i;

    if (!path || path[0] == '\0') {
        fprintf(stderr, "DRM path is empty\n");
        return 2;
    }

    fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "open(%s): %s\n", path, strerror(errno));
        return 1;
    }

    resources = drmModeGetResources(fd);
    if (!resources) {
        fprintf(stderr, "drmModeGetResources(%s): %s\n", path, strerror(errno));
        close(fd);
        return 1;
    }

    printf("DRM_DEVICE=%s\n", path);
    printf("DRM_RESOURCES=%d\n", resources->count_crtcs);
    printf("DRM_CONNECTORS=%d\n", resources->count_connectors);
    printf("DRM_ENCODERS=%d\n", resources->count_encoders);

    for (i = 0; i < resources->count_connectors; ++i) {
        drmModeConnector *connector =
            drmModeGetConnector(fd, resources->connectors[i]);
        if (!connector) {
            fprintf(stderr, "connector[%d]: query failed\n", i);
            continue;
        }

        printf("CONNECTOR id=%u status=%s modes=%d\n",
               connector->connector_id,
               connector->connection == DRM_MODE_CONNECTED
                   ? "connected" : "disconnected",
               connector->count_modes);

        if (connector->connection == DRM_MODE_CONNECTED &&
            connector->count_modes > 0) {
            const drmModeModeInfo *mode = &connector->modes[0];
            printf("MODE name=%s width=%u height=%u refresh_hz=%u\n",
                   mode->name, mode->hdisplay, mode->vdisplay,
                   mode->vrefresh);
        }

        drmModeFreeConnector(connector);
    }

    drmModeFreeResources(resources);
    close(fd);
    return 0;
}

static int display_cleanup(DrmDisplay *display)
{
    int restored = display->restore_deferred ? 0 : 1;
    int cleanup_ok = 1;
    int primary_fb_removed = display->fb_id == 0;
    int back_fb_removed = display->back_fb_id == 0;

    if (display->fd < 0)
        return 0;

    if (display->modeset_active && !display->restore_deferred) {
        if (!display->old_crtc) {
            fprintf(stderr, "CRTC_RESTORE=FAIL missing saved CRTC state\n");
            restored = 0;
            cleanup_ok = 0;
        } else {
            int rc = drmModeSetCrtc(display->fd,
                                    display->old_crtc->crtc_id,
                                    display->old_crtc->buffer_id,
                                    display->old_crtc->x,
                                    display->old_crtc->y,
                                    display->old_connectors,
                                    display->old_connector_count,
                                    display->old_crtc->mode_valid
                                        ? &display->old_crtc->mode : NULL);
            if (rc != 0) {
                print_drm_error("restore previous CRTC", rc);
                restored = 0;
                cleanup_ok = 0;
            } else {
                puts("CRTC_RESTORE=PASS");
                display->modeset_active = 0;
            }
        }
    }

    /*
     * RMFB on an active scanout can disable the plane/CRTC. If restore failed,
     * leave all framebuffer and dumb-buffer objects to fd teardown.
     */
    if (restored && display->fb_id != 0) {
        int rc = drmModeRmFB(display->fd, display->fb_id);
        if (rc != 0) {
            print_drm_error("drmModeRmFB(primary)", rc);
            cleanup_ok = 0;
        } else {
            display->fb_id = 0;
            primary_fb_removed = 1;
        }
    }
    if (restored && display->back_fb_id != 0) {
        int rc = drmModeRmFB(display->fd, display->back_fb_id);
        if (rc != 0) {
            print_drm_error("drmModeRmFB(back)", rc);
            cleanup_ok = 0;
        } else {
            display->back_fb_id = 0;
            back_fb_removed = 1;
        }
    }

    if (display->map != MAP_FAILED && display->map != NULL) {
        if (munmap(display->map, (size_t)display->size) != 0) {
            perror("munmap(primary)");
            cleanup_ok = 0;
        } else {
            display->map = MAP_FAILED;
        }
    }
    if (display->back_map != MAP_FAILED && display->back_map != NULL) {
        if (munmap(display->back_map, (size_t)display->back_size) != 0) {
            perror("munmap(back)");
            cleanup_ok = 0;
        } else {
            display->back_map = MAP_FAILED;
        }
    }

    if (restored && primary_fb_removed && display->handle != 0) {
        int rc = drmModeDestroyDumbBuffer(display->fd, display->handle);
        if (rc != 0) {
            print_drm_error("destroy primary dumb buffer", rc);
            cleanup_ok = 0;
        } else {
            display->handle = 0;
        }
    }
    if (restored && back_fb_removed && display->back_handle != 0) {
        int rc = drmModeDestroyDumbBuffer(display->fd, display->back_handle);
        if (rc != 0) {
            print_drm_error("destroy back dumb buffer", rc);
            cleanup_ok = 0;
        } else {
            display->back_handle = 0;
        }
    }

    if (display->old_crtc)
        drmModeFreeCrtc(display->old_crtc);
    free(display->old_connectors);
    display->old_crtc = NULL;
    display->old_connectors = NULL;
    if (close(display->fd) != 0) {
        perror("close DRM device");
        cleanup_ok = 0;
    }
    display->fd = -1;

    if (!restored)
        puts("DRM_OBJECT_CLEANUP=DEFERRED_TO_FD_CLOSE");
    else if (!cleanup_ok)
        puts("DRM_OBJECT_CLEANUP=PARTIAL");
    else
        puts("DRM_OBJECT_CLEANUP=PASS");
    return cleanup_ok ? 0 : -1;
}

int lh_drm_modeset_test(const char *path, unsigned int seconds)
{
    DrmDisplay display;
    drmModeRes *resources = NULL;
    DrmPick pick;
    uint64_t dumb_cap = 0;
    uint64_t map_offset = 0;
    uint32_t handles[4] = {0, 0, 0, 0};
    uint32_t pitches[4] = {0, 0, 0, 0};
    uint32_t offsets[4] = {0, 0, 0, 0};
    struct sigaction action;
    struct sigaction old_int;
    struct sigaction old_term;
    int rc;
    int result = 1;
    int int_installed = 0;
    int term_installed = 0;

    memset(&display, 0, sizeof(display));
    memset(&pick, 0, sizeof(pick));
    memset(&action, 0, sizeof(action));
    display.fd = -1;
    display.map = MAP_FAILED;

    if (!path || path[0] == '\0' || seconds == 0 || seconds > 60) {
        fprintf(stderr, "invalid DRM modeset arguments\n");
        return 2;
    }

    display.fd = open(path, O_RDWR | O_CLOEXEC);
    if (display.fd < 0) {
        fprintf(stderr, "open(%s): %s\n", path, strerror(errno));
        return 1;
    }

    g_stop_requested = 0;
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    if (sigaction(SIGINT, &action, &old_int) != 0) {
        perror("sigaction(SIGINT)");
        goto done;
    }
    int_installed = 1;
    if (sigaction(SIGTERM, &action, &old_term) != 0) {
        perror("sigaction(SIGTERM)");
        goto done;
    }
    term_installed = 1;

    rc = drmIsMaster(display.fd);
    if (rc != 1) {
        fprintf(stderr,
                "DRM master required; run from an owned VT/session (drmIsMaster=%d)\n",
                rc);
        goto done;
    }

    if (drmGetCap(display.fd, DRM_CAP_DUMB_BUFFER, &dumb_cap) != 0 ||
        dumb_cap == 0) {
        fprintf(stderr, "DRM device does not expose dumb-buffer support\n");
        goto done;
    }

    resources = drmModeGetResources(display.fd);
    if (!resources) {
        perror("drmModeGetResources");
        goto done;
    }

    if (select_display(display.fd, resources, &pick) != 0) {
        fprintf(stderr, "no connected connector with a compatible CRTC/mode\n");
        goto done;
    }

    if (pick.mode.hdisplay < 2 || pick.mode.vdisplay < 2) {
        fprintf(stderr, "selected display mode is too small\n");
        goto done;
    }
    display.crtc_id = pick.crtc_id;
    display.connector_id = pick.connector_id;
    display.old_crtc = drmModeGetCrtc(display.fd, display.crtc_id);
    if (!display.old_crtc) {
        perror("drmModeGetCrtc");
        goto done;
    }

    if (save_old_connectors(&display, resources) != 0) {
        perror("save connector routing");
        goto done;
    }

    printf("DRM_DEVICE=%s\n", path);
    printf("CONNECTOR_ID=%u\n", display.connector_id);
    printf("CRTC_ID=%u\n", display.crtc_id);
    printf("MODE=%s %ux%u @ %uHz\n",
           pick.mode.name, pick.mode.hdisplay, pick.mode.vdisplay,
           pick.mode.vrefresh);
    printf("RESTORE_CONNECTORS=%d\n", display.old_connector_count);

    rc = drmModeCreateDumbBuffer(display.fd,
                                 pick.mode.hdisplay,
                                 pick.mode.vdisplay,
                                 32, 0,
                                 &display.handle,
                                 &display.pitch,
                                 &display.size);
    if (rc != 0) {
        print_drm_error("create dumb buffer", rc);
        goto done;
    }

    if (display.pitch < pick.mode.hdisplay * 4u ||
        (display.pitch % sizeof(uint32_t)) != 0 ||
        display.size > SIZE_MAX ||
        display.size < (uint64_t)display.pitch * pick.mode.vdisplay) {
        fprintf(stderr, "driver returned invalid dumb-buffer geometry\n");
        goto done;
    }

    rc = drmModeMapDumbBuffer(display.fd, display.handle, &map_offset);
    if (rc != 0) {
        print_drm_error("map dumb buffer", rc);
        goto done;
    }

    if ((uint64_t)(off_t)map_offset != map_offset) {
        fprintf(stderr, "DRM map offset exceeds off_t range\n");
        goto done;
    }

    display.map = mmap(NULL, (size_t)display.size,
                       PROT_READ | PROT_WRITE, MAP_SHARED,
                       display.fd, (off_t)map_offset);
    if (display.map == MAP_FAILED) {
        perror("mmap dumb buffer");
        goto done;
    }

    fill_test_pattern((uint32_t *)display.map,
                      pick.mode.hdisplay,
                      pick.mode.vdisplay,
                      display.pitch);

    handles[0] = display.handle;
    pitches[0] = display.pitch;
    offsets[0] = 0;
    rc = drmModeAddFB2(display.fd,
                       pick.mode.hdisplay,
                       pick.mode.vdisplay,
                       DRM_FORMAT_XRGB8888,
                       handles, pitches, offsets,
                       &display.fb_id, 0);
    if (rc != 0) {
        print_drm_error("drmModeAddFB2(XRGB8888)", rc);
        goto done;
    }

    if (g_stop_requested) {
        result = 0;
        goto done;
    }

    rc = drmModeSetCrtc(display.fd, display.crtc_id,
                        display.fb_id, 0, 0,
                        &display.connector_id, 1, &pick.mode);
    if (rc != 0) {
        print_drm_error("drmModeSetCrtc", rc);
        goto done;
    }
    display.modeset_active = 1;

    printf("MODESET=ACTIVE seconds=%u (Ctrl-C restores display)\n", seconds);
    while (!g_stop_requested && seconds > 0)
        seconds = sleep(seconds);

    result = 0;

done:
    if (display_cleanup(&display) != 0)
        result = 1;
    if (term_installed)
        (void)sigaction(SIGTERM, &old_term, NULL);
    if (int_installed)
        (void)sigaction(SIGINT, &old_int, NULL);
    if (resources)
        drmModeFreeResources(resources);
    return result;
}


#define DESKTOP_RESIZE_LEFT UINT32_C(0x01)
#define DESKTOP_RESIZE_RIGHT UINT32_C(0x02)
#define DESKTOP_RESIZE_TOP UINT32_C(0x04)
#define DESKTOP_RESIZE_BOTTOM UINT32_C(0x08)
#define DESKTOP_RESIZE_BORDER 8

typedef struct DesktopInput {
    LhCompositor *compositor;
    LhProtocolServer *protocol;
    LhShell *shell;
    LhProcessSupervisor *processes;
    uint32_t primary_window;
    uint32_t bar_window;
    uint32_t taskbar_window;
    uint32_t sidebar_window;
    int32_t pointer_x;
    int32_t pointer_y;
    uint32_t drag_id;
    int32_t drag_offset_x;
    int32_t drag_offset_y;
    uint32_t resize_id;
    unsigned int resize_edges;
    int32_t resize_start_pointer_x;
    int32_t resize_start_pointer_y;
    int32_t resize_start_x;
    int32_t resize_start_y;
    uint32_t resize_start_width;
    uint32_t resize_start_height;
    int32_t resize_x;
    int32_t resize_y;
    uint32_t resize_width;
    uint32_t resize_height;
    LhInputDevice *devices;
    size_t device_count;
    unsigned int shift_down;
    unsigned int control_down;
    unsigned int alt_down;
    unsigned int meta_down;
    unsigned int caps_lock;
    uint8_t pointer_buttons_consumed[(KEY_MAX + 8u) / 8u];
    uint32_t pointer_button_targets[KEY_MAX + 1u];
    uint8_t keys_consumed[(KEY_MAX + 8u) / 8u];
    uint32_t key_targets[KEY_MAX + 1u];
} DesktopInput;

static int desktop_launch_demo(LhProcessSupervisor *processes)
{
    char executable[PATH_MAX];
    char demo_path[PATH_MAX];
    char *arguments[2];
    char *slash;
    ssize_t length;

    if (!processes) {
        errno = EINVAL;
        return -1;
    }
    length = readlink("/proc/self/exe", executable,
                      sizeof(executable) - 1);
    if (length < 0)
        return -1;
    if ((size_t)length >= sizeof(executable) - 1) {
        errno = ENAMETOOLONG;
        return -1;
    }
    executable[length] = '\0';
    slash = strrchr(executable, '/');
    if (!slash) {
        errno = EINVAL;
        return -1;
    }
    slash[1] = '\0';
    if (snprintf(demo_path, sizeof(demo_path), "%slh-demo",
                 executable) >= (int)sizeof(demo_path)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    arguments[0] = demo_path;
    arguments[1] = NULL;
    return lh_process_supervisor_spawn(processes, demo_path, arguments);
}

static void desktop_process_exit(pid_t pid, int status, void *context)
{
    (void)context;
    if (status < 0) {
        fprintf(stderr, "APP_EXIT pid=%ld status=UNKNOWN\n", (long)pid);
    } else if (WIFEXITED(status)) {
        fprintf(stderr, "APP_EXIT pid=%ld code=%d\n",
                (long)pid, WEXITSTATUS(status));
    } else if (WIFSIGNALED(status)) {
        fprintf(stderr, "APP_EXIT pid=%ld signal=%d\n",
                (long)pid, WTERMSIG(status));
    } else {
        fprintf(stderr, "APP_EXIT pid=%ld status=0x%x\n",
                (long)pid, (unsigned int)status);
    }
}

static unsigned int desktop_key_down(const DesktopInput *input,
                                     uint16_t left, uint16_t right)
{
    int a = lh_input_key_is_down(input->devices, input->device_count, left);
    int b = lh_input_key_is_down(input->devices, input->device_count, right);

    return (a > 0 || b > 0) ? 1u : 0u;
}

static void desktop_refresh_keyboard_state(DesktopInput *input)
{
    int caps;

    input->shift_down = desktop_key_down(input, KEY_LEFTSHIFT, KEY_RIGHTSHIFT);
    input->control_down = desktop_key_down(input, KEY_LEFTCTRL, KEY_RIGHTCTRL);
    input->alt_down = desktop_key_down(input, KEY_LEFTALT, KEY_RIGHTALT);
    input->meta_down = desktop_key_down(input, KEY_LEFTMETA, KEY_RIGHTMETA);
    caps = lh_input_caps_lock_is_on(input->devices, input->device_count);
    if (caps >= 0)
        input->caps_lock = (unsigned int)caps;
}

static int desktop_is_shell_window(const DesktopInput *input,
                                    uint32_t window_id)
{
    return input && input->shell && window_id &&
        (window_id == input->primary_window ||
         window_id == input->bar_window ||
         window_id == input->taskbar_window ||
         window_id == input->sidebar_window ||
         window_id == input->shell->launcher_window);
}

static void desktop_test_set_device_key(LhInputDevice *device,
                                         uint16_t code, int pressed)
{
    uint8_t mask;

    if (!device || code > KEY_MAX)
        return;
    mask = (uint8_t)(1u << (code % 8u));
    if (pressed)
        device->decoder.key_state[code / 8u] |= mask;
    else
        device->decoder.key_state[code / 8u] &= (uint8_t)~mask;
}

static int desktop_input_key_is_down(const DesktopInput *input,
                                      uint16_t code)
{
    return input &&
        lh_input_key_is_down(input->devices, input->device_count, code) > 0;
}

static int desktop_key_is_consumed(const DesktopInput *input,
                                  uint16_t code)
{
    if (!input || code > KEY_MAX)
        return 0;
    return (input->keys_consumed[code / 8u] &
            (uint8_t)(1u << (code % 8u))) != 0;
}

static void desktop_key_set_consumed(DesktopInput *input,
                                     uint16_t code, int consumed)
{
    uint8_t mask;

    if (!input || code > KEY_MAX)
        return;
    mask = (uint8_t)(1u << (code % 8u));
    if (consumed)
        input->keys_consumed[code / 8u] |= mask;
    else
        input->keys_consumed[code / 8u] &= (uint8_t)~mask;
}

static int desktop_button_is_consumed(const DesktopInput *input,
                                      uint16_t code)
{
    if (!input || code > KEY_MAX)
        return 0;
    return (input->pointer_buttons_consumed[code / 8u] &
            (uint8_t)(1u << (code % 8u))) != 0;
}

static void desktop_button_set_consumed(DesktopInput *input,
                                        uint16_t code, int consumed)
{
    uint8_t mask;

    if (!input || code > KEY_MAX)
        return;
    mask = (uint8_t)(1u << (code % 8u));
    if (consumed)
        input->pointer_buttons_consumed[code / 8u] |= mask;
    else
        input->pointer_buttons_consumed[code / 8u] &= (uint8_t)~mask;
}

static int desktop_focus_next_application(DesktopInput *input)
{
    LhCompositor *compositor;
    size_t current;
    size_t i;

    if (!input || !input->compositor || !input->protocol) {
        errno = EINVAL;
        return -1;
    }
    compositor = input->compositor;
    if (!compositor->window_count)
        return 0;

    current = compositor->window_count - 1;
    for (i = 0; i < compositor->window_count; ++i) {
        if (compositor->windows[i].id == compositor->focused_id) {
            current = i;
            break;
        }
    }

    for (i = 1; i <= compositor->window_count; ++i) {
        size_t index = (current + i) % compositor->window_count;
        const LhCompositorWindow *window = &compositor->windows[index];

        if (!window->visible ||
            desktop_is_shell_window(input, window->id))
            continue;
        if (lh_compositor_focus(compositor, window->id) != 0)
            return -1;
        return lh_protocol_server_sync_focus(input->protocol, compositor);
    }
    return 0;
}

static int desktop_get_work_area(const DesktopInput *input,
                                 int32_t *x, int32_t *y,
                                 uint32_t *width, uint32_t *height)
{
    int32_t topbar_y = 0;
    int32_t taskbar_y = 0;
    uint32_t topbar_height = 0;
    int64_t top_edge = 0;
    int64_t bottom_edge;
    int64_t work_top;
    int64_t work_width;
    int64_t work_height;
    uint32_t output_width;
    uint32_t output_height;

    if (!input || !input->compositor || !x || !y || !width || !height) {
        errno = EINVAL;
        return -1;
    }

    output_width = input->compositor->output.width;
    output_height = input->compositor->output.height;
    if (output_width <= 2u * DESKTOP_RESIZE_BORDER || !output_height) {
        errno = ERANGE;
        return -1;
    }
    bottom_edge = output_height;

    if (input->bar_window) {
        if (lh_compositor_window_get_geometry(
                input->compositor, input->bar_window,
                NULL, &topbar_y, NULL, &topbar_height) != 0 ||
            topbar_y < 0 || !topbar_height) {
            errno = EFAULT;
            return -1;
        }
        top_edge = (int64_t)topbar_y + topbar_height;
    }
    if (input->taskbar_window) {
        if (lh_compositor_window_get_geometry(
                input->compositor, input->taskbar_window,
                NULL, &taskbar_y, NULL, NULL) != 0 ||
            taskbar_y < 0) {
            errno = EFAULT;
            return -1;
        }
        bottom_edge = taskbar_y;
    }

    work_top = top_edge + LH_COMPOSITOR_TITLEBAR_HEIGHT;
    work_width = (int64_t)output_width -
                 2 * DESKTOP_RESIZE_BORDER;
    work_height = bottom_edge - work_top;
    if (work_top < 0 || work_top > INT32_MAX ||
        work_width < LH_PROTOCOL_MIN_WIDTH ||
        work_height < LH_PROTOCOL_MIN_HEIGHT ||
        work_width > UINT32_MAX || work_height > UINT32_MAX ||
        work_top + work_height > output_height) {
        errno = ERANGE;
        return -1;
    }

    *x = DESKTOP_RESIZE_BORDER;
    *y = (int32_t)work_top;
    *width = (uint32_t)work_width;
    *height = (uint32_t)work_height;
    return 0;
}

static void desktop_input_mark_devices_dropped(DesktopInput *input)
{
    size_t i;

    if (!input || (!input->devices && input->device_count) ||
        input->device_count > LH_INPUT_MAX_DEVICES)
        return;

    for (i = 0; i < input->device_count; ++i) {
        if (input->devices[i].fd >= 0)
            input->devices[i].decoder.dropped = 1;
    }
}

static int desktop_input_event(const LhInputEvent *event, void *context)
{
    DesktopInput *input = context;
    if (event->kind == LH_INPUT_SYN_DROPPED) {
        unsigned int code;

        desktop_refresh_keyboard_state(input);
        input->drag_id = 0;
        input->resize_id = 0;
        input->resize_edges = 0;
        /*
         * A lost evdev stream has no reliable future key/button release.
         * Close every captured state on the client that received its press.
         */
        for (code = 0; code <= KEY_MAX; ++code) {
            uint32_t target = input->key_targets[code];
            if (target &&
                !desktop_input_key_is_down(input, (uint16_t)code)) {
                LhInputEvent release = *event;
                release.kind = LH_INPUT_KEY;
                release.code = (uint16_t)code;
                release.value = 0;
                (void)lh_protocol_server_send_input_to_window(
                    input->protocol, input->compositor, target, &release,
                    input->pointer_x, input->pointer_y);
                input->key_targets[code] = 0;
            }
            if (desktop_key_is_consumed(input, (uint16_t)code) &&
                !desktop_input_key_is_down(input, (uint16_t)code))
                desktop_key_set_consumed(input, (uint16_t)code, 0);
        }
        for (code = 0; code <= KEY_MAX; ++code) {
            uint32_t target = input->pointer_button_targets[code];
            if (target &&
                !desktop_input_key_is_down(input, (uint16_t)code)) {
                LhInputEvent release = *event;
                release.kind = LH_INPUT_POINTER_BUTTON;
                release.code = (uint16_t)code;
                release.value = 0;
                (void)lh_protocol_server_send_input_to_window(
                    input->protocol, input->compositor, target, &release,
                    input->pointer_x, input->pointer_y);
                input->pointer_button_targets[code] = 0;
            }
            if (desktop_button_is_consumed(input, (uint16_t)code) &&
                !desktop_input_key_is_down(input, (uint16_t)code))
                desktop_button_set_consumed(input, (uint16_t)code, 0);
        }
        (void)lh_protocol_server_send_input(input->protocol,
                                            input->compositor, event,
                                            input->pointer_x,
                                            input->pointer_y);
        return 0;
    }
    if (event->kind == LH_INPUT_KEY) {
        uint32_t target = 0;
        uint32_t text_codepoint = 0;

        if (event->code > KEY_MAX)
            return 0;
        if (desktop_key_is_consumed(input, event->code)) {
            if (event->value == 0 &&
                !desktop_input_key_is_down(input, event->code))
                desktop_key_set_consumed(input, event->code, 0);
            return 0;
        }
        switch (event->code) {
        case KEY_LEFTSHIFT:
        case KEY_RIGHTSHIFT:
        case KEY_LEFTCTRL:
        case KEY_RIGHTCTRL:
        case KEY_LEFTALT:
        case KEY_RIGHTALT:
        case KEY_LEFTMETA:
        case KEY_RIGHTMETA:
            desktop_refresh_keyboard_state(input);
            break;
        case KEY_CAPSLOCK:
            if (event->value == 1) {
                int caps = lh_input_caps_lock_is_on(
                    input->devices, input->device_count);
                if (caps >= 0)
                    input->caps_lock = (unsigned int)caps;
                else
                    input->caps_lock = !input->caps_lock;
            }
            break;
        default:
            break;
        }
        if (event->value == 1 && event->code == KEY_ESC) {
            desktop_key_set_consumed(input, event->code, 1);
            input->key_targets[event->code] = 0;
            if (input->shell->launcher_visible)
                (void)lh_shell_dismiss_launcher(input->compositor,
                                                input->shell);
            else
                g_stop_requested = 1;
            return 0;
        }
        if (event->value == 1 && event->code == KEY_TAB) {
            desktop_key_set_consumed(input, event->code, 1);
            input->key_targets[event->code] = 0;
            (void)desktop_focus_next_application(input);
            (void)lh_shell_refresh_taskbar(input->compositor, input->shell);
            return 0;
        }

        if (event->value == 1) {
            /*
             * Another keyboard may already own this physical key state.
             * Do not duplicate key-down or generated text to the client.
             */
            if (input->key_targets[event->code])
                return 0;
            if (!input->control_down && !input->alt_down &&
                !input->meta_down)
                text_codepoint = lh_input_key_to_unicode(
                    event->code, input->shift_down, input->caps_lock);
            target = input->compositor->focused_id;
            input->key_targets[event->code] = target;
        } else if (event->value == 2) {
            target = input->key_targets[event->code];
        } else if (event->value == 0) {
            if (desktop_input_key_is_down(input, event->code))
                return 0;
            target = input->key_targets[event->code];
            input->key_targets[event->code] = 0;
        } else {
            return 0;
        }

        if (target) {
            (void)lh_protocol_server_send_input_to_window(
                input->protocol, input->compositor, target, event,
                input->pointer_x, input->pointer_y);
            if (text_codepoint)
                (void)lh_protocol_server_send_text_to_window(
                    input->protocol, input->compositor,
                    target, text_codepoint);
        }
        return 0;
    } else if (event->kind == LH_INPUT_POINTER_REL ||
               event->kind == LH_INPUT_POINTER_ABS) {
        if (event->code == REL_X || event->code == ABS_X) {
            int64_t next = event->kind == LH_INPUT_POINTER_REL
                ? (int64_t)input->pointer_x + event->value
                : event->value;
            if (next < 0) next = 0;
            if (next >= input->compositor->output.width)
                next = input->compositor->output.width - 1;
            input->pointer_x = (int32_t)next;
        } else if (event->code == REL_Y || event->code == ABS_Y) {
            int64_t next = event->kind == LH_INPUT_POINTER_REL
                ? (int64_t)input->pointer_y + event->value
                : event->value;
            if (next < 0) next = 0;
            if (next >= input->compositor->output.height)
                next = input->compositor->output.height - 1;
            input->pointer_y = (int32_t)next;
        }
        (void)lh_compositor_cursor_move(input->compositor,
                                        input->pointer_x, input->pointer_y);
        if (input->resize_id) {
            int64_t dx = (int64_t)input->pointer_x -
                         input->resize_start_pointer_x;
            int64_t dy = (int64_t)input->pointer_y -
                         input->resize_start_pointer_y;
            int64_t next_x = input->resize_start_x;
            int64_t next_y = input->resize_start_y;
            int64_t next_width = input->resize_start_width;
            int64_t next_height = input->resize_start_height;
            int64_t right = (int64_t)input->resize_start_x +
                            input->resize_start_width;
            int64_t bottom = (int64_t)input->resize_start_y +
                             input->resize_start_height;

            if (lh_compositor_window_get_geometry(
                    input->compositor, input->resize_id,
                    NULL, NULL, NULL, NULL) != 0) {
                input->resize_id = 0;
                input->resize_edges = 0;
            } else {
                if (input->resize_edges & DESKTOP_RESIZE_LEFT) {
                    next_x += dx;
                    next_width -= dx;
                    if (next_x < 0) {
                        next_x = 0;
                        next_width = right;
                    }
                    if (next_width < LH_PROTOCOL_MIN_WIDTH) {
                        next_width = LH_PROTOCOL_MIN_WIDTH;
                        next_x = right - next_width;
                    }
                } else if (input->resize_edges & DESKTOP_RESIZE_RIGHT) {
                    next_width += dx;
                }
                if (input->resize_edges & DESKTOP_RESIZE_TOP) {
                    next_y += dy;
                    next_height -= dy;
                    if (next_y < 0) {
                        next_y = 0;
                        next_height = bottom;
                    }
                    if (next_height < LH_PROTOCOL_MIN_HEIGHT) {
                        next_height = LH_PROTOCOL_MIN_HEIGHT;
                        next_y = bottom - next_height;
                    }
                } else if (input->resize_edges & DESKTOP_RESIZE_BOTTOM) {
                    next_height += dy;
                }
                if (next_width < LH_PROTOCOL_MIN_WIDTH)
                    next_width = LH_PROTOCOL_MIN_WIDTH;
                if (next_height < LH_PROTOCOL_MIN_HEIGHT)
                    next_height = LH_PROTOCOL_MIN_HEIGHT;
                if (next_width > input->compositor->output.width)
                    next_width = input->compositor->output.width;
                if (next_height > input->compositor->output.height)
                    next_height = input->compositor->output.height;
                if (next_x + next_width >
                    input->compositor->output.width)
                    next_width = input->compositor->output.width - next_x;
                if (next_y + next_height >
                    input->compositor->output.height)
                    next_height = input->compositor->output.height - next_y;
                if (next_width >= LH_PROTOCOL_MIN_WIDTH &&
                    next_height >= LH_PROTOCOL_MIN_HEIGHT &&
                    next_x >= 0 && next_y >= 0 &&
                    next_x <= INT32_MAX && next_y <= INT32_MAX) {
                    input->resize_x = (int32_t)next_x;
                    input->resize_y = (int32_t)next_y;
                    input->resize_width = (uint32_t)next_width;
                    input->resize_height = (uint32_t)next_height;
                }
            }
        } else if (input->drag_id) {
            int32_t x, y;
            uint32_t width, height;
            if (lh_compositor_window_get_geometry(input->compositor,
                                                  input->drag_id,
                                                  NULL, NULL,
                                                  &width, &height) != 0) {
                /*
                 * The client may destroy its window while a button is held.
                 * Do not keep swallowing pointer motion for a dead window.
                 */
                input->drag_id = 0;
            } else {
                int64_t next_x = (int64_t)input->pointer_x -
                                 input->drag_offset_x;
                int64_t next_y = (int64_t)input->pointer_y -
                                 input->drag_offset_y;
                int64_t max_x = input->compositor->output.width > width
                    ? input->compositor->output.width - width : 0;
                int64_t max_y = input->compositor->output.height > height
                    ? input->compositor->output.height - height : 0;
                if (next_x < 0) next_x = 0;
                if (next_y < 0) next_y = 0;
                if (next_x > max_x) next_x = max_x;
                if (next_y > max_y) next_y = max_y;
                x = (int32_t)next_x;
                y = (int32_t)next_y;
                (void)lh_compositor_window_move(input->compositor,
                                                input->drag_id, x, y);
            }
        }
    } else if (event->kind == LH_INPUT_POINTER_BUTTON) {
        int left_button = event->code == BTN_LEFT;

        if (event->value == 1) {
            uint32_t id;

            if (desktop_button_is_consumed(input, event->code) ||
                (event->code <= KEY_MAX &&
                 input->pointer_button_targets[event->code]))
                return 0;
            if (left_button) {
                int action;

                input->drag_id = 0;
                action = lh_shell_pointer_action(input->compositor,
                    input->shell, input->pointer_x, input->pointer_y);
                if (action == LH_SHELL_ACTION_CONSUMED) {
                    desktop_button_set_consumed(input, event->code, 1);
                    (void)lh_protocol_server_sync_focus(
                        input->protocol, input->compositor);
                    return 0;
                }
                if (action == LH_SHELL_ACTION_LAUNCH_DEMO) {
                    desktop_button_set_consumed(input, event->code, 1);
                    if (!input->processes ||
                        desktop_launch_demo(input->processes) != 0) {
                        fprintf(stderr, "LAUNCH_DEMO_ERROR=%s\n",
                                strerror(errno));
                    }
                    (void)lh_protocol_server_sync_focus(
                        input->protocol, input->compositor);
                    return 0;
                }
                if (action == LH_SHELL_ACTION_CLOSE_FOCUSED) {
                    desktop_button_set_consumed(input, event->code, 1);
                    (void)lh_protocol_server_request_close(input->protocol,
                        input->compositor, input->compositor->focused_id);
                    return 0;
                }
            }

            id = lh_compositor_hit_test(input->compositor,
                                        input->pointer_x,
                                        input->pointer_y);
            if (desktop_is_shell_window(input, id)) {
                desktop_button_set_consumed(input, event->code, 1);
                return 0;
            }
            if (id) {
                int32_t x, y;
                uint32_t width, height;

                if (lh_compositor_focus(input->compositor, id) == 0) {
                    (void)lh_shell_refresh_taskbar(input->compositor,
                                                   input->shell);
                    (void)lh_protocol_server_sync_focus(input->protocol,
                                                        input->compositor);
                }
                if (left_button &&
                    lh_compositor_window_get_geometry(
                        input->compositor, id, &x, &y,
                        &width, &height) == 0) {
                    int64_t title_top = (int64_t)y -
                                        LH_COMPOSITOR_TITLEBAR_HEIGHT;
                    int64_t maximize_left = (int64_t)x + width - 40;
                    int64_t close_left = (int64_t)x + width - 20;
                    int64_t close_top = (int64_t)y - 19;
                    unsigned int edges = 0;

                    if (input->pointer_y >= y &&
                        (int64_t)input->pointer_y < (int64_t)y + height) {
                        if (input->pointer_x < x + DESKTOP_RESIZE_BORDER)
                            edges |= DESKTOP_RESIZE_LEFT;
                        if ((int64_t)input->pointer_x >=
                            (int64_t)x + width - DESKTOP_RESIZE_BORDER)
                            edges |= DESKTOP_RESIZE_RIGHT;
                        if (input->pointer_y < y + DESKTOP_RESIZE_BORDER)
                            edges |= DESKTOP_RESIZE_TOP;
                        if ((int64_t)input->pointer_y >=
                            (int64_t)y + height - DESKTOP_RESIZE_BORDER)
                            edges |= DESKTOP_RESIZE_BOTTOM;
                    }
                    if (edges) {
                        desktop_button_set_consumed(input, event->code, 1);
                        input->resize_id = id;
                        input->resize_edges = edges;
                        input->resize_start_pointer_x = input->pointer_x;
                        input->resize_start_pointer_y = input->pointer_y;
                        input->resize_start_x = x;
                        input->resize_start_y = y;
                        input->resize_start_width = width;
                        input->resize_start_height = height;
                        input->resize_x = x;
                        input->resize_y = y;
                        input->resize_width = width;
                        input->resize_height = height;
                        input->drag_id = 0;
                        return 0;
                    }

                    if (input->pointer_y >= title_top &&
                        input->pointer_y < y) {
                        if ((int64_t)input->pointer_x >= maximize_left &&
                            (int64_t)input->pointer_x < maximize_left + 14 &&
                            (int64_t)input->pointer_y >= close_top &&
                            input->pointer_y < y - 4) {
                            int32_t work_x = 0, work_y = 0;
                            uint32_t work_width = 0, work_height = 0;
                            int maximized;

                            desktop_button_set_consumed(input, event->code, 1);
                            maximized = lh_compositor_window_is_maximized(
                                input->compositor, id);
                            if (maximized < 0) {
                                fprintf(stderr,
                                    "MAXIMIZE_STATE_ERROR=%s\n",
                                    strerror(errno));
                                return 0;
                            }
                            /*
                             * Restore uses stored client geometry. It must
                             * remain possible if shell work-area discovery
                             * temporarily fails during reconfiguration.
                             */
                            if (!maximized &&
                                desktop_get_work_area(
                                    input, &work_x, &work_y,
                                    &work_width, &work_height) != 0) {
                                fprintf(stderr,
                                    "MAXIMIZE_WORK_AREA_ERROR=%s\n",
                                    strerror(errno));
                                return 0;
                            }
                            if (lh_protocol_server_request_toggle_maximize(
                                    input->protocol, input->compositor, id,
                                    work_x, work_y,
                                    work_width, work_height) != 0 &&
                                errno != EBUSY) {
                                fprintf(stderr,
                                    "MAXIMIZE_REQUEST_ERROR=%s\n",
                                    strerror(errno));
                            }
                            return 0;
                        }
                        if ((int64_t)input->pointer_x >= close_left &&
                            (int64_t)input->pointer_x < (int64_t)x + width - 4 &&
                            (int64_t)input->pointer_y >= close_top &&
                            input->pointer_y < y - 4) {
                            desktop_button_set_consumed(input, event->code, 1);
                            (void)lh_protocol_server_request_close(
                                input->protocol, input->compositor, id);
                            return 0;
                        }
                        desktop_button_set_consumed(input, event->code, 1);
                        {
                            int64_t offset_x = (int64_t)input->pointer_x - x;
                            int64_t offset_y = (int64_t)input->pointer_y - y;
                            if (offset_x < INT32_MIN) offset_x = INT32_MIN;
                            if (offset_x > INT32_MAX) offset_x = INT32_MAX;
                            if (offset_y < INT32_MIN) offset_y = INT32_MIN;
                            if (offset_y > INT32_MAX) offset_y = INT32_MAX;
                            input->drag_id = id;
                            input->drag_offset_x = (int32_t)offset_x;
                            input->drag_offset_y = (int32_t)offset_y;
                        }
                        return 0;
                    }
                }
                if (event->code <= KEY_MAX)
                    input->pointer_button_targets[event->code] = id;
                (void)lh_protocol_server_send_input_to_window(
                    input->protocol, input->compositor, id, event,
                    input->pointer_x, input->pointer_y);
                return 0;
            }
        } else if (event->value == 0) {
            if (left_button && input->resize_id &&
                !desktop_input_key_is_down(input, event->code)) {
                uint32_t resize_id = input->resize_id;
                int32_t resize_x = input->resize_x;
                int32_t resize_y = input->resize_y;
                uint32_t resize_width = input->resize_width;
                uint32_t resize_height = input->resize_height;
                int changed =
                    resize_x != input->resize_start_x ||
                    resize_y != input->resize_start_y ||
                    resize_width != input->resize_start_width ||
                    resize_height != input->resize_start_height;

                input->resize_id = 0;
                input->resize_edges = 0;
                if (changed)
                    (void)lh_protocol_server_request_resize(
                        input->protocol, input->compositor, resize_id,
                        resize_x, resize_y, resize_width, resize_height);
                desktop_button_set_consumed(input, event->code, 0);
                return 0;
            }
            if (desktop_button_is_consumed(input, event->code)) {
                if (!desktop_input_key_is_down(input, event->code))
                    desktop_button_set_consumed(input, event->code, 0);
                return 0;
            }
            if (event->code <= KEY_MAX &&
                input->pointer_button_targets[event->code]) {
                uint32_t target = input->pointer_button_targets[event->code];
                if (desktop_input_key_is_down(input, event->code))
                    return 0;
                input->pointer_button_targets[event->code] = 0;
                (void)lh_protocol_server_send_input_to_window(
                    input->protocol, input->compositor, target, event,
                    input->pointer_x, input->pointer_y);
                return 0;
            }
            if (left_button && input->drag_id) {
                input->drag_id = 0;
                return 0;
            }
        }
        (void)lh_protocol_server_send_input(input->protocol,
                                            input->compositor, event,
                                            input->pointer_x,
                                            input->pointer_y);
        return 0;
    }
    if ((event->kind == LH_INPUT_POINTER_REL ||
         event->kind == LH_INPUT_POINTER_ABS) &&
        (input->drag_id || input->resize_id))
        return 0;
    (void)lh_protocol_server_send_input(input->protocol,
                                        input->compositor, event,
                                        input->pointer_x,
                                        input->pointer_y);
    return 0;
}

int lh_drm_desktop_input_self_test(void)
{
    LhInputDevice aggregate_devices[2];
    static const struct {
        int32_t x;
        int32_t y;
    } shell_points[] = {
        {200, 10},   /* topbar */
        {500, 450},  /* taskbar area outside app buttons */
        {620, 100},  /* sidebar */
        {200, 200}   /* desktop surface */
    };
    LhCompositor compositor;
    LhShell shell;
    LhProtocolServer protocol;
    DesktopInput input;
    LhInputEvent button;
    LhInputEvent tab;
    LhInputEvent motion;
    uint32_t app_id = 0;
    uint32_t second_app_id = 0;
    int pair[2] = {-1, -1};
    int second_pair[2] = {-1, -1};
    size_t i;
    unsigned int button_code;
    int result = 1;

    memset(&compositor, 0, sizeof(compositor));
    memset(&shell, 0, sizeof(shell));
    memset(&input, 0, sizeof(input));
    lh_protocol_server_init(&protocol);

    if (lh_compositor_init(&compositor, 640, 480,
                           UINT32_C(0x00131b24)) != 0)
        goto done;
    if (lh_shell_create(&compositor, &shell) != 0)
        goto done;
    if (lh_compositor_window_create(&compositor, 300, 180, 180, 140,
                                    &app_id) != 0 ||
        lh_compositor_window_set_title(&compositor, app_id,
                                       "Input routing test") != 0 ||
        lh_compositor_focus(&compositor, app_id) != 0)
        goto done;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC,
                   0, pair) != 0)
        goto done;

    protocol.clients[0].fd = pair[0];
    pair[0] = -1;
    protocol.clients[0].window_id = app_id;
    protocol.clients[0].uid = geteuid();
    protocol.focused_window_id = app_id;

    input.compositor = &compositor;
    input.protocol = &protocol;
    input.shell = &shell;
    input.primary_window = shell.main_window;
    input.bar_window = shell.topbar_window;
    input.taskbar_window = shell.taskbar_window;
    input.sidebar_window = shell.sidebar_window;

    if (lh_compositor_window_create(&compositor, 24, 120, 120, 100,
                                    &second_app_id) != 0 ||
        socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC,
                   0, second_pair) != 0)
        goto done;
    protocol.clients[1].fd = second_pair[0];
    second_pair[0] = -1;
    protocol.clients[1].window_id = second_app_id;
    protocol.clients[1].uid = geteuid();
    if (lh_compositor_focus(&compositor, app_id) != 0)
        goto done;
    memset(&tab, 0, sizeof(tab));
    tab.kind = LH_INPUT_KEY;
    tab.code = KEY_TAB;
    tab.value = 1;
    if (desktop_input_event(&tab, &input) != 0 ||
        compositor.focused_id != second_app_id ||
        desktop_is_shell_window(&input, compositor.focused_id))
        goto done;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;
    tab.value = 0;
    if (desktop_input_event(&tab, &input) != 0 ||
        protocol.clients[0].output_count != 0 ||
        protocol.clients[1].output_count != 0)
        goto done;
    tab.value = 1;
    if (desktop_input_event(&tab, &input) != 0 ||
        compositor.focused_id != app_id ||
        protocol.focused_window_id != app_id)
        goto done;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;
    tab.value = 0;
    if (desktop_input_event(&tab, &input) != 0 ||
        protocol.clients[0].output_count != 0 ||
        protocol.clients[1].output_count != 0)
        goto done;
    tab.value = 1;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;

    memset(&button, 0, sizeof(button));
    button.kind = LH_INPUT_POINTER_BUTTON;
    button.value = 1;

    for (button_code = BTN_LEFT; button_code <= BTN_RIGHT; ++button_code) {
        for (i = 0; i < sizeof(shell_points) / sizeof(shell_points[0]); ++i) {
            input.pointer_x = shell_points[i].x;
            input.pointer_y = shell_points[i].y;
            button.code = (uint16_t)button_code;
            if (lh_compositor_hit_test(&compositor, input.pointer_x,
                                       input.pointer_y) == 0 ||
                desktop_input_event(&button, &input) != 0 ||
                compositor.focused_id != app_id ||
                protocol.focused_window_id != app_id ||
                !desktop_button_is_consumed(&input, button.code) ||
                protocol.clients[0].output_count != 0)
                goto done;

            /*
             * Release on a different surface. Consumption belongs to the
             * physical button, not the pointer's current location.
             */
            input.pointer_x = 320;
            input.pointer_y = 200;
            button.value = 0;
            if (desktop_input_event(&button, &input) != 0 ||
                desktop_button_is_consumed(&input, button.code) ||
                protocol.clients[0].output_count != 0)
                goto done;
            button.value = 1;
        }
    }

    /*
     * Taskbar buttons minimize the active app and restore it on the next
     * click. Each transition must also update the client's focus state.
     */
    button.code = BTN_LEFT;
    input.pointer_x = 116;
    input.pointer_y = 450;
    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        compositor.focused_id != second_app_id ||
        protocol.focused_window_id != second_app_id)
        goto done;
    {
        size_t app_index;
        unsigned int app_visible = 1;
        for (app_index = 0; app_index < compositor.window_count; ++app_index)
            if (compositor.windows[app_index].id == app_id)
                app_visible = compositor.windows[app_index].visible;
        if (app_visible)
            goto done;
    }
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        desktop_button_is_consumed(&input, BTN_LEFT))
        goto done;
    input.pointer_x = 116;
    input.pointer_y = 450;
    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        compositor.focused_id != app_id ||
        protocol.focused_window_id != app_id)
        goto done;
    {
        size_t app_index;
        unsigned int app_visible = 0;
        for (app_index = 0; app_index < compositor.window_count; ++app_index)
            if (compositor.windows[app_index].id == app_id)
                app_visible = compositor.windows[app_index].visible;
        if (!app_visible)
            goto done;
    }
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        desktop_button_is_consumed(&input, BTN_LEFT))
        goto done;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;

    button.code = BTN_LEFT;
    input.pointer_x = 20;
    input.pointer_y = 450;
    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        !shell.launcher_visible ||
        !desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 0)
        goto done;
    input.pointer_x = 320;
    input.pointer_y = 200;
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        desktop_button_is_consumed(&input, BTN_LEFT))
        goto done;

    input.pointer_x = shell.launcher_x + 30;
    input.pointer_y = shell.launcher_y + 152;
    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        shell.launcher_visible ||
        !desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 0)
        goto done;
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 0)
        goto done;

    input.pointer_x = 320;
    input.pointer_y = 200;
    button.value = 1;
    if (lh_compositor_hit_test(&compositor, input.pointer_x,
                               input.pointer_y) != app_id ||
        desktop_input_event(&button, &input) != 0 ||
        protocol.clients[0].output_count != 1)
        goto done;
    input.pointer_x = 200;
    input.pointer_y = 450;
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        protocol.clients[0].output_count != 2 ||
        protocol.clients[0].output[0].event_kind !=
            LH_INPUT_POINTER_BUTTON ||
        protocol.clients[0].output[0].event_code != BTN_LEFT ||
        protocol.clients[0].output[0].event_value != 1 ||
        protocol.clients[0].output[1].event_kind !=
            LH_INPUT_POINTER_BUTTON ||
        protocol.clients[0].output[1].event_code != BTN_LEFT ||
        protocol.clients[0].output[1].event_value != 0)
        goto done;

    button.code = BTN_RIGHT;
    input.pointer_x = 320;
    input.pointer_y = 200;
    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        protocol.clients[0].output_count != 3)
        goto done;
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        protocol.clients[0].output_count != 4 ||
        protocol.clients[0].output[2].event_code != BTN_RIGHT ||
        protocol.clients[0].output[2].event_value != 1 ||
        protocol.clients[0].output[3].event_code != BTN_RIGHT ||
        protocol.clients[0].output[3].event_value != 0)
        goto done;

    /*
     * Dragging the lower-right frame edge must produce one resize request,
     * not mouse-button or pointer-motion input delivered to the application.
     */
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;
    button.code = BTN_LEFT;
    input.pointer_x = 476;
    input.pointer_y = 316;
    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        !desktop_button_is_consumed(&input, BTN_LEFT) ||
        input.drag_id != 0 ||
        protocol.clients[0].output_count != 0)
        goto done;

    motion.kind = LH_INPUT_POINTER_REL;
    motion.code = REL_X;
    motion.value = 30;
    if (desktop_input_event(&motion, &input) != 0 ||
        input.pointer_x != 506 ||
        protocol.clients[0].output_count != 0)
        goto done;
    motion.code = REL_Y;
    motion.value = 20;
    if (desktop_input_event(&motion, &input) != 0 ||
        input.pointer_y != 336 ||
        protocol.clients[0].output_count != 0)
        goto done;

    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 1 ||
        protocol.clients[0].output[0].type != LH_PROTOCOL_EVENT ||
        protocol.clients[0].output[0].event_kind !=
            LH_PROTOCOL_EVENT_RESIZE ||
        protocol.clients[0].output[0].x != 300 ||
        protocol.clients[0].output[0].y != 180 ||
        protocol.clients[0].output[0].width != 210 ||
        protocol.clients[0].output[0].height != 160 ||
        !protocol.clients[0].resize_pending ||
        protocol.clients[1].output_count != 0)
        goto done;

    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;
    input.pointer_x = 320;
    input.pointer_y = 200;
    button.value = 1;

    /*
     * A button release must return to the client that received its press,
     * even if keyboard focus changes while the physical button is held.
     */
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;
    button.code = BTN_LEFT;
    input.pointer_x = 320;
    input.pointer_y = 200;
    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        input.pointer_button_targets[BTN_LEFT] != app_id ||
        protocol.clients[0].output_count != 1 ||
        protocol.clients[1].output_count != 0)
        goto done;
    if (lh_compositor_focus(&compositor, second_app_id) != 0 ||
        lh_protocol_server_sync_focus(&protocol, &compositor) != 0)
        goto done;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;
    input.pointer_x = 60;
    input.pointer_y = 150;
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        input.pointer_button_targets[BTN_LEFT] != 0 ||
        protocol.clients[0].output_count != 1 ||
        protocol.clients[0].output[0].event_code != BTN_LEFT ||
        protocol.clients[0].output[0].event_value != 0 ||
        protocol.clients[1].output_count != 0)
        goto done;
    if (lh_compositor_focus(&compositor, app_id) != 0 ||
        lh_protocol_server_sync_focus(&protocol, &compositor) != 0)
        goto done;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;

    /*
     * Keyboard key-up and generated text stay with the client that received
     * key-down, even if focus changes before the key is released.
     */
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;
    {
        LhInputEvent key;
        memset(&key, 0, sizeof(key));
        key.kind = LH_INPUT_KEY;
        key.code = KEY_A;
        key.value = 1;
        if (desktop_input_event(&key, &input) != 0 ||
            input.key_targets[KEY_A] != app_id ||
            protocol.clients[0].output_count != 2 ||
            protocol.clients[0].output[0].event_kind != LH_INPUT_KEY ||
            protocol.clients[0].output[0].event_code != KEY_A ||
            protocol.clients[0].output[0].event_value != 1 ||
            protocol.clients[0].output[1].event_kind !=
                LH_PROTOCOL_EVENT_TEXT ||
            protocol.clients[0].output[1].event_code != 'a' ||
            protocol.clients[1].output_count != 0)
            goto done;
        if (lh_compositor_focus(&compositor, second_app_id) != 0 ||
            lh_protocol_server_sync_focus(&protocol, &compositor) != 0)
            goto done;
        protocol.clients[0].output_head = 0;
        protocol.clients[0].output_count = 0;
        protocol.clients[1].output_head = 0;
        protocol.clients[1].output_count = 0;
        key.value = 0;
        if (desktop_input_event(&key, &input) != 0 ||
            input.key_targets[KEY_A] != 0 ||
            protocol.clients[0].output_count != 1 ||
            protocol.clients[0].output[0].event_kind != LH_INPUT_KEY ||
            protocol.clients[0].output[0].event_code != KEY_A ||
            protocol.clients[0].output[0].event_value != 0 ||
            protocol.clients[1].output_count != 0)
            goto done;
        if (lh_compositor_focus(&compositor, app_id) != 0 ||
            lh_protocol_server_sync_focus(&protocol, &compositor) != 0)
            goto done;
        protocol.clients[0].output_head = 0;
        protocol.clients[0].output_count = 0;
        protocol.clients[1].output_head = 0;
        protocol.clients[1].output_count = 0;


    }

    /*
     * Aggregate key/button state across independent keyboards and mice.
     * The first release must not clear a state still held by the other device.
     */
    memset(aggregate_devices, 0, sizeof(aggregate_devices));
    for (i = 0; i < 2; ++i) {
        aggregate_devices[i].fd = (int)(100 + i);
        aggregate_devices[i].keyboard = 1;
        aggregate_devices[i].pointer = 1;
        lh_input_decoder_init(&aggregate_devices[i].decoder);
    }
    input.devices = aggregate_devices;
    input.device_count = 2;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;
    {
        LhInputEvent key;
        memset(&key, 0, sizeof(key));
        key.kind = LH_INPUT_KEY;
        key.code = KEY_B;
        key.value = 1;
        desktop_test_set_device_key(&aggregate_devices[0], KEY_B, 1);
        if (desktop_input_event(&key, &input) != 0 ||
            input.key_targets[KEY_B] != app_id ||
            protocol.clients[0].output_count != 2)
            goto done;
        desktop_test_set_device_key(&aggregate_devices[1], KEY_B, 1);
        if (desktop_input_event(&key, &input) != 0 ||
            protocol.clients[0].output_count != 2)
            goto done;
        {
            LhInputEvent dropped;
            memset(&dropped, 0, sizeof(dropped));
            dropped.kind = LH_INPUT_SYN_DROPPED;
            dropped.code = SYN_DROPPED;
            aggregate_devices[0].decoder.dropped = 1;
            if (desktop_input_event(&dropped, &input) != 0 ||
                input.key_targets[KEY_B] != app_id ||
                protocol.clients[0].output_count != 3 ||
                protocol.clients[0].output[2].event_kind !=
                    LH_INPUT_SYN_DROPPED)
                goto done;
        }
        protocol.clients[0].output_head = 0;
        protocol.clients[0].output_count = 0;
        desktop_test_set_device_key(&aggregate_devices[0], KEY_B, 0);
        key.value = 0;
        if (desktop_input_event(&key, &input) != 0 ||
            input.key_targets[KEY_B] != app_id ||
            protocol.clients[0].output_count != 0)
            goto done;
        desktop_test_set_device_key(&aggregate_devices[1], KEY_B, 0);
        if (desktop_input_event(&key, &input) != 0 ||
            input.key_targets[KEY_B] != 0 ||
            protocol.clients[0].output_count != 1 ||
            protocol.clients[0].output[0].event_kind != LH_INPUT_KEY ||
            protocol.clients[0].output[0].event_code != KEY_B ||
            protocol.clients[0].output[0].event_value != 0)
            goto done;
        desktop_test_set_device_key(&aggregate_devices[0], KEY_B, 0);
        aggregate_devices[0].decoder.dropped = 0;
    }

    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;
    {
        LhInputEvent multi_button;
        memset(&multi_button, 0, sizeof(multi_button));
        multi_button.kind = LH_INPUT_POINTER_BUTTON;
        multi_button.code = BTN_LEFT;
        multi_button.value = 1;
        input.pointer_x = 320;
        input.pointer_y = 200;
        desktop_test_set_device_key(&aggregate_devices[0], BTN_LEFT, 1);
        if (desktop_input_event(&multi_button, &input) != 0 ||
            input.pointer_button_targets[BTN_LEFT] != app_id ||
            protocol.clients[0].output_count != 1)
            goto done;
        desktop_test_set_device_key(&aggregate_devices[1], BTN_LEFT, 1);
        if (desktop_input_event(&multi_button, &input) != 0 ||
            protocol.clients[0].output_count != 1)
            goto done;
        {
            LhInputEvent dropped;
            memset(&dropped, 0, sizeof(dropped));
            dropped.kind = LH_INPUT_SYN_DROPPED;
            dropped.code = SYN_DROPPED;
            aggregate_devices[0].decoder.dropped = 1;
            if (desktop_input_event(&dropped, &input) != 0 ||
                input.pointer_button_targets[BTN_LEFT] != app_id ||
                protocol.clients[0].output_count != 2 ||
                protocol.clients[0].output[1].event_kind !=
                    LH_INPUT_SYN_DROPPED)
                goto done;
        }
        protocol.clients[0].output_head = 0;
        protocol.clients[0].output_count = 0;
        desktop_test_set_device_key(&aggregate_devices[0], BTN_LEFT, 0);
        multi_button.value = 0;
        if (desktop_input_event(&multi_button, &input) != 0 ||
            input.pointer_button_targets[BTN_LEFT] != app_id ||
            protocol.clients[0].output_count != 0)
            goto done;
        desktop_test_set_device_key(&aggregate_devices[1], BTN_LEFT, 0);
        if (desktop_input_event(&multi_button, &input) != 0 ||
            input.pointer_button_targets[BTN_LEFT] != 0 ||
            protocol.clients[0].output_count != 1 ||
            protocol.clients[0].output[0].event_kind !=
                LH_INPUT_POINTER_BUTTON ||
            protocol.clients[0].output[0].event_code != BTN_LEFT ||
            protocol.clients[0].output[0].event_value != 0)
            goto done;
        desktop_test_set_device_key(&aggregate_devices[0], BTN_LEFT, 0);
        aggregate_devices[0].decoder.dropped = 0;
    }
    /*
     * A directory-level hotplug rescan invalidates every old descriptor.
     * Mark every device dropped before dispatch so stale pressed bits cannot
     * keep a client key/button capture alive after those descriptors close.
     */
    {
        LhInputEvent key = {
            .kind = LH_INPUT_KEY,
            .code = KEY_C,
            .value = 1
        };
        LhInputEvent pointer_button = {
            .kind = LH_INPUT_POINTER_BUTTON,
            .code = BTN_RIGHT,
            .value = 1
        };
        LhInputEvent dropped = {
            .kind = LH_INPUT_SYN_DROPPED,
            .code = SYN_DROPPED,
            .value = 0,
            .time_us = 0
        };

        desktop_test_set_device_key(&aggregate_devices[0], KEY_C, 1);
        if (desktop_input_event(&key, &input) != 0 ||
            input.key_targets[KEY_C] != app_id)
            goto done;
        desktop_test_set_device_key(&aggregate_devices[1], BTN_RIGHT, 1);
        if (desktop_input_event(&pointer_button, &input) != 0 ||
            input.pointer_button_targets[BTN_RIGHT] != app_id)
            goto done;

        protocol.clients[0].output_head = 0;
        protocol.clients[0].output_count = 0;
        protocol.clients[1].output_head = 0;
        protocol.clients[1].output_count = 0;
        desktop_input_mark_devices_dropped(&input);
        if (!aggregate_devices[0].decoder.dropped ||
            !aggregate_devices[1].decoder.dropped ||
            desktop_input_event(&dropped, &input) != 0 ||
            input.key_targets[KEY_C] != 0 ||
            input.pointer_button_targets[BTN_RIGHT] != 0 ||
            protocol.clients[0].output_count != 3 ||
            protocol.clients[0].output[0].event_kind != LH_INPUT_KEY ||
            protocol.clients[0].output[0].event_code != KEY_C ||
            protocol.clients[0].output[0].event_value != 0 ||
            protocol.clients[0].output[1].event_kind !=
                LH_INPUT_POINTER_BUTTON ||
            protocol.clients[0].output[1].event_code != BTN_RIGHT ||
            protocol.clients[0].output[1].event_value != 0 ||
            protocol.clients[0].output[2].event_kind !=
                LH_INPUT_SYN_DROPPED)
            goto done;
    }

    input.devices = NULL;
    input.device_count = 0;

    /* A dropped device releases keys and buttons on their original client. */
    {
        LhInputEvent key;
        memset(&key, 0, sizeof(key));
        key.kind = LH_INPUT_KEY;
        key.code = KEY_A;
        key.value = 1;
        if (desktop_input_event(&key, &input) != 0 ||
            input.key_targets[KEY_A] != app_id)
            goto done;
    }
    button.code = BTN_LEFT;
    button.value = 1;
    input.pointer_x = 320;
    input.pointer_y = 200;
    if (desktop_input_event(&button, &input) != 0 ||
        input.pointer_button_targets[BTN_LEFT] != app_id)
        goto done;
    if (lh_compositor_focus(&compositor, second_app_id) != 0 ||
        lh_protocol_server_sync_focus(&protocol, &compositor) != 0)
        goto done;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;
    {
        LhInputEvent dropped;
        memset(&dropped, 0, sizeof(dropped));
        dropped.kind = LH_INPUT_SYN_DROPPED;
        dropped.code = SYN_DROPPED;
        if (desktop_input_event(&dropped, &input) != 0 ||
            input.key_targets[KEY_A] != 0 ||
            input.pointer_button_targets[BTN_LEFT] != 0 ||
            protocol.clients[0].output_count != 2 ||
            protocol.clients[0].output[0].event_kind != LH_INPUT_KEY ||
            protocol.clients[0].output[0].event_code != KEY_A ||
            protocol.clients[0].output[0].event_value != 0 ||
            protocol.clients[0].output[1].event_kind !=
                LH_INPUT_POINTER_BUTTON ||
            protocol.clients[0].output[1].event_code != BTN_LEFT ||
            protocol.clients[0].output[1].event_value != 0 ||
            protocol.clients[1].output_count != 1 ||
            protocol.clients[1].output[0].event_kind !=
                LH_INPUT_SYN_DROPPED)
            goto done;
    }
    if (lh_compositor_focus(&compositor, app_id) != 0 ||
        lh_protocol_server_sync_focus(&protocol, &compositor) != 0)
        goto done;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[1].output_head = 0;
    protocol.clients[1].output_count = 0;

    /*
     * The titlebar maximize button requests the output work area through the
     * same client-owned shared-surface resize handshake as edge resizing.
     */
    protocol.clients[0].resize_pending = 0;
    protocol.clients[0].pending_x = 0;
    protocol.clients[0].pending_y = 0;
    protocol.clients[0].pending_width = 0;
    protocol.clients[0].pending_height = 0;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;
    protocol.clients[0].width = 180;
    protocol.clients[0].height = 140;
    if (lh_compositor_window_move(&compositor, input.bar_window, 0, 4) != 0 ||
        lh_compositor_window_move(&compositor,
                                  input.taskbar_window, 0, 430) != 0)
        goto done;
    input.pointer_x = 447;
    input.pointer_y = 168;
    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        !desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 1 ||
        protocol.clients[0].output[0].type != LH_PROTOCOL_EVENT ||
        protocol.clients[0].output[0].event_kind !=
            LH_PROTOCOL_EVENT_RESIZE ||
        protocol.clients[0].output[0].x != 8 ||
        protocol.clients[0].output[0].y != 60 ||
        protocol.clients[0].output[0].width != 624 ||
        protocol.clients[0].output[0].height != 370 ||
        !protocol.clients[0].resize_pending ||
        protocol.clients[0].pending_resize_action !=
            LH_PROTOCOL_RESIZE_MAXIMIZE)
        goto done;
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 1)
        goto done;

    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        !desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 1 ||
        !protocol.clients[0].resize_pending ||
        protocol.clients[0].pending_resize_action !=
            LH_PROTOCOL_RESIZE_MAXIMIZE)
        goto done;
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 1)
        goto done;

    protocol.clients[0].resize_pending = 0;
    protocol.clients[0].pending_x = 0;
    protocol.clients[0].pending_y = 0;
    protocol.clients[0].pending_width = 0;
    /*
     * Commit the first resize as the client would, then click the same
     * titlebar control again. The server must request the saved normal
     * geometry, not the maximize work area a second time.
     */
    if (lh_compositor_window_maximize(
            &compositor, app_id, 8, 60, 624, 370) != 0)
        goto done;
    protocol.clients[0].width = 624;
    protocol.clients[0].height = 370;
    protocol.clients[0].resize_pending = 0;
    protocol.clients[0].pending_resize_action = LH_PROTOCOL_RESIZE_NORMAL;
    protocol.clients[0].pending_x = 0;
    protocol.clients[0].pending_y = 0;
    protocol.clients[0].pending_width = 0;
    protocol.clients[0].pending_height = 0;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;

    /*
     * A restore must not depend on being able to query the current work area.
     * An invalid topbar reference simulates shell reconfiguration.
     */
    input.bar_window = UINT32_MAX;
    input.pointer_x = 599;
    input.pointer_y = 48;
    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        !desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 1 ||
        protocol.clients[0].output[0].type != LH_PROTOCOL_EVENT ||
        protocol.clients[0].output[0].event_kind !=
            LH_PROTOCOL_EVENT_RESIZE ||
        protocol.clients[0].output[0].x != 300 ||
        protocol.clients[0].output[0].y != 180 ||
        protocol.clients[0].output[0].width != 180 ||
        protocol.clients[0].output[0].height != 140 ||
        !protocol.clients[0].resize_pending ||
        protocol.clients[0].pending_resize_action !=
            LH_PROTOCOL_RESIZE_RESTORE)
        goto done;
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        desktop_button_is_consumed(&input, BTN_LEFT))
        goto done;
    if (lh_compositor_window_restore(&compositor, app_id) != 0)
        goto done;
    protocol.clients[0].width = 180;
    protocol.clients[0].height = 140;
    protocol.clients[0].resize_pending = 0;
    protocol.clients[0].pending_resize_action = LH_PROTOCOL_RESIZE_NORMAL;
    protocol.clients[0].pending_x = 0;
    protocol.clients[0].pending_y = 0;
    protocol.clients[0].pending_width = 0;
    protocol.clients[0].pending_height = 0;
    protocol.clients[0].output_head = 0;
    protocol.clients[0].output_count = 0;

    input.bar_window = shell.topbar_window;
    button.code = BTN_LEFT;
    input.pointer_x = 465;
    input.pointer_y = 168;
    button.value = 1;
    if (desktop_input_event(&button, &input) != 0 ||
        !desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 1 ||
        protocol.clients[0].output[0].event_kind != LH_PROTOCOL_EVENT_CLOSE ||
        protocol.clients[0].output[0].event_value != 1)
        goto done;
    button.value = 0;
    if (desktop_input_event(&button, &input) != 0 ||
        desktop_button_is_consumed(&input, BTN_LEFT) ||
        protocol.clients[0].output_count != 1)
        goto done;

    input.drag_id = app_id;
    if (lh_compositor_window_destroy(&compositor, app_id) != 0)
        goto done;
    protocol.clients[0].window_id = 0;
    memset(&motion, 0, sizeof(motion));
    motion.kind = LH_INPUT_POINTER_REL;
    motion.code = REL_X;
    motion.value = 1;
    if (desktop_input_event(&motion, &input) != 0 ||
        input.drag_id != 0)
        goto done;

    result = 0;

done:
    lh_protocol_server_close(&protocol, &compositor);
    lh_compositor_destroy(&compositor);
    if (pair[0] >= 0)
        close(pair[0]);
    if (pair[1] >= 0)
        close(pair[1]);
    if (second_pair[0] >= 0)
        close(second_pair[0]);
    if (second_pair[1] >= 0)
        close(second_pair[1]);
    return result;
}


static int copy_compositor_to_scanout_buffer(const LhCompositor *compositor,
                                              void *map, uint32_t pitch,
                                              uint64_t size,
                                              const LhRect *damage,
                                              size_t damage_count)
{
    size_t i;

    if (!compositor || !map || (damage_count && !damage)) {
        errno = EINVAL;
        return -1;
    }
    for (i = 0; i < damage_count; ++i) {
        const LhRect *r = &damage[i];
        uint64_t right = (uint64_t)(uint32_t)r->x + r->width;
        uint64_t bottom = (uint64_t)(uint32_t)r->y + r->height;
        size_t row_bytes;
        uint32_t y;

        if (r->x < 0 || r->y < 0 ||
            right > compositor->output.width ||
            bottom > compositor->output.height ||
            right > (uint64_t)pitch / sizeof(uint32_t)) {
            errno = ERANGE;
            return -1;
        }
        row_bytes = (size_t)r->width * sizeof(uint32_t);
        for (y = (uint32_t)r->y; y < (uint32_t)bottom; ++y) {
            uint64_t destination_end =
                (uint64_t)y * pitch +
                right * sizeof(uint32_t);
            if (destination_end > size) {
                errno = ERANGE;
                return -1;
            }
            unsigned char *dst = (unsigned char *)map +
                                 (size_t)y * pitch +
                                 (size_t)(uint32_t)r->x * sizeof(uint32_t);
            const unsigned char *src =
                (const unsigned char *)compositor->output.pixels +
                ((size_t)y * compositor->output.stride +
                 (uint32_t)r->x) * sizeof(uint32_t);
            memcpy(dst, src, row_bytes);
        }
    }
    return 0;
}

static int copy_compositor_to_scanout(const LhCompositor *compositor,
                                      DrmDisplay *display,
                                      const LhRect *damage,
                                      size_t damage_count)
{
    if (!display) {
        errno = EINVAL;
        return -1;
    }
    return copy_compositor_to_scanout_buffer(compositor, display->map,
        display->pitch, display->size, damage, damage_count);
}

static int synchronize_back_buffer(const LhCompositor *compositor,
                                   DrmDisplay *display)
{
    unsigned int back;
    void *map;
    uint32_t pitch;
    uint64_t size;

    if (!compositor || !display ||
        display->pending_damage_count > LH_COMPOSITOR_MAX_DAMAGE ||
        display->front_buffer > 1) {
        errno = EINVAL;
        return -1;
    }
    if (display->page_flip_pending) {
        errno = EBUSY;
        return -1;
    }
    if (!display->pending_damage_count)
        return 0;

    back = display->front_buffer ^ 1u;
    if (back == 0) {
        map = display->map;
        pitch = display->pitch;
        size = display->size;
    } else {
        map = display->back_map;
        pitch = display->back_pitch;
        size = display->back_size;
    }
    if (!map || map == MAP_FAILED) {
        errno = EFAULT;
        return -1;
    }
    if (copy_compositor_to_scanout_buffer(
            compositor, map, pitch, size,
            display->pending_damage,
            display->pending_damage_count) != 0)
        return -1;

    display->pending_damage_count = 0;
    return 0;
}

int lh_drm_compositor_run(const char *path)
{
    DrmDisplay display;
    drmModeRes *resources = NULL;
    DrmPick pick;
    LhCompositor compositor;
    LhInputDevice input_devices[LH_INPUT_MAX_DEVICES];
    LhProtocolServer protocol_server;
    LhShell shell;
    DesktopInput input;
    LhProcessSupervisor processes;
    uint64_t dumb_cap = 0;
    uint64_t map_offset = 0;
    uint32_t handles[4] = {0, 0, 0, 0};
    uint32_t pitches[4] = {0, 0, 0, 0};
    uint32_t offsets[4] = {0, 0, 0, 0};
    int input_count = 0;
    int input_watch_fd = -1;
    int scene_ready = 0;
    int tty_fd = -1;
    int vt_ready = 0;
    int kd_changed = 0;
    int vt_active = 0;
    int old_kd_mode = KD_TEXT;
    int usr1_installed = 0;
    int usr2_installed = 0;
    struct vt_mode old_vt_mode;
    struct vt_mode process_vt_mode;
    struct vt_stat vt_state;
    struct sigaction action;
    struct sigaction vt_action;
    struct sigaction old_usr1;
    struct sigaction old_usr2;
    struct sigaction old_int;
    struct sigaction old_term;
    struct sigaction old_hup;
    struct sigaction old_quit;
    struct sigaction old_tstp;
    struct sigaction old_pipe;
    drmEventContext drm_events;
    int int_installed = 0;
    int term_installed = 0;
    int hup_installed = 0;
    int quit_installed = 0;
    int tstp_installed = 0;
    int pipe_installed = 0;
    int rc;
    int result = 1;

    memset(&display, 0, sizeof(display));
    memset(&pick, 0, sizeof(pick));
    memset(&compositor, 0, sizeof(compositor));
    memset(&input, 0, sizeof(input));
    lh_process_supervisor_init(&processes);
    lh_protocol_server_init(&protocol_server);
    memset(&action, 0, sizeof(action));
    memset(&vt_action, 0, sizeof(vt_action));
    memset(&old_vt_mode, 0, sizeof(old_vt_mode));
    memset(&process_vt_mode, 0, sizeof(process_vt_mode));
    memset(&drm_events, 0, sizeof(drm_events));
    drm_events.version = DRM_EVENT_CONTEXT_VERSION;
    drm_events.page_flip_handler = page_flip_handler;
    display.fd = -1;
    display.map = MAP_FAILED;
    display.back_map = MAP_FAILED;
    display.front_buffer = 0;

    if (!path || !*path) {
        fprintf(stderr, "invalid DRM device path\n");
        return 2;
    }

    display.fd = open(path, O_RDWR | O_CLOEXEC);
    if (display.fd < 0) {
        fprintf(stderr, "open(%s): %s\n", path, strerror(errno));
        return 1;
    }

    tty_fd = open("/dev/tty", O_RDWR | O_CLOEXEC);
    if (tty_fd < 0) {
        perror("open controlling VT");
        goto done;
    }
    {
        const char *tty_path = ttyname(tty_fd);
        int tty_number = 0;
        if (!tty_path || sscanf(tty_path, "/dev/tty%d", &tty_number) != 1 ||
            ioctl(tty_fd, VT_GETSTATE, &vt_state) != 0 ||
            vt_state.v_active != (unsigned short)tty_number ||
            ioctl(tty_fd, VT_GETMODE, &old_vt_mode) != 0 ||
            ioctl(tty_fd, KDGETMODE, &old_kd_mode) != 0) {
            fprintf(stderr, "run from the active /dev/ttyN virtual terminal\n");
            goto done;
        }
    }

    g_stop_requested = 0;
    g_vt_release_requested = 0;
    g_vt_acquire_requested = 0;
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    if (sigaction(SIGINT, &action, &old_int) != 0) {
        perror("sigaction(SIGINT)");
        goto done;
    }
    int_installed = 1;
    if (sigaction(SIGTERM, &action, &old_term) != 0) {
        perror("sigaction(SIGTERM)");
        goto done;
    }
    term_installed = 1;
    if (sigaction(SIGHUP, &action, &old_hup) != 0) {
        perror("sigaction(SIGHUP)");
        goto done;
    }
    hup_installed = 1;
    if (sigaction(SIGQUIT, &action, &old_quit) != 0) {
        perror("sigaction(SIGQUIT)");
        goto done;
    }
    quit_installed = 1;
    if (sigaction(SIGTSTP, &action, &old_tstp) != 0) {
        perror("sigaction(SIGTSTP)");
        goto done;
    }
    tstp_installed = 1;
    if (sigaction(SIGPIPE, &action, &old_pipe) != 0) {
        perror("sigaction(SIGPIPE)");
        goto done;
    }
    pipe_installed = 1;

    vt_action.sa_handler = on_vt_release;
    sigemptyset(&vt_action.sa_mask);
    vt_action.sa_flags = 0;
    if (sigaction(SIGUSR1, &vt_action, &old_usr1) != 0) {
        perror("sigaction(SIGUSR1)");
        goto done;
    }
    usr1_installed = 1;
    vt_action.sa_handler = on_vt_acquire;
    if (sigaction(SIGUSR2, &vt_action, &old_usr2) != 0) {
        perror("sigaction(SIGUSR2)");
        goto done;
    }
    usr2_installed = 1;

    process_vt_mode = old_vt_mode;
    process_vt_mode.mode = VT_PROCESS;
    process_vt_mode.waitv = 0;
    process_vt_mode.relsig = SIGUSR1;
    process_vt_mode.acqsig = SIGUSR2;
    process_vt_mode.frsig = 0;
    if (ioctl(tty_fd, VT_SETMODE, &process_vt_mode) != 0) {
        perror("VT_SETMODE(VT_PROCESS)");
        goto done;
    }
    vt_ready = 1;
    if (ioctl(tty_fd, KDSETMODE, KD_GRAPHICS) != 0) {
        perror("KDSETMODE(KD_GRAPHICS)");
        goto done;
    }
    kd_changed = 1;
    vt_active = 1;

    rc = drmIsMaster(display.fd);
    if (rc != 1) {
        fprintf(stderr,
                "DRM master required; switch to a dedicated Linux VT\n");
        goto done;
    }
    if (drmGetCap(display.fd, DRM_CAP_DUMB_BUFFER, &dumb_cap) != 0 ||
        dumb_cap == 0) {
        fprintf(stderr, "DRM dumb buffers are unavailable\n");
        goto done;
    }

    resources = drmModeGetResources(display.fd);
    if (!resources || select_display(display.fd, resources, &pick) != 0) {
        fprintf(stderr, "no usable connected DRM connector/CRTC\n");
        goto done;
    }

    if (pick.mode.hdisplay < 2 || pick.mode.vdisplay < 2) {
        fprintf(stderr, "selected display mode is too small\n");
        goto done;
    }
    display.crtc_id = pick.crtc_id;
    display.connector_id = pick.connector_id;
    display.old_crtc = drmModeGetCrtc(display.fd, display.crtc_id);
    if (!display.old_crtc || save_old_connectors(&display, resources) != 0) {
        perror("save current display state");
        goto done;
    }

    rc = drmModeCreateDumbBuffer(display.fd, pick.mode.hdisplay,
                                 pick.mode.vdisplay, 32, 0,
                                 &display.handle, &display.pitch,
                                 &display.size);
    if (rc != 0) {
        print_drm_error("create compositor dumb buffer", rc);
        goto done;
    }
    if (display.pitch < pick.mode.hdisplay * 4u ||
        (display.pitch % sizeof(uint32_t)) != 0 ||
        display.size > SIZE_MAX ||
        display.size < (uint64_t)display.pitch * pick.mode.vdisplay) {
        fprintf(stderr, "invalid compositor scanout geometry\n");
        goto done;
    }

    rc = drmModeMapDumbBuffer(display.fd, display.handle, &map_offset);
    if (rc != 0) {
        print_drm_error("map compositor dumb buffer", rc);
        goto done;
    }
    if ((uint64_t)(off_t)map_offset != map_offset) {
        fprintf(stderr, "DRM map offset exceeds off_t range\n");
        goto done;
    }
    display.map = mmap(NULL, (size_t)display.size,
                       PROT_READ | PROT_WRITE, MAP_SHARED,
                       display.fd, (off_t)map_offset);
    if (display.map == MAP_FAILED) {
        perror("mmap compositor dumb buffer");
        goto done;
    }

    rc = drmModeCreateDumbBuffer(display.fd, pick.mode.hdisplay,
                                 pick.mode.vdisplay, 32, 0,
                                 &display.back_handle, &display.back_pitch,
                                 &display.back_size);
    if (rc != 0) {
        print_drm_error("create back compositor dumb buffer", rc);
        goto done;
    }
    if (display.back_pitch < pick.mode.hdisplay * 4u ||
        (display.back_pitch % sizeof(uint32_t)) != 0 ||
        display.back_size > SIZE_MAX ||
        display.back_size < (uint64_t)display.back_pitch * pick.mode.vdisplay) {
        fprintf(stderr, "invalid back compositor scanout geometry\n");
        goto done;
    }
    {
        uint64_t back_offset = 0;
        rc = drmModeMapDumbBuffer(display.fd, display.back_handle,
                                  &back_offset);
        if (rc != 0) {
            print_drm_error("map back compositor dumb buffer", rc);
            goto done;
        }
        if ((uint64_t)(off_t)back_offset != back_offset) {
            fprintf(stderr, "back DRM map offset exceeds off_t range\n");
            goto done;
        }
        display.back_map = mmap(NULL, (size_t)display.back_size,
                                PROT_READ | PROT_WRITE, MAP_SHARED,
                                display.fd, (off_t)back_offset);
        if (display.back_map == MAP_FAILED) {
            perror("mmap back compositor dumb buffer");
            goto done;
        }
    }

    if (lh_compositor_init(&compositor, pick.mode.hdisplay,
                           pick.mode.vdisplay,
                           UINT32_C(0x00131b24)) != 0) {
        fprintf(stderr, "initialize compositor scene failed\n");
        goto done;
    }
    scene_ready = 1;
    if (lh_protocol_server_open(&protocol_server) != 0)
        fprintf(stderr, "LOCAL_CLIENTS=DISABLED: %s\n", strerror(errno));

    if (lh_shell_create(&compositor, &shell) != 0) {
        fprintf(stderr, "create native Plex shell failed\n");
        goto done;
    }
    input.compositor = &compositor;
    input.protocol = &protocol_server;
    input.shell = &shell;
    input.processes = &processes;
    input.devices = input_devices;
    input.primary_window = shell.main_window;
    input.bar_window = shell.topbar_window;
    input.taskbar_window = shell.taskbar_window;
    input.sidebar_window = shell.sidebar_window;
    input.pointer_x = (int32_t)(pick.mode.hdisplay / 2u);
    input.pointer_y = (int32_t)(pick.mode.vdisplay / 2u);
    (void)lh_compositor_cursor_move(&compositor,
                                    input.pointer_x, input.pointer_y);

    handles[0] = display.handle;
    pitches[0] = display.pitch;
    offsets[0] = 0;
    rc = drmModeAddFB2(display.fd, pick.mode.hdisplay, pick.mode.vdisplay,
                       DRM_FORMAT_XRGB8888, handles, pitches, offsets,
                       &display.fb_id, 0);
    if (rc != 0) {
        print_drm_error("drmModeAddFB2(compositor primary)", rc);
        goto done;
    }

    handles[0] = display.back_handle;
    pitches[0] = display.back_pitch;
    offsets[0] = 0;
    rc = drmModeAddFB2(display.fd, pick.mode.hdisplay, pick.mode.vdisplay,
                       DRM_FORMAT_XRGB8888, handles, pitches, offsets,
                       &display.back_fb_id, 0);
    if (rc != 0) {
        print_drm_error("drmModeAddFB2(compositor back)", rc);
        goto done;
    }

    {
        LhRect initial_damage = {
            0, 0, compositor.output.width, compositor.output.height
        };
        (void)lh_compositor_compose(&compositor);
        if (copy_compositor_to_scanout(&compositor, &display,
                                       &initial_damage, 1) != 0 ||
            copy_compositor_to_scanout_buffer(&compositor,
                display.back_map, display.back_pitch, display.back_size,
                &initial_damage, 1) != 0) {
            perror("initial double-buffer compositor scanout copy");
            goto done;
        }
    }

    if (g_stop_requested) {
        result = 0;
        goto done;
    }
    rc = drmModeSetCrtc(display.fd, display.crtc_id,
                        display.front_buffer == 0
                            ? display.fb_id : display.back_fb_id, 0, 0,
                        &display.connector_id, 1, &pick.mode);
    if (rc != 0) {
        print_drm_error("activate compositor scanout", rc);
        goto done;
    }
    display.modeset_active = 1;
    puts("KMS_PAGE_FLIP=DOUBLE_BUFFERED_EVENT");

    /*
     * Arm hotplug notifications before discovery. Devices created while the
     * initial directory scan runs are either discovered immediately or leave
     * a queued event that forces a clean rescan.
     */
    input_watch_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (input_watch_fd >= 0 &&
        inotify_add_watch(input_watch_fd, "/dev/input",
                          IN_CREATE | IN_DELETE | IN_MOVED_FROM |
                          IN_MOVED_TO | IN_ATTRIB) < 0) {
        perror("inotify_add_watch(/dev/input)");
        close(input_watch_fd);
        input_watch_fd = -1;
    }
    input_count = lh_input_discover(input_devices, LH_INPUT_MAX_DEVICES);
    if (input_count < 0) {
        perror("evdev discovery");
        input_count = 0;
    }
    if (lh_input_configure_pointer_bounds(input_devices,
            (size_t)input_count, compositor.output.width,
            compositor.output.height) != 0) {
        perror("configure absolute pointer range");
        goto done;
    }
    input.device_count = (size_t)input_count;
    desktop_refresh_keyboard_state(&input);
    if (input_watch_fd < 0)
        puts("EVDEV_HOTPLUG=DISABLED");

    printf("LONGHORN_NATIVE_COMPOSITOR=ACTIVE\n");
    printf("MODE=%s %ux%u @ %uHz\n", pick.mode.name,
           pick.mode.hdisplay, pick.mode.vdisplay, pick.mode.vrefresh);
    printf("INPUT_DEVICES=%d\n", input_count);
    puts("ESC exits; TAB switches focus; click focuses; drag moves app windows.");
    fflush(stdout);

    result = 0;
    while (!g_stop_requested) {
        int active_inputs = 0;
        int events;
        int damaged;
        LhRect damage[LH_COMPOSITOR_MAX_DAMAGE];
        int full_damage = 0;
        size_t damage_count = 0;
        int i;

        if (g_vt_release_requested && vt_active) {
            {
                unsigned int attempts = 0;
                while (display.page_flip_pending && attempts < 5) {
                    if (dispatch_page_flip(&display, &drm_events, 1000) != 0) {
                        perror("wait for KMS page flip before VT release");
                        result = 1;
                        break;
                    }
                    ++attempts;
                }
                if (display.page_flip_pending) {
                    fprintf(stderr,
                        "KMS page flip did not complete before VT release\n");
                    result = 1;
                }
            }
            if (!display.page_flip_pending &&
                synchronize_back_buffer(&compositor, &display) != 0) {
                perror("synchronize idle scanout buffer before VT release");
                result = 1;
            }
            if (result)
                break;
            g_vt_release_requested = 0;
            if (drmDropMaster(display.fd) != 0) {
                perror("drmDropMaster on VT release");
                result = 1;
                break;
            }
            if (ioctl(tty_fd, VT_RELDISP, 1) != 0) {
                perror("VT_RELDISP(release)");
                result = 1;
                break;
            }
            vt_active = 0;
        }
        if (g_vt_acquire_requested && !vt_active) {
            g_vt_acquire_requested = 0;
            if (drmSetMaster(display.fd) != 0) {
                perror("drmSetMaster on VT acquire");
                (void)ioctl(tty_fd, VT_RELDISP, VT_ACKACQ);
                result = 1;
                break;
            }
            if (ioctl(tty_fd, VT_RELDISP, VT_ACKACQ) != 0) {
                perror("VT_RELDISP(acquire)");
                (void)drmDropMaster(display.fd);
                result = 1;
                break;
            }
            /*
             * VT_RELDISP has completed the ownership transfer. Mark the VT
             * active before any operation that can fail so cleanup attempts
             * to restore the saved CRTC while DRM master is still held.
             */
            vt_active = 1;
            {
                LhRect full_damage = {
                    0, 0, compositor.output.width, compositor.output.height
                };
                if (copy_compositor_to_scanout_buffer(&compositor,
                        display.map, display.pitch, display.size,
                        &full_damage, 1) != 0 ||
                    copy_compositor_to_scanout_buffer(&compositor,
                        display.back_map, display.back_pitch, display.back_size,
                        &full_damage, 1) != 0) {
                    perror("resynchronize scanout buffers after VT acquire");
                    result = 1;
                    break;
                }
            }
            rc = drmModeSetCrtc(display.fd, display.crtc_id,
                                display.front_buffer == 0
                                    ? display.fb_id : display.back_fb_id,
                                0, 0, &display.connector_id, 1, &pick.mode);
            if (rc != 0) {
                print_drm_error("restore compositor after VT acquire", rc);
                result = 1;
                break;
            }
        }
        if (!vt_active) {
            struct timespec idle = {0, 50000000L};
            (void)nanosleep(&idle, NULL);
            continue;
        }

        for (i = 0; i < input_count; ++i)
            if (input_devices[i].fd >= 0)
                ++active_inputs;
        events = lh_input_poll(input_devices, (size_t)input_count,
                               16, desktop_input_event, &input);
        if (lh_protocol_server_dispatch(&protocol_server,
                                        &compositor) < 0) {
            perror("local application protocol");
            result = 1;
            break;
        }
        if (lh_process_supervisor_reap(&processes,
                                       desktop_process_exit, NULL) < 0) {
            perror("reap desktop application process");
            result = 1;
            break;
        }
        if (lh_shell_refresh_taskbar(&compositor, &shell) != 0) {
            perror("refresh Plex taskbar");
            result = 1;
            break;
        }
        (void)lh_protocol_server_sync_focus(&protocol_server, &compositor);
        if (input_watch_fd >= 0) {
            union {
                struct inotify_event alignment;
                unsigned char bytes[4096];
            } buffer;
            int changed = 0;
            ssize_t bytes_read;

            for (;;) {
                bytes_read = read(input_watch_fd, buffer.bytes,
                                  sizeof(buffer.bytes));
                if (bytes_read <= 0) {
                    if (bytes_read < 0 && errno == EINTR)
                        continue;
                    if (bytes_read < 0 && errno != EAGAIN &&
                        errno != EWOULDBLOCK) {
                        perror("read evdev hotplug events");
                        close(input_watch_fd);
                        input_watch_fd = -1;
                    }
                    break;
                }
                {
                    size_t offset = 0;
                    while (offset + sizeof(struct inotify_event) <=
                           (size_t)bytes_read) {
                        const struct inotify_event *event =
                            (const struct inotify_event *)(buffer.bytes + offset);
                        size_t event_size = sizeof(*event) + event->len;
                        if (event_size > (size_t)bytes_read - offset)
                            break;
                        if (event->mask & (IN_CREATE | IN_DELETE |
                                           IN_MOVED_FROM | IN_MOVED_TO |
                                           IN_ATTRIB | IN_Q_OVERFLOW))
                            changed = 1;
                        offset += event_size;
                    }
                }
            }
            if (changed) {
                const LhInputEvent lost_input = {
                    .kind = LH_INPUT_SYN_DROPPED,
                    .code = SYN_DROPPED,
                    .value = 0,
                    .time_us = 0
                };
                desktop_input_mark_devices_dropped(&input);
                (void)desktop_input_event(&lost_input, &input);
                lh_input_devices_close(input_devices, (size_t)input_count);
                input_count = lh_input_discover(input_devices,
                                                LH_INPUT_MAX_DEVICES);
                if (input_count < 0) {
                    perror("rescan evdev devices");
                    input_count = 0;
                } else if (lh_input_configure_pointer_bounds(
                               input_devices, (size_t)input_count,
                               compositor.output.width,
                               compositor.output.height) != 0) {
                    perror("configure reconnected pointer range");
                    input_count = 0;
                }
                input.device_count = (size_t)input_count;
                desktop_refresh_keyboard_state(&input);
            }
        }

        if (events < 0) {
            perror("evdev poll");
            result = 1;
            break;
        }
        if (active_inputs == 0) {
            struct timespec idle = {0, 16000000L};
            (void)nanosleep(&idle, NULL);
        }
        if (display.page_flip_pending) {
            if (dispatch_page_flip(&display, &drm_events, 0) != 0) {
                perror("dispatch KMS page flip event");
                result = 1;
                break;
            }
            if (display.page_flip_pending)
                continue;
        }
        if (synchronize_back_buffer(&compositor, &display) != 0) {
            perror("synchronize non-scanning DRM buffer");
            result = 1;
            break;
        }

        damaged = lh_compositor_compose_damage(
            &compositor, damage, LH_COMPOSITOR_MAX_DAMAGE,
            &full_damage);
        if (damaged < 0) {
            fprintf(stderr, "compositor render failed\n");
            result = 1;
            break;
        }
        if (damaged > 0) {
            damage_count = (size_t)damaged;
            {
                unsigned int back = display.front_buffer ^ 1u;
                void *back_map = back == 0 ? display.map : display.back_map;
                uint32_t back_pitch = back == 0
                    ? display.pitch : display.back_pitch;
                uint64_t back_size = back == 0
                    ? display.size : display.back_size;
                uint32_t back_fb = back == 0
                    ? display.fb_id : display.back_fb_id;

                if (copy_compositor_to_scanout_buffer(&compositor,
                        back_map, back_pitch, back_size,
                        damage, damage_count) != 0) {
                    perror("copy damage to back DRM scanout");
                    result = 1;
                    break;
                }
                if (damage_count > LH_COMPOSITOR_MAX_DAMAGE) {
                    errno = EOVERFLOW;
                    perror("pending scanout damage overflow");
                    result = 1;
                    break;
                }
                memcpy(display.pending_damage, damage,
                       damage_count * sizeof(display.pending_damage[0]));
                display.pending_damage_count = damage_count;
                display.pending_buffer = back;
                rc = drmModePageFlip(display.fd, display.crtc_id, back_fb,
                                     DRM_MODE_PAGE_FLIP_EVENT, &display);
                if (rc != 0) {
                    display.pending_damage_count = 0;
                    print_drm_error("queue DRM page flip", rc);
                    result = 1;
                    break;
                }
                display.page_flip_pending = 1;
            }
        }
    }

done:
    if (display.page_flip_pending && display.fd >= 0) {
        unsigned int attempts = 0;
        while (display.page_flip_pending && attempts < 5) {
            if (dispatch_page_flip(&display, &drm_events, 1000) != 0) {
                perror("drain KMS page flip before display restore");
                result = 1;
                break;
            }
            ++attempts;
        }
        if (display.page_flip_pending) {
            fprintf(stderr,
                "KMS page flip remained pending during cleanup\n");
            result = 1;
        }
    }
    if (!display.page_flip_pending && scene_ready &&
        synchronize_back_buffer(&compositor, &display) != 0) {
        perror("synchronize idle DRM buffer during cleanup");
        result = 1;
    }
    if (input_watch_fd >= 0)
        close(input_watch_fd);
    if (input_count > 0)
        lh_input_devices_close(input_devices, (size_t)input_count);
    if (lh_process_supervisor_shutdown(&processes, 1000,
                                       desktop_process_exit, NULL) != 0) {
        perror("shutdown desktop application processes");
        result = 1;
    }
    lh_protocol_server_close(&protocol_server,
                             scene_ready ? &compositor : NULL);
    if (scene_ready)
        lh_compositor_destroy(&compositor);
    if (!vt_active && display.modeset_active) {
        puts("CRTC_RESTORE=DEFERRED_VT_INACTIVE");
        display.restore_deferred = 1;
        display.modeset_active = 0;
    }
    if (display_cleanup(&display) != 0)
        result = 1;
    if (kd_changed && ioctl(tty_fd, KDSETMODE, old_kd_mode) != 0) {
        perror("restore KD mode");
        result = 1;
    }
    if (vt_ready && ioctl(tty_fd, VT_SETMODE, &old_vt_mode) != 0) {
        perror("restore VT mode");
        result = 1;
    }
    if (usr2_installed)
        (void)sigaction(SIGUSR2, &old_usr2, NULL);
    if (usr1_installed)
        (void)sigaction(SIGUSR1, &old_usr1, NULL);
    if (pipe_installed)
        (void)sigaction(SIGPIPE, &old_pipe, NULL);
    if (tstp_installed)
        (void)sigaction(SIGTSTP, &old_tstp, NULL);
    if (quit_installed)
        (void)sigaction(SIGQUIT, &old_quit, NULL);
    if (hup_installed)
        (void)sigaction(SIGHUP, &old_hup, NULL);
    if (term_installed)
        (void)sigaction(SIGTERM, &old_term, NULL);
    if (int_installed)
        (void)sigaction(SIGINT, &old_int, NULL);
    if (tty_fd >= 0 && close(tty_fd) != 0) {
        perror("close controlling VT");
        result = 1;
    }
    if (resources)
        drmModeFreeResources(resources);
    return result;
}
