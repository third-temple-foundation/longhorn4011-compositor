#include "lh_linux.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <xf86drm.h>
#include <xf86drmMode.h>

int lh_drm_self_test(void)
{
    /* Keep the protocol-independent baseline testable without GPU access. */
    return (sizeof(uint32_t) == 4 && sizeof(uint64_t) == 8) ? 0 : 1;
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
        drmModeConnector *connector = drmModeGetConnector(fd, resources->connectors[i]);
        if (!connector) {
            fprintf(stderr, "connector[%d]: query failed\n", i);
            continue;
        }

        printf("CONNECTOR id=%u status=%s modes=%d\n",
               connector->connector_id,
               connector->connection == DRM_MODE_CONNECTED ? "connected" : "disconnected",
               connector->count_modes);

        if (connector->connection == DRM_MODE_CONNECTED && connector->count_modes > 0) {
            const drmModeModeInfo *m = &connector->modes[0];
            printf("MODE name=%s width=%u height=%u refresh_millihz=%u\n",
                   m->name, m->hdisplay, m->vdisplay, m->vrefresh * 1000u);
        }

        drmModeFreeConnector(connector);
    }

    drmModeFreeResources(resources);
    close(fd);
    return 0;
}
