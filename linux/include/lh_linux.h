#ifndef LH_LINUX_H
#define LH_LINUX_H

#include <stdint.h>

int lh_drm_self_test(void);
int lh_drm_scanout_copy_self_test(void);
int lh_drm_double_buffer_self_test(void);
int lh_drm_crtc_selection_self_test(void);
int lh_drm_desktop_input_self_test(void);
int lh_drm_probe(const char *path);
int lh_drm_modeset_test(const char *path, unsigned int seconds);
int lh_drm_compositor_run(const char *path);
int lh_input_self_test(void);
int lh_surface_self_test(void);

#endif
