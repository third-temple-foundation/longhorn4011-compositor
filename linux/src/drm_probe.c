#include "lh_linux.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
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
    int modeset_active;
} DrmDisplay;

static volatile sig_atomic_t g_stop_requested;

static void on_signal(int signo)
{
    (void)signo;
    g_stop_requested = 1;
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

static int select_crtc_for_connector(int fd,
                                     const drmModeRes *resources,
                                     const drmModeConnector *connector,
                                     uint32_t *out_crtc_id)
{
    drmModeEncoder *encoder;
    int i;
    int fallback = -1;

    if (connector->encoder_id != 0) {
        encoder = drmModeGetEncoder(fd, connector->encoder_id);
        if (encoder) {
            int active_index = crtc_index(resources, encoder->crtc_id);
            drmModeFreeEncoder(encoder);
            if (active_index >= 0) {
                *out_crtc_id = resources->crtcs[active_index];
                return 0;
            }
        }
    }

    for (i = 0; i < connector->count_encoders; ++i) {
        int crtc;
        encoder = drmModeGetEncoder(fd, connector->encoders[i]);
        if (!encoder)
            continue;

        for (crtc = 0; crtc < resources->count_crtcs && crtc < 32; ++crtc) {
            if ((encoder->possible_crtcs & (1u << crtc)) == 0)
                continue;

            if (!crtc_is_in_use(fd, resources, resources->crtcs[crtc])) {
                *out_crtc_id = resources->crtcs[crtc];
                drmModeFreeEncoder(encoder);
                return 0;
            }
            if (fallback < 0)
                fallback = crtc;
        }
        drmModeFreeEncoder(encoder);
    }

    if (fallback >= 0) {
        *out_crtc_id = resources->crtcs[fallback];
        return 0;
    }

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

static void display_cleanup(DrmDisplay *display)
{
    int restored = 1;

    if (display->fd < 0)
        return;

    if (display->modeset_active && display->old_crtc) {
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
        } else {
            puts("CRTC_RESTORE=PASS");
        }
    }

    /*
     * RMFB on an active scanout can disable the plane/CRTC. If restore failed,
     * leave the objects to fd teardown instead of explicitly removing scanout.
     */
    if (restored && display->fb_id != 0) {
        if (drmModeRmFB(display->fd, display->fb_id) != 0)
            perror("drmModeRmFB");
        display->fb_id = 0;
    }

    if (display->map != MAP_FAILED && display->map != NULL) {
        if (munmap(display->map, (size_t)display->size) != 0)
            perror("munmap");
        display->map = MAP_FAILED;
    }

    if (restored && display->handle != 0) {
        int rc = drmModeDestroyDumbBuffer(display->fd, display->handle);
        if (rc != 0)
            print_drm_error("destroy dumb buffer", rc);
        display->handle = 0;
    }

    if (display->old_crtc)
        drmModeFreeCrtc(display->old_crtc);
    free(display->old_connectors);
    close(display->fd);
    display->fd = -1;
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
    display_cleanup(&display);
    if (term_installed)
        (void)sigaction(SIGTERM, &old_term, NULL);
    if (int_installed)
        (void)sigaction(SIGINT, &old_int, NULL);
    if (resources)
        drmModeFreeResources(resources);
    return result;
}
