#include "lh_compositor.h"

#include <errno.h>

#include <limits.h>
#include <stdio.h>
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

    for (i = 0; i < c->damage_count; ++i) {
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

            old->x = (int32_t)left;
            old->y = (int32_t)top;
            old->width = (uint32_t)(merged_right - left);
            old->height = (uint32_t)(merged_bottom - top);
            return;
        }
    }

    if (c->damage_count == LH_COMPOSITOR_MAX_DAMAGE) {
        c->damage_count = 0;
        c->full_damage = 1;
        return;
    }
    c->damage[c->damage_count++] = r;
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

    if (!w->visible || left >= right || top >= bottom)
        return;

    for (y = top; y < bottom; ++y) {
        uint32_t *dst = c->output.pixels +
            (size_t)y * c->output.stride + (size_t)left;
        const uint32_t *src = w->surface.pixels +
            (size_t)(y - w->y) * w->surface.stride +
            (size_t)(left - w->x);
        memcpy(dst, src, (size_t)(right - left) * sizeof(uint32_t));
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
    c->next_id = 1;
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
    damage_bounds(c, w->x, w->y, w->surface.width, w->surface.height);
    lh_surface_destroy(&w->surface);
    if (c->focused_id == id)
        c->focused_id = 0;
    if (index + 1 < c->window_count)
        memmove(&c->windows[index], &c->windows[index + 1],
                (c->window_count - index - 1) * sizeof(c->windows[0]));
    --c->window_count;
    memset(&c->windows[c->window_count], 0, sizeof(c->windows[0]));
    return 0;
}

int lh_compositor_window_move(LhCompositor *c, uint32_t id,
                              int32_t x, int32_t y)
{
    LhCompositorWindow *w = find_window(c, id, NULL);

    if (!w)
        return -1;
    damage_bounds(c, w->x, w->y, w->surface.width, w->surface.height);
    w->x = x;
    w->y = y;
    damage_bounds(c, w->x, w->y, w->surface.width, w->surface.height);
    return 0;
}

int lh_compositor_window_set_visible(LhCompositor *c, uint32_t id, int visible)
{
    LhCompositorWindow *w = find_window(c, id, NULL);
    unsigned int next = visible != 0;

    if (!w)
        return -1;
    if (w->visible != next) {
        damage_bounds(c, w->x, w->y, w->surface.width, w->surface.height);
        w->visible = next;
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
    damage_bounds(c, w->x, w->y, w->surface.width, w->surface.height);
    saved = *w;
    memmove(&c->windows[index], &c->windows[index + 1],
            (c->window_count - index - 1) * sizeof(c->windows[0]));
    c->windows[c->window_count - 1] = saved;
    return 0;
}

int lh_compositor_focus(LhCompositor *c, uint32_t id)
{
    if (!find_window(c, id, NULL))
        return -1;
    if (lh_compositor_window_raise(c, id) != 0)
        return -1;
    c->focused_id = id;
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

        if (w->visible && x >= w->x && y >= w->y &&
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
            for (x = 0; x < r->width; ++x)
                row[x] = c->background;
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
    return result;
}
