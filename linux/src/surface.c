#include "lh_surface.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

int lh_surface_init(LhSurface *surface, uint32_t width, uint32_t height)
{
    size_t count;

    if (!surface || width == 0 || height == 0 ||
        (size_t)width > SIZE_MAX / (size_t)height ||
        (size_t)width * (size_t)height > SIZE_MAX / sizeof(uint32_t))
        return -1;

    count = (size_t)width * (size_t)height;
    surface->pixels = calloc(count, sizeof(uint32_t));
    if (!surface->pixels)
        return -1;
    surface->width = width;
    surface->height = height;
    surface->stride = width;
    return 0;
}

void lh_surface_destroy(LhSurface *surface)
{
    if (!surface)
        return;
    free(surface->pixels);
    memset(surface, 0, sizeof(*surface));
}

int lh_surface_fill(LhSurface *surface, LhRect rect, uint32_t xrgb)
{
    uint64_t right;
    uint64_t bottom;
    uint32_t x0, y0, x1, y1, y;

    if (!surface || !surface->pixels || surface->stride < surface->width)
        return -1;
    right = (uint64_t)((int64_t)rect.x + (int64_t)rect.width < 0 ? 0 : (int64_t)rect.x + (int64_t)rect.width);
    bottom = (uint64_t)((int64_t)rect.y + (int64_t)rect.height < 0 ? 0 : (int64_t)rect.y + (int64_t)rect.height);
    x0 = rect.x < 0 ? 0u : (uint32_t)rect.x;
    y0 = rect.y < 0 ? 0u : (uint32_t)rect.y;
    if (x0 > surface->width) x0 = surface->width;
    if (y0 > surface->height) y0 = surface->height;
    x1 = right > surface->width ? surface->width : (uint32_t)right;
    y1 = bottom > surface->height ? surface->height : (uint32_t)bottom;

    for (y = y0; y < y1; ++y) {
        uint32_t *row = surface->pixels + (size_t)y * surface->stride;
        uint32_t x;
        for (x = x0; x < x1; ++x)
            row[x] = xrgb;
    }
    return 0;
}

int lh_surface_blit(LhSurface *dst, const LhSurface *src,
                    int32_t x, int32_t y)
{
    int64_t left = x;
    int64_t top = y;
    int64_t right;
    int64_t bottom;
    int64_t rows;
    int64_t row;
    size_t copy_bytes;
    int reverse_rows;

    if (!dst || !src || !dst->pixels || !src->pixels ||
        dst->stride < dst->width || src->stride < src->width)
        return -1;

    right = left + src->width;
    bottom = top + src->height;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > dst->width) right = dst->width;
    if (bottom > dst->height) bottom = dst->height;
    if (left >= right || top >= bottom)
        return 0;

    rows = bottom - top;
    copy_bytes = (size_t)(right - left) * sizeof(uint32_t);
    reverse_rows = dst->pixels == src->pixels && y > 0;

    for (row = 0; row < rows; ++row) {
        int64_t offset = reverse_rows ? rows - row - 1 : row;
        int64_t dest_y = top + offset;
        int64_t source_y = dest_y - y;
        int64_t source_x = left - x;
        uint32_t *dest_row = dst->pixels +
            (size_t)dest_y * dst->stride + (size_t)left;
        const uint32_t *source_row = src->pixels +
            (size_t)source_y * src->stride + (size_t)source_x;

        memmove(dest_row, source_row, copy_bytes);
    }
    return 0;
}

int lh_surface_self_test(void)
{
    LhSurface dst = {0}, src = {0}, overlap = {0};
    LhRect rect = {-1, 1, 3, 2};
    int result = 1;

    if (lh_surface_init(&dst, 4, 3) != 0 ||
        lh_surface_init(&src, 2, 2) != 0 ||
        lh_surface_init(&overlap, 5, 3) != 0)
        goto done;

    if (lh_surface_fill(&dst, rect, UINT32_C(0x00112233)) != 0 ||
        dst.pixels[4] != UINT32_C(0x00112233) ||
        dst.pixels[5] != UINT32_C(0x00112233) ||
        dst.pixels[0] != 0)
        goto done;

    src.pixels[0] = UINT32_C(0x00ABCDEF);
    src.pixels[1] = UINT32_C(0x00010203);
    src.pixels[2] = UINT32_C(0x00040506);
    src.pixels[3] = UINT32_C(0x00070809);
    if (lh_surface_blit(&dst, &src, 3, 2) != 0 ||
        dst.pixels[11] != UINT32_C(0x00ABCDEF))
        goto done;

    for (size_t y_index = 0; y_index < overlap.height; ++y_index) {
        for (size_t x_index = 0; x_index < overlap.width; ++x_index) {
            overlap.pixels[y_index * overlap.stride + x_index] =
                (uint32_t)(y_index * 10 + x_index + 1);
        }
    }
    if (lh_surface_blit(&overlap, &overlap, 1, 0) != 0 ||
        overlap.pixels[0] != 1 || overlap.pixels[1] != 1 ||
        overlap.pixels[2] != 2 || overlap.pixels[3] != 3 ||
        overlap.pixels[4] != 4)
        goto done;

    for (size_t y_index = 0; y_index < overlap.height; ++y_index) {
        for (size_t x_index = 0; x_index < overlap.width; ++x_index) {
            overlap.pixels[y_index * overlap.stride + x_index] =
                (uint32_t)(y_index * 10 + x_index + 1);
        }
    }
    if (lh_surface_blit(&overlap, &overlap, 0, 1) != 0)
        goto done;
    for (size_t x_index = 0; x_index < overlap.width; ++x_index) {
        if (overlap.pixels[overlap.stride + x_index] != x_index + 1 ||
            overlap.pixels[2 * overlap.stride + x_index] != x_index + 11)
            goto done;
    }

    for (size_t y_index = 0; y_index < overlap.height; ++y_index) {
        for (size_t x_index = 0; x_index < overlap.width; ++x_index) {
            overlap.pixels[y_index * overlap.stride + x_index] =
                (uint32_t)(y_index * 10 + x_index + 1);
        }
    }
    if (lh_surface_blit(&overlap, &overlap, 0, -1) != 0)
        goto done;
    for (size_t x_index = 0; x_index < overlap.width; ++x_index) {
        if (overlap.pixels[x_index] != x_index + 11 ||
            overlap.pixels[overlap.stride + x_index] != x_index + 21 ||
            overlap.pixels[2 * overlap.stride + x_index] != x_index + 21)
            goto done;
    }

    for (size_t y_index = 0; y_index < overlap.height; ++y_index) {
        for (size_t x_index = 0; x_index < overlap.width; ++x_index) {
            overlap.pixels[y_index * overlap.stride + x_index] =
                (uint32_t)(y_index * 10 + x_index + 1);
        }
    }
    if (lh_surface_blit(&overlap, &overlap, -1, 0) != 0)
        goto done;
    for (size_t y_index = 0; y_index < overlap.height; ++y_index) {
        for (size_t x_index = 0; x_index < overlap.width; ++x_index) {
            uint32_t expected = (uint32_t)(y_index * 10 + x_index +
                (x_index + 1 < overlap.width ? 2 : 1));
            if (overlap.pixels[y_index * overlap.stride + x_index] !=
                expected)
                goto done;
        }
    }

    result = 0;
done:
    lh_surface_destroy(&overlap);
    lh_surface_destroy(&src);
    lh_surface_destroy(&dst);
    return result;
}
