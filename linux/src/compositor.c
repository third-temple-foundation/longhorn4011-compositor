#include "lh_compositor.h"

#include <ctype.h>
#include <errno.h>

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static LhCompositorWindow *find_window(LhCompositor *c, uint32_t id,
                                       size_t *index)
{
    size_t i;

    if (!c || !id)
        return NULL;
    for (i = 0; i < c->window_count; ++i) {
        if (c->windows[i].id == id) {
            if (index)
                *index = i;
            return &c->windows[i];
        }
    }
    return NULL;
}

static uint32_t background_pixel(const LhCompositor *c, uint32_t y)
{
    uint64_t denominator;
    uint64_t numerator;
    uint64_t inverse;
    uint32_t top = c->background;
    uint32_t bottom = c->background_bottom;
    uint32_t red, green, blue;

    if (!c->background_gradient || c->output.height <= 1)
        return top;
    denominator = c->output.height - 1;
    numerator = y > denominator ? denominator : y;
    inverse = denominator - numerator;
    red = (uint32_t)((((uint64_t)((top >> 16) & 0xffu) * inverse) +
                      ((uint64_t)((bottom >> 16) & 0xffu) * numerator) +
                      denominator / 2) / denominator);
    green = (uint32_t)((((uint64_t)((top >> 8) & 0xffu) * inverse) +
                        ((uint64_t)((bottom >> 8) & 0xffu) * numerator) +
                        denominator / 2) / denominator);
    blue = (uint32_t)((((uint64_t)(top & 0xffu) * inverse) +
                       ((uint64_t)(bottom & 0xffu) * numerator) +
                       denominator / 2) / denominator);
    return (red << 16) | (green << 8) | blue;
}

static int rect_intersects(const LhRect *a, const LhRect *b)
{
    int64_t ar = (int64_t)a->x + a->width;
    int64_t ab = (int64_t)a->y + a->height;
    int64_t br = (int64_t)b->x + b->width;
    int64_t bb = (int64_t)b->y + b->height;

    return (int64_t)a->x < br && (int64_t)b->x < ar &&
           (int64_t)a->y < bb && (int64_t)b->y < ab;
}

static void damage_bounds(LhCompositor *c, int64_t x, int64_t y,
                          uint64_t width, uint64_t height)
{
    int64_t right, bottom;
    LhRect r;
    size_t i;

    if (!c || c->full_damage || !width || !height)
        return;

    /*
     * Backdrop blur depends on pixels outside the changed rectangle. Until a
     * retained underlay cache exists, rebuild the complete scene whenever a
     * visible translucent blur window is present. This keeps the pixels used
     * as blur input authoritative instead of sampling stale scanout contents.
     */
    for (i = 0; i < c->window_count; ++i) {
        const LhCompositorWindow *window = &c->windows[i];
        if (window->visible && window->backdrop_blur_radius &&
            window->opacity > 0 && window->opacity < UINT8_MAX &&
            window->pixel_format == LH_PIXEL_FORMAT_XRGB32) {
            c->damage_count = 0;
            c->full_damage = 1;
            return;
        }
    }

    right = x + (int64_t)width;
    bottom = y + (int64_t)height;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (right > c->output.width) right = c->output.width;
    if (bottom > c->output.height) bottom = c->output.height;
    if (x >= right || y >= bottom)
        return;

    r.x = (int32_t)x;
    r.y = (int32_t)y;
    r.width = (uint32_t)(right - x);
    r.height = (uint32_t)(bottom - y);

    i = 0;
    while (i < c->damage_count) {
        LhRect *old = &c->damage[i];
        if (rect_intersects(old, &r)) {
            int64_t left = old->x < r.x ? old->x : r.x;
            int64_t top = old->y < r.y ? old->y : r.y;
            int64_t old_right = (int64_t)old->x + old->width;
            int64_t new_right = (int64_t)r.x + r.width;
            int64_t old_bottom = (int64_t)old->y + old->height;
            int64_t new_bottom = (int64_t)r.y + r.height;
            int64_t merged_right = old_right > new_right ? old_right : new_right;
            int64_t merged_bottom = old_bottom > new_bottom ? old_bottom : new_bottom;

            r.x = (int32_t)left;
            r.y = (int32_t)top;
            r.width = (uint32_t)(merged_right - left);
            r.height = (uint32_t)(merged_bottom - top);
            if (i + 1 < c->damage_count)
                memmove(&c->damage[i], &c->damage[i + 1],
                        (c->damage_count - i - 1) * sizeof(c->damage[0]));
            --c->damage_count;
            i = 0;
            continue;
        }
        ++i;
    }

    if (c->damage_count == LH_COMPOSITOR_MAX_DAMAGE) {
        c->damage_count = 0;
        c->full_damage = 1;
        return;
    }
    c->damage[c->damage_count++] = r;
}

static void damage_window_bounds(LhCompositor *c,
                                 const LhCompositorWindow *w)
{
    uint64_t height;

    if (!c || !w)
        return;
    height = w->surface.height;
    if (w->decorated) {
        damage_bounds(c, w->x,
                      (int64_t)w->y - LH_COMPOSITOR_TITLEBAR_HEIGHT,
                      w->surface.width,
                      height + LH_COMPOSITOR_TITLEBAR_HEIGHT);
    } else {
        damage_bounds(c, w->x, w->y, w->surface.width, height);
    }
}

static const uint8_t window_font[36][7] = {
    {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30},
    {14,17,16,16,16,17,14}, {30,17,17,17,17,17,30},
    {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
    {14,17,16,23,17,17,15}, {17,17,17,31,17,17,17},
    {14,4,4,4,4,4,14}, {7,2,2,2,18,18,12},
    {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17}, {17,25,21,19,17,17,17},
    {14,17,17,17,17,17,14}, {30,17,17,30,16,16,16},
    {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4},
    {17,17,17,17,17,17,14}, {17,17,17,17,17,10,4},
    {17,17,17,21,21,21,10}, {17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31},
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14},
    {14,17,1,2,4,8,31}, {30,1,1,14,1,1,30},
    {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8},
    {14,17,17,14,17,17,14}, {14,17,17,15,1,1,14}
};

static int window_glyph_index(char ch)
{
    ch = (char)toupper((unsigned char)ch);
    if (ch >= 'A' && ch <= 'Z')
        return ch - 'A';
    if (ch >= '0' && ch <= '9')
        return 26 + ch - '0';
    return -1;
}

static void draw_titlebar_pixel(LhCompositor *c, const LhRect *damage,
                                int64_t x, int64_t y, uint32_t color)
{
    if (x >= damage->x && x < (int64_t)damage->x + damage->width &&
        y >= damage->y && y < (int64_t)damage->y + damage->height &&
        x >= 0 && y >= 0 && x < c->output.width && y < c->output.height)
        c->output.pixels[(size_t)y * c->output.stride + (size_t)x] = color;
}

static void draw_titlebar(LhCompositor *c, const LhCompositorWindow *w,
                          const LhRect *damage)
{
    int64_t frame_top, frame_bottom, frame_right;
    int64_t left, top, right, bottom, y;
    unsigned int active;

    if (!w->decorated || !w->visible)
        return;
    frame_top = (int64_t)w->y - LH_COMPOSITOR_TITLEBAR_HEIGHT;
    frame_bottom = w->y;
    frame_right = (int64_t)w->x + w->surface.width;
    left = w->x > damage->x ? w->x : damage->x;
    top = frame_top > damage->y ? frame_top : damage->y;
    right = frame_right < (int64_t)damage->x + damage->width
        ? frame_right : (int64_t)damage->x + damage->width;
    bottom = frame_bottom < (int64_t)damage->y + damage->height
        ? frame_bottom : (int64_t)damage->y + damage->height;
    if (left >= right || top >= bottom)
        return;

    active = c->focused_id == w->id;
    for (y = top; y < bottom; ++y) {
        uint32_t step = (uint32_t)(y - frame_top);
        uint32_t red = active ? 57u - step * 15u / 24u
                              : 91u - step * 24u / 24u;
        uint32_t green = active ? 112u - step * 31u / 24u
                                : 109u - step * 28u / 24u;
        uint32_t blue = active ? 148u - step * 38u / 24u
                               : 119u - step * 29u / 24u;
        uint32_t color = (red << 16) | (green << 8) | blue;
        int64_t x;
        for (x = left; x < right; ++x)
            draw_titlebar_pixel(c, damage, x, y, color);
    }

    for (int64_t x = w->x; x < frame_right; ++x) {
        draw_titlebar_pixel(c, damage, x, frame_top,
                            UINT32_C(0x00c5e8f7));
        draw_titlebar_pixel(c, damage, x, frame_bottom - 1,
                            UINT32_C(0x00132635));
    }

    {
        int64_t text_x = (int64_t)w->x + 8;
        int64_t text_y = frame_top + 8;
        int64_t text_limit = frame_right - 48;
        for (size_t i = 0; w->title[i] && text_x + 5 <= text_limit; ++i) {
            int index = window_glyph_index(w->title[i]);
            if (index >= 0) {
                for (unsigned int row = 0; row < 7; ++row) {
                    for (unsigned int column = 0; column < 5; ++column) {
                        if (window_font[index][row] &
                            (uint8_t)(1u << (4u - column))) {
                            draw_titlebar_pixel(c, damage,
                                text_x + column, text_y + row,
                                UINT32_C(0x00ffffff));
                        }
                    }
                }
            }
            text_x += 6;
        }
    }

    {
        int64_t bx = frame_right - 40;
        int64_t by = frame_top + 5;
        uint32_t frame_color = w->maximized
            ? UINT32_C(0x00d5eeff) : UINT32_C(0x00b8d8ec);
        uint32_t fill_color = w->maximized
            ? UINT32_C(0x002d6788) : UINT32_C(0x00213e55);

        for (int64_t py = 0; py < 14; ++py) {
            for (int64_t px = 0; px < 14; ++px) {
                uint32_t color =
                    (px == 0 || py == 0 || px == 13 || py == 13)
                        ? frame_color : fill_color;
                draw_titlebar_pixel(c, damage, bx + px, by + py, color);
            }
        }
        if (w->maximized) {
            for (int64_t i = 0; i < 6; ++i) {
                draw_titlebar_pixel(c, damage, bx + 4 + i, by + 4,
                                    UINT32_C(0x00ffffff));
                draw_titlebar_pixel(c, damage, bx + 4, by + 4 + i,
                                    UINT32_C(0x00ffffff));
                draw_titlebar_pixel(c, damage, bx + 9, by + 8 + i,
                                    UINT32_C(0x00ffffff));
                draw_titlebar_pixel(c, damage, bx + 4 + i, by + 13,
                                    UINT32_C(0x00ffffff));
            }
        } else {
            for (int64_t i = 0; i < 6; ++i) {
                draw_titlebar_pixel(c, damage, bx + 4 + i, by + 4,
                                    UINT32_C(0x00ffffff));
                draw_titlebar_pixel(c, damage, bx + 4, by + 4 + i,
                                    UINT32_C(0x00ffffff));
                draw_titlebar_pixel(c, damage, bx + 9, by + 4 + i,
                                    UINT32_C(0x00ffffff));
                draw_titlebar_pixel(c, damage, bx + 4 + i, by + 9,
                                    UINT32_C(0x00ffffff));
            }
        }
    }

    {
        int64_t bx = frame_right - 20;
        int64_t by = frame_top + 5;
        for (int64_t py = 0; py < 14; ++py) {
            for (int64_t px = 0; px < 14; ++px) {
                uint32_t color = (px == 0 || py == 0 || px == 13 || py == 13)
                    ? UINT32_C(0x00f0b2a9) : UINT32_C(0x007d3028);
                draw_titlebar_pixel(c, damage, bx + px, by + py, color);
            }
        }
        for (int64_t i = 0; i < 6; ++i) {
            draw_titlebar_pixel(c, damage, bx + 4 + i, by + 4 + i,
                                UINT32_C(0x00ffffff));
            draw_titlebar_pixel(c, damage, bx + 9 - i, by + 4 + i,
                                UINT32_C(0x00ffffff));
        }
    }
}

static void draw_cursor_region(LhCompositor *c, const LhRect *damage)
{
    static const char *shape[16] = {
        "B.........", "BB........", "BWB.......", "BWWB......",
        "BWWWB.....", "BWWWWB....", "BWWWWWB...", "BWWWWWWB..",
        "BWWWWWWWB.", "BWWWWBBBBB", "BWBWB.....", "BB.BB.....",
        "B...BB....", ".....BB...", ".....BB...", "......BB.."
    };
    int y;

    if (!c->cursor_visible)
        return;
    for (y = 0; y < 16; ++y) {
        int x;
        int64_t sy = (int64_t)c->cursor_y + y;
        if (sy < damage->y ||
            sy >= (int64_t)damage->y + damage->height ||
            sy < 0 || sy >= c->output.height)
            continue;
        for (x = 0; x < 10; ++x) {
            int64_t sx = (int64_t)c->cursor_x + x;
            uint32_t color;
            if (sx < damage->x ||
                sx >= (int64_t)damage->x + damage->width ||
                sx < 0 || sx >= c->output.width)
                continue;
            if (shape[y][x] == 'B')
                color = UINT32_C(0x00000000);
            else if (shape[y][x] == 'W')
                color = UINT32_C(0x00ffffff);
            else
                continue;
            c->output.pixels[(size_t)sy * c->output.stride +
                             (size_t)sx] = color;
        }
    }
}

static void blur_backdrop_region(LhCompositor *c,
                                    const LhCompositorWindow *w,
                                    const LhRect *damage)
{
    int64_t left = w->x > damage->x ? w->x : damage->x;
    int64_t top = w->y > damage->y ? w->y : damage->y;
    int64_t right = (int64_t)w->x + w->surface.width;
    int64_t bottom = (int64_t)w->y + w->surface.height;
    int64_t damage_right = (int64_t)damage->x + damage->width;
    int64_t damage_bottom = (int64_t)damage->y + damage->height;
    int64_t copy_left, copy_top, copy_right, copy_bottom;
    unsigned int radius = w->backdrop_blur_radius;
    size_t required_pixels;
    size_t line_count;
    int64_t y;

    if (!radius || !w->opacity ||
        w->opacity == UINT8_MAX ||
        w->pixel_format != LH_PIXEL_FORMAT_XRGB32 ||
        !c->blur_scratch || !c->blur_line)
        return;
    if (right > damage_right) right = damage_right;
    if (bottom > damage_bottom) bottom = damage_bottom;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > c->output.width) right = c->output.width;
    if (bottom > c->output.height) bottom = c->output.height;
    if (left >= right || top >= bottom)
        return;

    copy_left = left - (int64_t)radius;
    copy_top = top - (int64_t)radius;
    copy_right = right + (int64_t)radius;
    copy_bottom = bottom + (int64_t)radius;
    if (copy_left < 0) copy_left = 0;
    if (copy_top < 0) copy_top = 0;
    if (copy_right > c->output.width) copy_right = c->output.width;
    if (copy_bottom > c->output.height) copy_bottom = c->output.height;

    /*
     * Validate every scratch extent before touching output. A failed
     * invariant must leave the scene unchanged, not half blurred.
     */
    if (!c->output.height ||
        (size_t)c->output.stride > SIZE_MAX / c->output.height)
        return;
    required_pixels = (size_t)c->output.stride * c->output.height;
    line_count = (size_t)(copy_bottom - copy_top);
    if (required_pixels > c->blur_scratch_pixels ||
        line_count > c->blur_line_pixels || !line_count)
        return;

    /*
     * Snapshot only the source rectangle. The horizontal pass writes its
     * intermediate rows to output; the vertical pass consumes those rows.
     * Halo rows are restored afterward so later windows see the original
     * underlay outside this panel's surface.
     */
    for (y = copy_top; y < copy_bottom; ++y) {
        size_t offset = (size_t)y * c->output.stride + (size_t)copy_left;
        size_t count = (size_t)(copy_right - copy_left);
        memcpy(c->blur_scratch + offset, c->output.pixels + offset,
               count * sizeof(uint32_t));
    }

    for (y = copy_top; y < copy_bottom; ++y) {
        int64_t x;
        int64_t x0 = left - (int64_t)radius;
        int64_t x1 = left + (int64_t)radius;
        const uint32_t *source = c->blur_scratch +
            (size_t)y * c->output.stride;
        uint32_t *target = c->output.pixels +
            (size_t)y * c->output.stride;
        uint64_t red = 0, green = 0, blue = 0;
        int64_t sx;

        if (x0 < 0) x0 = 0;
        if (x1 >= c->output.width)
            x1 = (int64_t)c->output.width - 1;
        if (x0 > x1)
            return;
        for (sx = x0; sx <= x1; ++sx) {
            uint32_t pixel = source[sx];
            red += (pixel >> 16) & 0xffu;
            green += (pixel >> 8) & 0xffu;
            blue += pixel & 0xffu;
        }

        for (x = left; x < right; ++x) {
            uint32_t samples = (uint32_t)(x1 - x0 + 1);

            target[x] = ((uint32_t)(red / samples) << 16) |
                       ((uint32_t)(green / samples) << 8) |
                       (uint32_t)(blue / samples);
            if (x + 1 < right) {
                int64_t next_x0 = x + 1 - (int64_t)radius;
                int64_t next_x1 = x + 1 + (int64_t)radius;

                if (next_x0 < 0) next_x0 = 0;
                if (next_x1 >= c->output.width)
                    next_x1 = (int64_t)c->output.width - 1;
                while (x0 < next_x0) {
                    uint32_t pixel = source[x0++];
                    red -= (pixel >> 16) & 0xffu;
                    green -= (pixel >> 8) & 0xffu;
                    blue -= pixel & 0xffu;
                }
                while (x1 < next_x1) {
                    uint32_t pixel = source[++x1];
                    red += (pixel >> 16) & 0xffu;
                    green += (pixel >> 8) & 0xffu;
                    blue += pixel & 0xffu;
                }
            }
        }
    }

    {
        int64_t x;

        /*
         * Snapshot one horizontal intermediate column before writing its
         * final pixels. In-place vertical filtering would feed already-
         * blurred rows into subsequent rows.
         */
        for (x = left; x < right; ++x) {
            int64_t y0 = top - (int64_t)radius;
            int64_t y1 = top + (int64_t)radius;
            uint64_t red = 0, green = 0, blue = 0;
            size_t row;

            for (row = 0; row < line_count; ++row) {
                size_t offset = ((size_t)copy_top + row) *
                                c->output.stride + (size_t)x;
                c->blur_line[row] = c->output.pixels[offset];
            }
            if (y0 < copy_top) y0 = copy_top;
            if (y1 >= copy_bottom) y1 = copy_bottom - 1;
            for (row = (size_t)(y0 - copy_top);
                 row <= (size_t)(y1 - copy_top); ++row) {
                uint32_t pixel = c->blur_line[row];
                red += (pixel >> 16) & 0xffu;
                green += (pixel >> 8) & 0xffu;
                blue += pixel & 0xffu;
            }

            for (y = top; y < bottom; ++y) {
                uint32_t samples = (uint32_t)(y1 - y0 + 1);

                c->output.pixels[(size_t)y * c->output.stride +
                                 (size_t)x] =
                    ((uint32_t)(red / samples) << 16) |
                    ((uint32_t)(green / samples) << 8) |
                    (uint32_t)(blue / samples);

                if (y + 1 < bottom) {
                    int64_t next_y0 = y + 1 - (int64_t)radius;
                    int64_t next_y1 = y + 1 + (int64_t)radius;

                    if (next_y0 < copy_top) next_y0 = copy_top;
                    if (next_y1 >= copy_bottom)
                        next_y1 = copy_bottom - 1;
                    while (y0 < next_y0) {
                        uint32_t pixel =
                            c->blur_line[(size_t)(y0 - copy_top)];
                        red -= (pixel >> 16) & 0xffu;
                        green -= (pixel >> 8) & 0xffu;
                        blue -= pixel & 0xffu;
                        ++y0;
                    }
                    while (y1 < next_y1) {
                        uint32_t pixel =
                            c->blur_line[(size_t)(++y1 - copy_top)];
                        red += (pixel >> 16) & 0xffu;
                        green += (pixel >> 8) & 0xffu;
                        blue += pixel & 0xffu;
                    }
                }
            }
        }
    }

    for (y = copy_top; y < top; ++y) {
        size_t offset = (size_t)y * c->output.stride + (size_t)left;
        memcpy(c->output.pixels + offset, c->blur_scratch + offset,
               (size_t)(right - left) * sizeof(uint32_t));
    }
    for (y = bottom; y < copy_bottom; ++y) {
        size_t offset = (size_t)y * c->output.stride + (size_t)left;
        memcpy(c->output.pixels + offset, c->blur_scratch + offset,
               (size_t)(right - left) * sizeof(uint32_t));
    }
}

static void draw_window_region(LhCompositor *c,
                               const LhCompositorWindow *w,
                               const LhRect *damage)
{
    int64_t left = w->x > damage->x ? w->x : damage->x;
    int64_t top = w->y > damage->y ? w->y : damage->y;
    int64_t wr = (int64_t)w->x + w->surface.width;
    int64_t wb = (int64_t)w->y + w->surface.height;
    int64_t dr = (int64_t)damage->x + damage->width;
    int64_t db = (int64_t)damage->y + damage->height;
    int64_t right = wr < dr ? wr : dr;
    int64_t bottom = wb < db ? wb : db;
    int64_t y;

    if (!w->visible)
        return;
    draw_titlebar(c, w, damage);
    if (left >= right || top >= bottom)
        return;

    blur_backdrop_region(c, w, damage);

    for (y = top; y < bottom; ++y) {
        uint32_t *dst = c->output.pixels +
            (size_t)y * c->output.stride + (size_t)left;
        const uint32_t *src = w->surface.pixels +
            (size_t)(y - w->y) * w->surface.stride +
            (size_t)(left - w->x);
        size_t count = (size_t)(right - left);

        if (w->pixel_format == LH_PIXEL_FORMAT_XRGB32 &&
            w->opacity == UINT8_MAX) {
            memcpy(dst, src, count * sizeof(uint32_t));
        } else if (w->opacity != 0) {
            size_t x;

            for (x = 0; x < count; ++x) {
                uint32_t source = src[x];
                uint32_t target;
                unsigned int source_alpha =
                    w->pixel_format == LH_PIXEL_FORMAT_ARGB32
                    ? source >> 24 : UINT8_MAX;
                unsigned int alpha =
                    (source_alpha * w->opacity + 127u) / 255u;
                unsigned int inverse;
                uint32_t red, green, blue;

                if (alpha == 0)
                    continue;
                if (alpha == UINT8_MAX) {
                    dst[x] = source & UINT32_C(0x00ffffff);
                    continue;
                }
                target = dst[x];
                inverse = UINT8_MAX - alpha;
                red = (((source >> 16) & 0xffu) * alpha +
                       ((target >> 16) & 0xffu) * inverse + 127u) / 255u;
                green = (((source >> 8) & 0xffu) * alpha +
                         ((target >> 8) & 0xffu) * inverse + 127u) / 255u;
                blue = ((source & 0xffu) * alpha +
                        (target & 0xffu) * inverse + 127u) / 255u;
                dst[x] = (red << 16) | (green << 8) | blue;
            }
        }
    }
}

int lh_compositor_init(LhCompositor *c, uint32_t width, uint32_t height,
                       uint32_t background)
{
    if (!c || !width || !height || width > INT32_MAX || height > INT32_MAX)
        return -1;

    memset(c, 0, sizeof(*c));
    if (lh_surface_init(&c->output, width, height) != 0)
        return -1;
    c->background = background & UINT32_C(0x00ffffff);
    c->background_bottom = c->background;
    c->next_id = 1;
    c->full_damage = 1;
    return 0;
}

int lh_compositor_set_background_gradient(LhCompositor *c,
                                          uint32_t top, uint32_t bottom)
{
    if (!c || !c->output.pixels) {
        errno = EINVAL;
        return -1;
    }
    c->background = top & UINT32_C(0x00ffffff);
    c->background_bottom = bottom & UINT32_C(0x00ffffff);
    c->background_gradient = 1;
    c->damage_count = 0;
    c->full_damage = 1;
    return 0;
}

void lh_compositor_destroy(LhCompositor *c)
{
    size_t i;

    if (!c)
        return;
    for (i = 0; i < c->window_count; ++i)
        lh_surface_destroy(&c->windows[i].surface);
    lh_surface_destroy(&c->output);
    free(c->blur_scratch);
    free(c->blur_line);
    memset(c, 0, sizeof(*c));
}

int lh_compositor_window_create(LhCompositor *c, int32_t x, int32_t y,
                                uint32_t width, uint32_t height,
                                uint32_t *id_out)
{
    LhCompositorWindow *w;
    uint32_t id;
    size_t attempts;

    if (!c || !c->output.pixels || c->window_count == LH_COMPOSITOR_MAX_WINDOWS)
        return -1;

    id = c->next_id;
    for (attempts = 0; attempts <= LH_COMPOSITOR_MAX_WINDOWS; ++attempts) {
        if (!id)
            id = 1;
        if (!find_window(c, id, NULL))
            break;
        ++id;
    }
    if (attempts > LH_COMPOSITOR_MAX_WINDOWS)
        return -1;

    w = &c->windows[c->window_count];
    memset(w, 0, sizeof(*w));
    if (lh_surface_init(&w->surface, width, height) != 0)
        return -1;

    w->id = id;
    w->x = x;
    w->y = y;
    w->visible = 1;
    w->opacity = UINT8_MAX;
    w->pixel_format = LH_PIXEL_FORMAT_XRGB32;
    ++c->window_count;
    c->next_id = id + 1;
    if (!c->next_id)
        c->next_id = 1;
    damage_bounds(c, x, y, width, height);
    if (id_out)
        *id_out = id;
    return 0;
}

int lh_compositor_window_destroy(LhCompositor *c, uint32_t id)
{
    size_t index;
    LhCompositorWindow *w = find_window(c, id, &index);

    if (!w)
        return -1;
    damage_window_bounds(c, w);
    lh_surface_destroy(&w->surface);
    if (c->focused_id == id)
        c->focused_id = 0;
    if (index + 1 < c->window_count)
        memmove(&c->windows[index], &c->windows[index + 1],
                (c->window_count - index - 1) * sizeof(c->windows[0]));
    --c->window_count;
    memset(&c->windows[c->window_count], 0, sizeof(c->windows[0]));
    if (!c->focused_id) {
        for (size_t i = c->window_count; i > 0; --i) {
            if (c->windows[i - 1].visible) {
                c->focused_id = c->windows[i - 1].id;
                damage_window_bounds(c, &c->windows[i - 1]);
                break;
            }
        }
    }
    return 0;
}

int lh_compositor_window_move(LhCompositor *c, uint32_t id,
                              int32_t x, int32_t y)
{
    LhCompositorWindow *w = find_window(c, id, NULL);

    if (!w)
        return -1;
    damage_window_bounds(c, w);
    w->x = x;
    w->y = y;
    damage_window_bounds(c, w);
    return 0;
}

static int resize_window_surface(LhCompositor *c, uint32_t id,
                                 int32_t x, int32_t y,
                                 uint32_t width, uint32_t height)
{
    LhCompositorWindow *window;
    LhSurface replacement = {0};
    LhSurface previous;
    uint32_t copy_width, copy_height, row;

    if (!c || !c->output.pixels || !width || !height ||
        width > c->output.width || height > c->output.height) {
        errno = EINVAL;
        return -1;
    }
    window = find_window(c, id, NULL);
    if (!window) {
        errno = ENOENT;
        return -1;
    }
    if (window->x == x && window->y == y &&
        window->surface.width == width &&
        window->surface.height == height)
        return 0;
    if (lh_surface_init(&replacement, width, height) != 0) {
        errno = ENOMEM;
        return -1;
    }

    copy_width = window->surface.width < width
        ? window->surface.width : width;
    copy_height = window->surface.height < height
        ? window->surface.height : height;
    for (row = 0; row < copy_height; ++row) {
        memcpy(replacement.pixels + (size_t)row * replacement.stride,
               window->surface.pixels +
                   (size_t)row * window->surface.stride,
               (size_t)copy_width * sizeof(uint32_t));
    }

    damage_window_bounds(c, window);
    previous = window->surface;
    window->surface = replacement;
    window->x = x;
    window->y = y;
    damage_window_bounds(c, window);
    lh_surface_destroy(&previous);
    return 0;
}

int lh_compositor_window_resize(LhCompositor *c, uint32_t id,
                                int32_t x, int32_t y,
                                uint32_t width, uint32_t height)
{
    LhCompositorWindow *window = find_window(c, id, NULL);
    unsigned int was_maximized;

    if (!window) {
        errno = ENOENT;
        return -1;
    }
    was_maximized = window->maximized;
    if (resize_window_surface(c, id, x, y, width, height) != 0)
        return -1;
    if (was_maximized) {
        window->maximized = 0;
        window->restore_x = 0;
        window->restore_y = 0;
        window->restore_width = 0;
        window->restore_height = 0;
        damage_window_bounds(c, window);
    }
    return 0;
}

int lh_compositor_window_maximize(LhCompositor *c, uint32_t id,
                                  int32_t x, int32_t y,
                                  uint32_t width, uint32_t height)
{
    LhCompositorWindow *window = find_window(c, id, NULL);
    int32_t restore_x, restore_y;
    uint32_t restore_width, restore_height;

    if (!window) {
        errno = ENOENT;
        return -1;
    }
    if (window->maximized)
        return 0;
    if (!width || !height || x < 0 || y < 0 ||
        (uint64_t)(uint32_t)x + width > c->output.width ||
        (uint64_t)(uint32_t)y + height > c->output.height) {
        errno = EINVAL;
        return -1;
    }
    restore_x = window->x;
    restore_y = window->y;
    restore_width = window->surface.width;
    restore_height = window->surface.height;
    if (resize_window_surface(c, id, x, y, width, height) != 0)
        return -1;

    window = find_window(c, id, NULL);
    if (!window) {
        errno = EFAULT;
        return -1;
    }
    window->restore_x = restore_x;
    window->restore_y = restore_y;
    window->restore_width = restore_width;
    window->restore_height = restore_height;
    window->maximized = 1;
    damage_window_bounds(c, window);
    return 0;
}

int lh_compositor_window_restore(LhCompositor *c, uint32_t id)
{
    LhCompositorWindow *window = find_window(c, id, NULL);
    int32_t x, y;
    uint32_t width, height;

    if (!window) {
        errno = ENOENT;
        return -1;
    }
    if (!window->maximized) {
        errno = EINVAL;
        return -1;
    }
    x = window->restore_x;
    y = window->restore_y;
    width = window->restore_width;
    height = window->restore_height;
    if (!width || !height) {
        errno = EFAULT;
        return -1;
    }
    if (resize_window_surface(c, id, x, y, width, height) != 0)
        return -1;
    window = find_window(c, id, NULL);
    if (!window) {
        errno = EFAULT;
        return -1;
    }
    window->maximized = 0;
    window->restore_x = 0;
    window->restore_y = 0;
    window->restore_width = 0;
    window->restore_height = 0;
    damage_window_bounds(c, window);
    return 0;
}

int lh_compositor_window_is_maximized(const LhCompositor *c, uint32_t id)
{
    size_t i;

    if (!c || !id) {
        errno = EINVAL;
        return -1;
    }
    for (i = 0; i < c->window_count; ++i)
        if (c->windows[i].id == id)
            return c->windows[i].maximized != 0;
    errno = ENOENT;
    return -1;
}

int lh_compositor_window_get_restore_geometry(
    const LhCompositor *c, uint32_t id, int32_t *x, int32_t *y,
    uint32_t *width, uint32_t *height)
{
    size_t i;

    if (!c || !id) {
        errno = EINVAL;
        return -1;
    }
    for (i = 0; i < c->window_count; ++i) {
        const LhCompositorWindow *window = &c->windows[i];
        if (window->id != id)
            continue;
        if (!window->maximized) {
            errno = EINVAL;
            return -1;
        }
        if (x) *x = window->restore_x;
        if (y) *y = window->restore_y;
        if (width) *width = window->restore_width;
        if (height) *height = window->restore_height;
        return 0;
    }
    errno = ENOENT;
    return -1;
}

int lh_compositor_window_set_visible(LhCompositor *c, uint32_t id, int visible)
{
    LhCompositorWindow *w = find_window(c, id, NULL);
    unsigned int next = visible != 0;

    if (!w)
        return -1;
    if (w->visible != next) {
        damage_window_bounds(c, w);
        w->visible = next;
        if (next)
            damage_window_bounds(c, w);
        if (!next && c->focused_id == id) {
            c->focused_id = 0;
            for (size_t i = c->window_count; i > 0; --i) {
                if (c->windows[i - 1].visible) {
                    c->focused_id = c->windows[i - 1].id;
                    damage_window_bounds(c, &c->windows[i - 1]);
                    break;
                }
            }
        }
    }
    return 0;
}

int lh_compositor_window_raise(LhCompositor *c, uint32_t id)
{
    size_t index;
    LhCompositorWindow *w = find_window(c, id, &index);
    LhCompositorWindow saved;

    if (!w)
        return -1;
    if (index + 1 == c->window_count)
        return 0;
    damage_window_bounds(c, w);
    saved = *w;
    memmove(&c->windows[index], &c->windows[index + 1],
            (c->window_count - index - 1) * sizeof(c->windows[0]));
    c->windows[c->window_count - 1] = saved;
    return 0;
}

int lh_compositor_focus(LhCompositor *c, uint32_t id)
{
    LhCompositorWindow *next = find_window(c, id, NULL);
    LhCompositorWindow *old;

    if (!next || !next->visible)
        return -1;
    old = find_window(c, c->focused_id, NULL);
    if (old && old != next)
        damage_window_bounds(c, old);
    if (lh_compositor_window_raise(c, id) != 0)
        return -1;
    next = find_window(c, id, NULL);
    if (!next)
        return -1;
    c->focused_id = id;
    damage_window_bounds(c, next);
    return 0;
}

int lh_compositor_focus_next(LhCompositor *c)
{
    size_t current = SIZE_MAX;
    size_t i;

    if (!c || !c->window_count)
        return -1;
    for (i = 0; i < c->window_count; ++i) {
        if (c->windows[i].id == c->focused_id) {
            current = i;
            break;
        }
    }
    for (i = 1; i <= c->window_count; ++i) {
        size_t index = current == SIZE_MAX
            ? c->window_count - i
            : (current + c->window_count - i) % c->window_count;
        if (c->windows[index].visible)
            return lh_compositor_focus(c, c->windows[index].id);
    }
    return -1;
}

int lh_compositor_window_set_title(LhCompositor *c, uint32_t id,
                                   const char *title)
{
    LhCompositorWindow *w = find_window(c, id, NULL);
    size_t i;

    if (!w || !title) {
        errno = EINVAL;
        return -1;
    }
    damage_window_bounds(c, w);
    for (i = 0; i + 1 < sizeof(w->title) && title[i]; ++i) {
        unsigned char ch = (unsigned char)title[i];
        w->title[i] = ch >= 32 && ch <= 126 ? (char)ch : '?';
    }
    w->title[i] = '\0';
    w->decorated = 1;
    damage_window_bounds(c, w);
    return 0;
}

static int ensure_blur_scratch(LhCompositor *c)
{
    size_t pixels;
    size_t line_pixels;

    if (!c || !c->output.pixels || !c->output.width ||
        !c->output.height || c->output.stride < c->output.width) {
        errno = EINVAL;
        return -1;
    }
    if ((size_t)c->output.stride > SIZE_MAX / c->output.height) {
        errno = EOVERFLOW;
        return -1;
    }
    pixels = (size_t)c->output.stride * c->output.height;
    line_pixels = c->output.width > c->output.height
        ? c->output.width : c->output.height;
    if (pixels > SIZE_MAX / sizeof(uint32_t) ||
        line_pixels > SIZE_MAX / sizeof(uint32_t)) {
        errno = EOVERFLOW;
        return -1;
    }
    if (!c->blur_scratch) {
        c->blur_scratch = malloc(pixels * sizeof(uint32_t));
        if (!c->blur_scratch)
            return -1;
        c->blur_scratch_pixels = pixels;
    }
    if (!c->blur_line) {
        c->blur_line = malloc(line_pixels * sizeof(uint32_t));
        if (!c->blur_line)
            return -1;
        c->blur_line_pixels = line_pixels;
    }
    return 0;
}

int lh_compositor_window_set_opacity(LhCompositor *c, uint32_t id,
                                     unsigned int opacity)
{
    LhCompositorWindow *w = find_window(c, id, NULL);

    if (!w) {
        errno = ENOENT;
        return -1;
    }
    if (opacity > UINT8_MAX) {
        errno = ERANGE;
        return -1;
    }
    if (w->opacity != opacity) {
        damage_window_bounds(c, w);
        w->opacity = (uint8_t)opacity;
        damage_window_bounds(c, w);
    }
    return 0;
}

int lh_compositor_window_set_backdrop_blur(LhCompositor *c,
                                           uint32_t id,
                                           unsigned int radius)
{
    LhCompositorWindow *w = find_window(c, id, NULL);

    if (!w) {
        errno = ENOENT;
        return -1;
    }
    if (radius > LH_COMPOSITOR_MAX_BACKDROP_BLUR) {
        errno = ERANGE;
        return -1;
    }
    if (radius && ensure_blur_scratch(c) != 0)
        return -1;
    if (w->backdrop_blur_radius != radius) {
        damage_window_bounds(c, w);
        w->backdrop_blur_radius = (uint8_t)radius;
        damage_window_bounds(c, w);
    }
    return 0;
}

int lh_compositor_window_set_pixel_format(LhCompositor *c, uint32_t id,
                                          uint32_t format)
{
    LhCompositorWindow *w = find_window(c, id, NULL);

    if (!w) {
        errno = ENOENT;
        return -1;
    }
    if (format != LH_PIXEL_FORMAT_XRGB32 &&
        format != LH_PIXEL_FORMAT_ARGB32) {
        errno = EINVAL;
        return -1;
    }
    if (w->backdrop_blur_radius && format != LH_PIXEL_FORMAT_XRGB32) {
        errno = EINVAL;
        return -1;
    }
    if (w->pixel_format != format) {
        damage_window_bounds(c, w);
        w->pixel_format = format;
        damage_window_bounds(c, w);
    }
    return 0;
}

LhSurface *lh_compositor_window_surface(LhCompositor *c, uint32_t id)
{
    LhCompositorWindow *w = find_window(c, id, NULL);
    return w ? &w->surface : NULL;
}

int lh_compositor_window_get_geometry(const LhCompositor *c,
                                      uint32_t id, int32_t *x, int32_t *y,
                                      uint32_t *width, uint32_t *height)
{
    size_t i;

    if (!c || !id)
        return -1;
    for (i = 0; i < c->window_count; ++i) {
        const LhCompositorWindow *w = &c->windows[i];
        if (w->id == id) {
            if (x) *x = w->x;
            if (y) *y = w->y;
            if (width) *width = w->surface.width;
            if (height) *height = w->surface.height;
            return 0;
        }
    }
    return -1;
}

uint32_t lh_compositor_hit_test(const LhCompositor *c, int32_t x, int32_t y)
{
    size_t i;

    if (!c)
        return 0;
    for (i = c->window_count; i > 0; --i) {
        const LhCompositorWindow *w = &c->windows[i - 1];
        int64_t right = (int64_t)w->x + w->surface.width;
        int64_t bottom = (int64_t)w->y + w->surface.height;
        int64_t top = (int64_t)w->y -
            (w->decorated ? LH_COMPOSITOR_TITLEBAR_HEIGHT : 0);

        if (w->visible && x >= w->x && y >= top &&
            (int64_t)x < right && (int64_t)y < bottom)
            return w->id;
    }
    return 0;
}

int lh_compositor_window_damage(LhCompositor *c, uint32_t id,
                                LhRect local)
{
    LhCompositorWindow *w = find_window(c, id, NULL);
    int64_t left, top, right, bottom;

    if (!w)
        return -1;
    left = local.x;
    top = local.y;
    right = left + local.width;
    bottom = top + local.height;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > w->surface.width) right = w->surface.width;
    if (bottom > w->surface.height) bottom = w->surface.height;
    if (left >= right || top >= bottom)
        return 0;
    damage_bounds(c, (int64_t)w->x + left, (int64_t)w->y + top,
                  (uint64_t)(right - left), (uint64_t)(bottom - top));
    return 0;
}

int lh_compositor_cursor_move(LhCompositor *c, int32_t x, int32_t y)
{
    if (!c || !c->output.pixels)
        return -1;
    if (c->cursor_visible)
        damage_bounds(c, c->cursor_x, c->cursor_y, 10, 16);
    c->cursor_x = x;
    c->cursor_y = y;
    c->cursor_visible = 1;
    damage_bounds(c, c->cursor_x, c->cursor_y, 10, 16);
    return 0;
}

int lh_compositor_cursor_set_visible(LhCompositor *c, int visible)
{
    unsigned int next = visible != 0;

    if (!c || !c->output.pixels)
        return -1;
    if (c->cursor_visible != next) {
        if (c->cursor_visible)
            damage_bounds(c, c->cursor_x, c->cursor_y, 10, 16);
        c->cursor_visible = next;
        if (c->cursor_visible)
            damage_bounds(c, c->cursor_x, c->cursor_y, 10, 16);
    }
    return 0;
}

int lh_compositor_damage(LhCompositor *c, LhRect screen)
{
    if (!c || !c->output.pixels)
        return -1;
    damage_bounds(c, screen.x, screen.y, screen.width, screen.height);
    return 0;
}

int lh_compositor_compose_damage(LhCompositor *c,
                                 LhRect *damage, size_t capacity,
                                 int *full_damage)
{
    LhRect full;
    size_t damage_count, i, j;

    if (!c || !c->output.pixels || !full_damage ||
        (capacity && !damage) || capacity < c->damage_count) {
        errno = EINVAL;
        return -1;
    }
    *full_damage = 0;
    if (!c->full_damage && !c->damage_count)
        return 0;

    full.x = 0;
    full.y = 0;
    full.width = c->output.width;
    full.height = c->output.height;
    damage_count = c->full_damage ? 1 : c->damage_count;
    if (c->full_damage) {
        *full_damage = 1;
        if (!damage || capacity < 1) {
            errno = ENOSPC;
            return -1;
        }
        damage[0] = full;
    } else {
        for (i = 0; i < damage_count; ++i)
            damage[i] = c->damage[i];
    }

    for (i = 0; i < damage_count; ++i) {
        const LhRect *r = c->full_damage ? &full : &c->damage[i];
        uint32_t y;

        for (y = (uint32_t)r->y; y < (uint32_t)r->y + r->height; ++y) {
            uint32_t *row = c->output.pixels +
                (size_t)y * c->output.stride + (uint32_t)r->x;
            uint32_t x;
            uint32_t color = background_pixel(c, y);
            for (x = 0; x < r->width; ++x)
                row[x] = color;
        }
        for (j = 0; j < c->window_count; ++j)
            draw_window_region(c, &c->windows[j], r);
        draw_cursor_region(c, r);
    }

    c->damage_count = 0;
    c->full_damage = 0;
    return (int)damage_count;
}

int lh_compositor_compose(LhCompositor *c)
{
    LhRect damage[LH_COMPOSITOR_MAX_DAMAGE];
    int full_damage = 0;

    return lh_compositor_compose_damage(c, damage,
                                        LH_COMPOSITOR_MAX_DAMAGE,
                                        &full_damage);
}

int lh_compositor_self_test(void)
{
    LhCompositor c;
    LhSurface *surface;
    uint32_t back_id, front_id;
    int32_t window_x, window_y;
    uint32_t window_width, window_height;
    int result = 1;
    int stage = 0;
    int blur_stage = 0;

    {
        LhRect damage[LH_COMPOSITOR_MAX_DAMAGE];
        int full = 0;
        size_t i;

        if (lh_compositor_init(&c, 140, 140, UINT32_C(0x00112233)) != 0)
            return 1;
        if (lh_compositor_compose_damage(&c, damage,
                                         LH_COMPOSITOR_MAX_DAMAGE,
                                         &full) != 1 ||
            !full || damage[0].x != 0 || damage[0].y != 0 ||
            damage[0].width != 140 || damage[0].height != 140)
            goto damage_done;
        if (lh_compositor_damage(&c, (LhRect){2, 2, 1, 1}) != 0)
            goto damage_done;
        if (lh_compositor_compose_damage(&c, damage, 0, &full) != -1 ||
            errno != EINVAL)
            goto damage_done;
        if (c.damage_count != 1)
            goto damage_done;
        if (lh_compositor_compose_damage(&c, damage,
                                         LH_COMPOSITOR_MAX_DAMAGE,
                                         &full) != 1 ||
            full || damage[0].x != 2 || damage[0].y != 2 ||
            damage[0].width != 1 || damage[0].height != 1)
            goto damage_done;
        for (i = 0; i < LH_COMPOSITOR_MAX_DAMAGE + 1; ++i) {
            LhRect r = {
                (int32_t)(i * 2), 130, 1, 1
            };
            if (lh_compositor_damage(&c, r) != 0)
                goto damage_done;
        }
        if (!c.full_damage ||
            lh_compositor_compose_damage(&c, damage,
                                         LH_COMPOSITOR_MAX_DAMAGE,
                                         &full) != 1 ||
            !full || damage[0].x != 0 || damage[0].y != 0 ||
            damage[0].width != 140 || damage[0].height != 140)
            goto damage_done;
        lh_compositor_destroy(&c);
        goto damage_tests_done;
damage_done:
        lh_compositor_destroy(&c);
        return 1;
damage_tests_done:
        ;
    }

    {
        LhCompositor resize_compositor;
        LhSurface *resize_surface;
        uint32_t resize_id = 0;
        int32_t resize_x, resize_y;
        uint32_t resize_width, resize_height;
        int resize_result = 1;

        memset(&resize_compositor, 0, sizeof(resize_compositor));
        if (lh_compositor_init(&resize_compositor, 80, 60, 0) != 0)
            return 1;
        if (lh_compositor_window_create(&resize_compositor, 10, 12, 3, 2,
                                        &resize_id) != 0)
            goto resize_done;
        resize_surface = lh_compositor_window_surface(
            &resize_compositor, resize_id);
        if (!resize_surface)
            goto resize_done;
        resize_surface->pixels[0] = UINT32_C(0x00112233);
        resize_surface->pixels[1] = UINT32_C(0x00445566);
        resize_surface->pixels[2] = UINT32_C(0x00778899);
        resize_surface->pixels[resize_surface->stride] =
            UINT32_C(0x00aabbcc);
        resize_surface->pixels[resize_surface->stride + 1] =
            UINT32_C(0x00ddeeff);
        resize_surface->pixels[resize_surface->stride + 2] =
            UINT32_C(0x00010203);
        if (lh_compositor_window_resize(&resize_compositor, resize_id,
                                        9, 11, 5, 4) != 0)
            goto resize_done;
        resize_surface = lh_compositor_window_surface(
            &resize_compositor, resize_id);
        if (!resize_surface || resize_surface->width != 5 ||
            resize_surface->height != 4 || resize_surface->stride != 5 ||
            resize_surface->pixels[0] != UINT32_C(0x00112233) ||
            resize_surface->pixels[1] != UINT32_C(0x00445566) ||
            resize_surface->pixels[2] != UINT32_C(0x00778899) ||
            resize_surface->pixels[5] != UINT32_C(0x00aabbcc) ||
            resize_surface->pixels[6] != UINT32_C(0x00ddeeff) ||
            resize_surface->pixels[7] != UINT32_C(0x00010203) ||
            resize_surface->pixels[3] != 0 ||
            resize_surface->pixels[4] != 0 ||
            resize_surface->pixels[15] != 0)
            goto resize_done;
        errno = 0;
        if (lh_compositor_window_resize(&resize_compositor, resize_id,
                                        9, 11, 0, 4) == 0 ||
            errno != EINVAL ||
            lh_compositor_window_get_geometry(
                &resize_compositor, resize_id, &resize_x, &resize_y,
                &resize_width, &resize_height) != 0 ||
            resize_x != 9 || resize_y != 11 ||
            resize_width != 5 || resize_height != 4)
            goto resize_done;
        resize_surface = lh_compositor_window_surface(
            &resize_compositor, resize_id);
        if (!resize_surface || resize_surface->pixels[0] !=
            UINT32_C(0x00112233) ||
            lh_compositor_window_is_maximized(
                &resize_compositor, resize_id) != 0)
            goto resize_done;

        errno = 0;
        if (lh_compositor_window_maximize(
                &resize_compositor, resize_id, 8, 8, 81, 48) == 0 ||
            errno != EINVAL ||
            lh_compositor_window_is_maximized(
                &resize_compositor, resize_id) != 0)
            goto resize_done;

        if (lh_compositor_window_maximize(
                &resize_compositor, resize_id, 8, 8, 64, 48) != 0 ||
            lh_compositor_window_is_maximized(
                &resize_compositor, resize_id) != 1 ||
            lh_compositor_window_get_restore_geometry(
                &resize_compositor, resize_id, &resize_x, &resize_y,
                &resize_width, &resize_height) != 0 ||
            resize_x != 9 || resize_y != 11 ||
            resize_width != 5 || resize_height != 4 ||
            lh_compositor_window_get_geometry(
                &resize_compositor, resize_id, &resize_x, &resize_y,
                &resize_width, &resize_height) != 0 ||
            resize_x != 8 || resize_y != 8 ||
            resize_width != 64 || resize_height != 48)
            goto resize_done;
        resize_surface = lh_compositor_window_surface(
            &resize_compositor, resize_id);
        if (!resize_surface || resize_surface->stride != 64 ||
            resize_surface->pixels[0] != UINT32_C(0x00112233) ||
            resize_surface->pixels[1] != UINT32_C(0x00445566) ||
            resize_surface->pixels[64] != UINT32_C(0x00aabbcc) ||
            resize_surface->pixels[5] != 0 ||
            resize_surface->pixels[63] != 0)
            goto resize_done;

        if (lh_compositor_window_restore(
                &resize_compositor, resize_id) != 0 ||
            lh_compositor_window_is_maximized(
                &resize_compositor, resize_id) != 0 ||
            lh_compositor_window_get_geometry(
                &resize_compositor, resize_id, &resize_x, &resize_y,
                &resize_width, &resize_height) != 0 ||
            resize_x != 9 || resize_y != 11 ||
            resize_width != 5 || resize_height != 4)
            goto resize_done;
        resize_surface = lh_compositor_window_surface(
            &resize_compositor, resize_id);
        if (!resize_surface || resize_surface->pixels[0] !=
            UINT32_C(0x00112233))
            goto resize_done;

        if (lh_compositor_window_maximize(
                &resize_compositor, resize_id, 8, 8, 64, 48) != 0 ||
            lh_compositor_window_resize(
                &resize_compositor, resize_id, 12, 13, 6, 5) != 0 ||
            lh_compositor_window_is_maximized(
                &resize_compositor, resize_id) != 0 ||
            lh_compositor_window_get_restore_geometry(
                &resize_compositor, resize_id, NULL, NULL, NULL, NULL) == 0)
            goto resize_done;
        resize_result = 0;
resize_done:
        lh_compositor_destroy(&resize_compositor);
        if (resize_result != 0)
            return 1;
    }

    {
        const uint32_t top = UINT32_C(0x00102030);
        const uint32_t bottom = UINT32_C(0x00a0b0c0);
        const uint32_t lower_middle = UINT32_C(0x00708090);

        if (lh_compositor_init(&c, 4, 4, UINT32_C(0x00000000)) != 0)
            return 1;
        if (lh_compositor_set_background_gradient(&c, top, bottom) != 0 ||
            lh_compositor_compose(&c) != 1 ||
            c.output.pixels[0] != top ||
            c.output.pixels[3 * 4] != bottom ||
            c.output.pixels[1 * 4] != UINT32_C(0x00405060) ||
            c.output.pixels[2 * 4] != lower_middle)
            goto background_fail;
        for (size_t i = 0; i < 4; ++i)
            c.output.pixels[2 * 4 + i] = UINT32_C(0x00ffffff);
        if (lh_compositor_damage(&c, (LhRect){1, 2, 2, 1}) != 0 ||
            lh_compositor_compose(&c) != 1 ||
            c.output.pixels[2 * 4] != UINT32_C(0x00ffffff) ||
            c.output.pixels[2 * 4 + 1] != lower_middle ||
            c.output.pixels[2 * 4 + 2] != lower_middle ||
            c.output.pixels[2 * 4 + 3] != UINT32_C(0x00ffffff))
            goto background_fail;
        lh_compositor_destroy(&c);
    }
    goto background_test_done;

background_fail:
    lh_compositor_destroy(&c);
    return 1;

background_test_done:
    stage = 1;
    if (lh_compositor_init(&c, 8, 6, UINT32_C(0x00101010)) != 0)
        return 1;
    if (lh_compositor_compose(&c) != 1 ||
        c.output.pixels[0] != UINT32_C(0x00101010))
        goto done;

    stage = 2;
    if (lh_compositor_window_create(&c, 1, 1, 4, 4, &back_id) != 0)
        goto done;
    surface = lh_compositor_window_surface(&c, back_id);
    if (!surface ||
        lh_surface_fill(surface, (LhRect){0, 0, 4, 4},
                        UINT32_C(0x00aa0000)) != 0 ||
        lh_compositor_window_damage(&c, back_id, (LhRect){0, 0, 4, 4}) != 0 ||
        lh_compositor_compose(&c) < 1 ||
        c.output.pixels[1 * 8 + 1] != UINT32_C(0x00aa0000) ||
        c.output.pixels[0] != UINT32_C(0x00101010))
        goto done;

    stage = 3;
    if (lh_compositor_window_create(&c, 2, 2, 2, 2, &front_id) != 0)
        goto done;
    surface = lh_compositor_window_surface(&c, front_id);
    if (!surface ||
        lh_surface_fill(surface, (LhRect){0, 0, 2, 2},
                        UINT32_C(0x000000bb)) != 0 ||
        lh_compositor_window_damage(&c, front_id, (LhRect){0, 0, 2, 2}) != 0 ||
        lh_compositor_compose(&c) < 1 ||
        c.output.pixels[2 * 8 + 2] != UINT32_C(0x000000bb))
        goto done;

    stage = 4;
    if (lh_compositor_hit_test(&c, 2, 2) != front_id ||
        lh_compositor_focus(&c, back_id) != 0 ||
        lh_compositor_hit_test(&c, 2, 2) != back_id ||
        c.focused_id != back_id ||
        lh_compositor_compose(&c) < 1 ||
        c.output.pixels[2 * 8 + 2] != UINT32_C(0x00aa0000))
        goto done;

    stage = 5;
    if (lh_compositor_cursor_move(&c, 1, 1) != 0 ||
        lh_compositor_compose(&c) < 1 ||
        c.output.pixels[1 * 8 + 1] != UINT32_C(0x00000000) ||
        lh_compositor_cursor_move(&c, 6, 4) != 0 ||
        lh_compositor_compose(&c) < 1 ||
        c.output.pixels[1 * 8 + 1] != UINT32_C(0x00aa0000) ||
        c.output.pixels[4 * 8 + 6] != UINT32_C(0x00000000) ||
        lh_compositor_cursor_set_visible(&c, 0) != 0 ||
        lh_compositor_compose(&c) < 1)
        goto done;

    stage = 6;
    if (lh_compositor_window_move(&c, front_id, 6, 4) != 0 ||
        lh_compositor_window_get_geometry(&c, front_id, &window_x,
                                           &window_y, &window_width,
                                           &window_height) != 0 ||
        window_x != 6 || window_y != 4 ||
        window_width != 2 || window_height != 2 ||
        lh_compositor_compose(&c) < 1 ||
        c.output.pixels[2 * 8 + 2] != UINT32_C(0x00aa0000) ||
        c.output.pixels[4 * 8 + 6] != UINT32_C(0x000000bb))
        goto done;

    stage = 7;
    if (lh_compositor_window_destroy(&c, back_id) != 0 ||
        lh_compositor_compose(&c) < 1 ||
        c.output.pixels[1 * 8 + 1] != UINT32_C(0x00101010) ||
        c.output.pixels[4 * 8 + 6] != UINT32_C(0x000000bb))
        goto done;

    stage = 8;
    if (lh_compositor_window_set_visible(&c, front_id, 0) != 0 ||
        lh_compositor_compose(&c) < 1 ||
        c.output.pixels[4 * 8 + 6] != UINT32_C(0x00101010) ||
        lh_compositor_window_set_visible(&c, front_id, 1) != 0 ||
        lh_compositor_compose(&c) < 1 ||
        c.output.pixels[4 * 8 + 6] != UINT32_C(0x000000bb))
        goto done;

    result = 0;

done:
    if (result)
        fprintf(stderr, "COMPOSITOR_TEST_STAGE=%d\n", stage);
    lh_compositor_destroy(&c);
    if (result)
        return result;

    {
        uint32_t opacity_id;
        LhSurface *opacity_surface;

        if (lh_compositor_init(&c, 4, 4,
                               UINT32_C(0x00102030)) != 0)
            return 1;
        if (lh_compositor_window_create(&c, 1, 1, 1, 1,
                                        &opacity_id) != 0)
            goto opacity_fail;
        opacity_surface = lh_compositor_window_surface(&c, opacity_id);
        if (!opacity_surface ||
            lh_surface_fill(opacity_surface, (LhRect){0, 0, 1, 1},
                            UINT32_C(0x00e04020)) != 0 ||
            lh_compositor_window_set_opacity(&c, opacity_id, 128) != 0 ||
            lh_compositor_window_damage(&c, opacity_id,
                                        (LhRect){0, 0, 1, 1}) != 0 ||
            lh_compositor_compose(&c) < 1 ||
            c.output.pixels[1 * 4 + 1] != UINT32_C(0x00783028))
            goto opacity_fail;
        if (lh_compositor_window_set_opacity(&c, opacity_id, 0) != 0 ||
            lh_compositor_compose(&c) < 1 ||
            c.output.pixels[1 * 4 + 1] != UINT32_C(0x00102030))
            goto opacity_fail;
        if (lh_compositor_window_set_opacity(&c, opacity_id, 255) != 0 ||
            lh_compositor_compose(&c) < 1 ||
            c.output.pixels[1 * 4 + 1] != UINT32_C(0x00e04020))
            goto opacity_fail;
        errno = 0;
        if (lh_compositor_window_set_opacity(&c, opacity_id, 256) != -1 ||
            errno != ERANGE)
            goto opacity_fail;
        if (lh_compositor_window_set_pixel_format(
                &c, opacity_id, LH_PIXEL_FORMAT_ARGB32) != 0 ||
            lh_surface_fill(opacity_surface, (LhRect){0, 0, 1, 1},
                            UINT32_C(0x80e04020)) != 0 ||
            lh_compositor_window_damage(&c, opacity_id,
                                        (LhRect){0, 0, 1, 1}) != 0 ||
            lh_compositor_compose(&c) < 1 ||
            c.output.pixels[1 * 4 + 1] != UINT32_C(0x00783028))
            goto opacity_fail;
        if (lh_compositor_window_set_opacity(&c, opacity_id, 128) != 0 ||
            lh_compositor_window_damage(&c, opacity_id,
                                        (LhRect){0, 0, 1, 1}) != 0 ||
            lh_compositor_compose(&c) < 1 ||
            c.output.pixels[1 * 4 + 1] != UINT32_C(0x0044282c))
            goto opacity_fail;
        if (lh_surface_fill(opacity_surface, (LhRect){0, 0, 1, 1},
                            UINT32_C(0x00e04020)) != 0 ||
            lh_compositor_window_set_opacity(&c, opacity_id, 255) != 0 ||
            lh_compositor_window_damage(&c, opacity_id,
                                        (LhRect){0, 0, 1, 1}) != 0 ||
            lh_compositor_compose(&c) < 1 ||
            c.output.pixels[1 * 4 + 1] != UINT32_C(0x00102030))
            goto opacity_fail;
        errno = 0;
        if (lh_compositor_window_set_pixel_format(&c, opacity_id, 3) != -1 ||
            errno != EINVAL)
            goto opacity_fail;
        lh_compositor_destroy(&c);
    }
    {
        uint32_t decorated_id;
        LhSurface *decorated_surface;

        if (lh_compositor_init(&c, 96, 72,
                               UINT32_C(0x00101010)) != 0)
            return 1;
        if (lh_compositor_window_create(&c, 12, 40, 64, 20,
                                        &decorated_id) != 0 ||
            lh_compositor_window_set_title(&c, decorated_id,
                                           "native test window") != 0)
            goto decoration_fail;
        decorated_surface = lh_compositor_window_surface(&c, decorated_id);
        if (!decorated_surface ||
            lh_surface_fill(decorated_surface,
                            (LhRect){0, 0, 64, 20},
                            UINT32_C(0x00006080)) != 0 ||
            lh_compositor_window_damage(&c, decorated_id,
                                       (LhRect){0, 0, 64, 20}) != 0 ||
            lh_compositor_compose(&c) < 1 ||
            lh_compositor_hit_test(&c, 14, 20) != decorated_id ||
            lh_compositor_hit_test(&c, 14, 40) != decorated_id ||
            c.output.pixels[20 * 96 + 12] == UINT32_C(0x00101010) ||
            c.output.pixels[22 * 96 + 57] != UINT32_C(0x007d3028))
            goto decoration_fail;
        if (lh_compositor_window_move(&c, decorated_id, 20, 44) != 0 ||
            lh_compositor_compose(&c) < 1 ||
            c.output.pixels[20 * 96 + 12] != UINT32_C(0x00101010) ||
            c.output.pixels[24 * 96 + 20] == UINT32_C(0x00101010))
            goto decoration_fail;
        if (lh_compositor_focus_next(&c) != 0 ||
            c.focused_id != decorated_id ||
            lh_compositor_window_destroy(&c, decorated_id) != 0 ||
            c.focused_id != 0)
            goto decoration_fail;
        lh_compositor_destroy(&c);
    }
    {
        uint32_t base_id, glass_id;
        LhSurface *base_surface, *glass_surface;
        LhRect damage[LH_COMPOSITOR_MAX_DAMAGE];
        int full = 0;

        if (lh_compositor_init(&c, 5, 5, UINT32_C(0x00000000)) != 0)
            return 1;
        blur_stage = 1;
        if (lh_compositor_window_create(&c, 0, 0, 5, 5, &base_id) != 0)
            goto blur_fail;
        base_surface = lh_compositor_window_surface(&c, base_id);
        if (!base_surface ||
            lh_surface_fill(base_surface, (LhRect){0, 0, 5, 5},
                            UINT32_C(0x00000000)) != 0 ||
            lh_surface_fill(base_surface, (LhRect){2, 2, 1, 1},
                            UINT32_C(0x00ffffff)) != 0 ||
            lh_compositor_window_damage(&c, base_id,
                                        (LhRect){0, 0, 5, 5}) != 0 ||
            lh_compositor_compose(&c) != 1)
            goto blur_fail;

        blur_stage = 2;
        if (lh_compositor_window_create(&c, 1, 1, 3, 3, &glass_id) != 0)
            goto blur_fail;
        glass_surface = lh_compositor_window_surface(&c, glass_id);
        if (!glass_surface ||
            lh_surface_fill(glass_surface, (LhRect){0, 0, 3, 3},
                            UINT32_C(0x000000ff)) != 0 ||
            lh_compositor_window_set_opacity(&c, glass_id, 128) != 0 ||
            lh_compositor_window_set_backdrop_blur(&c, glass_id, 1) != 0)
            goto blur_fail;
        errno = 0;
        if (lh_compositor_window_set_pixel_format(
                &c, glass_id, LH_PIXEL_FORMAT_ARGB32) != -1 ||
            errno != EINVAL)
            goto blur_fail;
        errno = 0;
        if (lh_compositor_window_set_backdrop_blur(
                &c, glass_id, LH_COMPOSITOR_MAX_BACKDROP_BLUR + 1u) != -1 ||
            errno != ERANGE)
            goto blur_fail;
        blur_stage = 3;
        if (lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1)
            goto blur_fail;
        if (!full || damage[0].x != 0 || damage[0].y != 0 ||
            damage[0].width != 5 || damage[0].height != 5 ||
            c.output.pixels[1 * 5 + 1] != UINT32_C(0x000e0e8e) ||
            c.output.pixels[2 * 5 + 2] != UINT32_C(0x000e0e8e) ||
            c.output.pixels[3 * 5 + 3] != UINT32_C(0x000e0e8e))
            goto blur_fail;

        /*
         * Nonuniform source verifies that the sliding sums preserve the
         * separable horizontal-then-vertical integer averaging semantics.
         */
        blur_stage = 30;
        {
            size_t px, py;
            for (py = 0; py < 5; ++py) {
                for (px = 0; px < 5; ++px) {
                    uint32_t red = (uint32_t)(px * 17u + py * 3u);
                    uint32_t green = (uint32_t)(px * 5u + py * 21u);
                    uint32_t blue = (uint32_t)(px * 11u + py * 7u);
                    base_surface->pixels[py * base_surface->stride + px] =
                        (red << 16) | (green << 8) | blue;
                }
            }
        }
        if (lh_compositor_window_damage(&c, base_id,
                                        (LhRect){0, 0, 5, 5}) != 0 ||
            lh_compositor_window_set_backdrop_blur(&c, glass_id, 2) != 0 ||
            !c.full_damage ||
            lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1 ||
            !full ||
            c.output.pixels[2 * 5 + 2] != UINT32_C(0x00141a92))
            goto blur_fail;

        if (lh_surface_fill(base_surface, (LhRect){0, 0, 5, 5},
                            UINT32_C(0x00000000)) != 0 ||
            lh_surface_fill(base_surface, (LhRect){2, 2, 1, 1},
                            UINT32_C(0x00ffffff)) != 0 ||
            lh_compositor_window_damage(&c, base_id,
                                        (LhRect){0, 0, 5, 5}) != 0 ||
            lh_compositor_window_set_backdrop_blur(&c, glass_id, 1) != 0 ||
            !c.full_damage ||
            lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1 ||
            !full ||
            c.output.pixels[2 * 5 + 2] != UINT32_C(0x000e0e8e))
            goto blur_fail;

        /* Exercise the maximum supported radius across all screen edges. */
        blur_stage = 31;
        if (lh_compositor_window_set_backdrop_blur(&c, glass_id, 12) != 0 ||
            !c.full_damage ||
            lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1 ||
            !full ||
            c.output.pixels[1 * 5 + 1] != UINT32_C(0x00050585) ||
            c.output.pixels[2 * 5 + 2] != UINT32_C(0x00050585) ||
            c.output.pixels[3 * 5 + 3] != UINT32_C(0x00050585))
            goto blur_fail;

        blur_stage = 32;
        if (lh_compositor_window_set_backdrop_blur(&c, glass_id, 1) != 0 ||
            !c.full_damage ||
            lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1 ||
            !full || c.output.pixels[2 * 5 + 2] != UINT32_C(0x000e0e8e))
            goto blur_fail;

        blur_stage = 33;
        if (lh_compositor_window_set_opacity(&c, glass_id, 0) != 0 ||
            !c.full_damage ||
            lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1 ||
            !full || c.output.pixels[2 * 5 + 2] != UINT32_C(0x00ffffff))
            goto blur_fail;
        /*
         * A fully transparent glass panel must not force full-frame damage.
         * Re-enabling opacity must invalidate the complete backdrop again.
         */
        if (lh_surface_fill(base_surface, (LhRect){0, 0, 1, 1},
                            UINT32_C(0x00ffffff)) != 0 ||
            lh_compositor_window_damage(&c, base_id,
                                        (LhRect){0, 0, 1, 1}) != 0 ||
            c.full_damage || c.damage_count != 1 ||
            lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1 ||
            full || damage[0].x != 0 || damage[0].y != 0 ||
            damage[0].width != 1 || damage[0].height != 1)
            goto blur_fail;
        if (lh_compositor_window_set_opacity(&c, glass_id, 128) != 0 ||
            !c.full_damage ||
            lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1 ||
            !full || c.output.pixels[2 * 5 + 2] != UINT32_C(0x000e0e8e))
            goto blur_fail;

        blur_stage = 4;
        if (lh_surface_fill(base_surface, (LhRect){2, 2, 1, 1},
                            UINT32_C(0x00000000)) != 0 ||
            lh_compositor_window_damage(&c, base_id,
                                        (LhRect){2, 2, 1, 1}) != 0 ||
            !c.full_damage ||
            lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1 ||
            !full || c.output.pixels[2 * 5 + 2] != UINT32_C(0x00000080))
            goto blur_fail;

        blur_stage = 5;
        if (lh_compositor_window_set_visible(&c, glass_id, 0) != 0 ||
            !c.full_damage ||
            lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1 ||
            !full || c.output.pixels[2 * 5 + 2] != UINT32_C(0x00000000))
            goto blur_fail;
        blur_stage = 6;
        if (lh_compositor_window_set_visible(&c, glass_id, 1) != 0 ||
            !c.full_damage ||
            lh_compositor_compose_damage(&c, damage,
                LH_COMPOSITOR_MAX_DAMAGE, &full) != 1 ||
            !full || c.output.pixels[2 * 5 + 2] != UINT32_C(0x00000080))
            goto blur_fail;
        blur_stage = 7;
        if (lh_compositor_window_set_backdrop_blur(&c, glass_id, 0) != 0 ||
            lh_compositor_compose(&c) != 1 ||
            c.output.pixels[2 * 5 + 2] != UINT32_C(0x00000080))
            goto blur_fail;
        lh_compositor_destroy(&c);
    }
    goto blur_test_done;

blur_fail:
    fprintf(stderr, "COMPOSITOR_BLUR_STAGE=%d\n", blur_stage);
    lh_compositor_destroy(&c);
    return 1;

blur_test_done:
    ;
    return 0;

decoration_fail:
    lh_compositor_destroy(&c);
    return 1;

opacity_fail:
    lh_compositor_destroy(&c);
    return 1;
}
