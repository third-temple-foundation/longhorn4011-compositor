#ifndef LH_COMPOSITOR_H
#define LH_COMPOSITOR_H

#include "lh_surface.h"

#include <stddef.h>
#include <stdint.h>

#define LH_COMPOSITOR_MAX_WINDOWS 64
#define LH_COMPOSITOR_MAX_DAMAGE 64
#define LH_COMPOSITOR_TITLEBAR_HEIGHT 24
#define LH_COMPOSITOR_TITLE_SIZE 64
#define LH_COMPOSITOR_MAX_BACKDROP_BLUR 12
#define LH_PIXEL_FORMAT_XRGB32 UINT32_C(1)
#define LH_PIXEL_FORMAT_ARGB32 UINT32_C(2)

typedef struct LhCompositorWindow {
    uint32_t id;
    int32_t x;
    int32_t y;
    unsigned int visible;
    unsigned int decorated;
    uint8_t opacity;
    uint8_t backdrop_blur_radius;
    uint32_t pixel_format;
    int32_t restore_x;
    int32_t restore_y;
    uint32_t restore_width;
    uint32_t restore_height;
    unsigned int maximized;
    char title[LH_COMPOSITOR_TITLE_SIZE];
    LhSurface surface;
} LhCompositorWindow;

typedef struct LhCompositor {
    LhSurface output;
    uint32_t *blur_scratch;
    size_t blur_scratch_pixels;
    uint32_t *blur_line;
    size_t blur_line_pixels;
    uint32_t background;
    uint32_t background_bottom;
    unsigned int background_gradient;
    LhCompositorWindow windows[LH_COMPOSITOR_MAX_WINDOWS];
    size_t window_count;
    uint32_t focused_id;
    uint32_t next_id;
    LhRect damage[LH_COMPOSITOR_MAX_DAMAGE];
    size_t damage_count;
    unsigned int full_damage;
    int32_t cursor_x;
    int32_t cursor_y;
    unsigned int cursor_visible;
} LhCompositor;

int lh_compositor_init(LhCompositor *compositor, uint32_t width,
                       uint32_t height, uint32_t background);
int lh_compositor_set_background_gradient(LhCompositor *compositor,
                                          uint32_t top, uint32_t bottom);
void lh_compositor_destroy(LhCompositor *compositor);
int lh_compositor_window_create(LhCompositor *compositor, int32_t x,
                                int32_t y, uint32_t width, uint32_t height,
                                uint32_t *id_out);
int lh_compositor_window_destroy(LhCompositor *compositor, uint32_t id);
int lh_compositor_window_move(LhCompositor *compositor, uint32_t id,
                              int32_t x, int32_t y);
int lh_compositor_window_resize(LhCompositor *compositor, uint32_t id,
                                int32_t x, int32_t y,
                                uint32_t width, uint32_t height);
int lh_compositor_window_maximize(LhCompositor *compositor, uint32_t id,
                                  int32_t x, int32_t y,
                                  uint32_t width, uint32_t height);
int lh_compositor_window_restore(LhCompositor *compositor, uint32_t id);
int lh_compositor_window_is_maximized(const LhCompositor *compositor,
                                      uint32_t id);
int lh_compositor_window_get_restore_geometry(
    const LhCompositor *compositor, uint32_t id, int32_t *x, int32_t *y,
    uint32_t *width, uint32_t *height);
int lh_compositor_window_set_visible(LhCompositor *compositor, uint32_t id,
                                     int visible);
int lh_compositor_window_raise(LhCompositor *compositor, uint32_t id);
int lh_compositor_focus(LhCompositor *compositor, uint32_t id);
int lh_compositor_focus_next(LhCompositor *compositor);
int lh_compositor_window_set_title(LhCompositor *compositor, uint32_t id,
                                   const char *title);
int lh_compositor_window_set_opacity(LhCompositor *compositor, uint32_t id,
                                     unsigned int opacity);
int lh_compositor_window_set_backdrop_blur(LhCompositor *compositor,
                                           uint32_t id,
                                           unsigned int radius);
int lh_compositor_window_set_pixel_format(LhCompositor *compositor,
                                          uint32_t id, uint32_t format);
uint32_t lh_compositor_hit_test(const LhCompositor *compositor, int32_t x,
                                int32_t y);
int lh_compositor_window_get_geometry(const LhCompositor *compositor,
                                      uint32_t id, int32_t *x, int32_t *y,
                                      uint32_t *width, uint32_t *height);
LhSurface *lh_compositor_window_surface(LhCompositor *compositor,
                                        uint32_t id);
int lh_compositor_window_damage(LhCompositor *compositor, uint32_t id,
                                LhRect local_damage);
int lh_compositor_damage(LhCompositor *compositor, LhRect screen_damage);
int lh_compositor_cursor_move(LhCompositor *compositor, int32_t x, int32_t y);
int lh_compositor_cursor_set_visible(LhCompositor *compositor, int visible);
int lh_compositor_compose(LhCompositor *compositor);
int lh_compositor_compose_damage(LhCompositor *compositor,
                                 LhRect *damage, size_t capacity,
                                 int *full_damage);
int lh_compositor_self_test(void);

#endif
