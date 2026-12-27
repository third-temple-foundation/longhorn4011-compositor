#ifndef LH_SURFACE_H
#define LH_SURFACE_H

#include <stdint.h>

typedef struct LhRect {
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
} LhRect;

typedef struct LhSurface {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t *pixels;
} LhSurface;

int lh_surface_init(LhSurface *surface, uint32_t width, uint32_t height);
void lh_surface_destroy(LhSurface *surface);
int lh_surface_fill(LhSurface *surface, LhRect rect, uint32_t xrgb);
int lh_surface_blit(LhSurface *dst, const LhSurface *src,
                    int32_t x, int32_t y);
int lh_surface_self_test(void);

#endif
