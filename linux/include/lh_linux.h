#ifndef LH_LINUX_H
#define LH_LINUX_H

#include <stdint.h>

int lh_drm_self_test(void);
int lh_drm_probe(const char *path);
int lh_drm_modeset_test(const char *path, unsigned int seconds);

#endif
