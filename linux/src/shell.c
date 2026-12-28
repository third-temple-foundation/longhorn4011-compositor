#include "lh_shell.h"

#include <ctype.h>
#include <errno.h>
#include <string.h>

static const uint8_t font[36][7] = {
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

static uint32_t channel_mix(uint32_t a, uint32_t b, uint32_t n,
                            uint32_t d, unsigned int shift)
{
    uint32_t av = (a >> shift) & 255u;
    uint32_t bv = (b >> shift) & 255u;
    uint32_t value = (av * (d - n) + bv * n) / d;
    return value << shift;
}

static uint32_t color_mix(uint32_t a, uint32_t b, uint32_t n, uint32_t d)
{
    if (!d)
        return b;
    return channel_mix(a, b, n, d, 16) |
           channel_mix(a, b, n, d, 8) |
           channel_mix(a, b, n, d, 0);
}

static void gradient(LhSurface *surface, LhRect rect,
                     uint32_t top, uint32_t bottom)
{
    uint32_t y;

    for (y = 0; y < rect.height; ++y) {
        uint32_t color = color_mix(top, bottom, y,
                                   rect.height > 1 ? rect.height - 1 : 1);
        uint32_t x;
        uint32_t sy = (uint32_t)rect.y + y;
        for (x = 0; x < rect.width; ++x) {
            uint32_t sx = (uint32_t)rect.x + x;
            surface->pixels[(size_t)sy * surface->stride + sx] = color;
        }
    }
}

static int glyph_index(char ch)
{
    ch = (char)toupper((unsigned char)ch);
    if (ch >= 'A' && ch <= 'Z')
        return ch - 'A';
    if (ch >= '0' && ch <= '9')
        return 26 + ch - '0';
    return -1;
}

static void text(LhSurface *surface, int32_t x, int32_t y,
                 const char *value, uint32_t color)
{
    int32_t origin = x;

    while (*value) {
        int index = glyph_index(*value++);
        unsigned int row;

        if (index < 0) {
            origin += 6;
            continue;
        }
        for (row = 0; row < 7; ++row) {
            unsigned int column;
            for (column = 0; column < 5; ++column) {
                int32_t px = origin + (int32_t)column;
                int32_t py = y + (int32_t)row;
                if ((font[index][row] & (uint8_t)(1u << (4u - column))) &&
                    px >= 0 && py >= 0 &&
                    (uint32_t)px < surface->width &&
                    (uint32_t)py < surface->height)
                    surface->pixels[(size_t)py * surface->stride +
                                    (size_t)px] = color;
            }
        }
        origin += 6;
    }
}

static int create_surface(LhCompositor *compositor, int32_t x, int32_t y,
                          uint32_t width, uint32_t height,
                          uint32_t *id, LhSurface **surface)
{
    if (lh_compositor_window_create(compositor, x, y, width, height, id) != 0)
        return -1;
    *surface = lh_compositor_window_surface(compositor, *id);
    if (!*surface)
        return -1;
    return 0;
}

static int shell_window(const LhShell *shell, uint32_t id)
{
    return id && (id == shell->topbar_window ||
                  id == shell->taskbar_window ||
                  id == shell->sidebar_window ||
                  id == shell->main_window ||
                  id == shell->launcher_window);
}

static const LhCompositorWindow *taskbar_application_at(
    const LhCompositor *compositor, const LhShell *shell, size_t ordinal)
{
    const LhCompositorWindow *selected = NULL;
    uint32_t previous_id = 0;
    size_t item;

    for (item = 0; item <= ordinal; ++item) {
        size_t i;
        selected = NULL;
        for (i = 0; i < compositor->window_count; ++i) {
            const LhCompositorWindow *window = &compositor->windows[i];
            if (shell_window(shell, window->id) ||
                window->id <= previous_id)
                continue;
            if (!selected || window->id < selected->id)
                selected = window;
        }
        if (!selected)
            return NULL;
        previous_id = selected->id;
    }
    return selected;
}

static size_t taskbar_application_count(const LhCompositor *compositor,
                                        const LhShell *shell)
{
    size_t i, count = 0;

    for (i = 0; i < compositor->window_count; ++i)
        if (!shell_window(shell, compositor->windows[i].id))
            ++count;
    return count;
}

static uint64_t taskbar_hash_byte(uint64_t hash, unsigned char value)
{
    return (hash ^ value) * UINT64_C(1099511628211);
}

static uint64_t taskbar_hash_state(const LhCompositor *compositor,
                                   const LhShell *shell)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    size_t i;

    hash = taskbar_hash_byte(hash, (unsigned char)shell->taskbar_first);
    hash = taskbar_hash_byte(hash,
        (unsigned char)(shell->taskbar_first >> 8));
    hash = taskbar_hash_byte(hash,
        (unsigned char)(shell->taskbar_first >> 16));
    hash = taskbar_hash_byte(hash,
        (unsigned char)(shell->taskbar_first >> 24));
    for (i = 0; i < sizeof(compositor->focused_id); ++i)
        hash = taskbar_hash_byte(hash,
            (unsigned char)(compositor->focused_id >> (i * 8)));
    for (i = 0; i < compositor->window_count; ++i) {
        const LhCompositorWindow *window = &compositor->windows[i];
        const unsigned char *title;
        if (shell_window(shell, window->id))
            continue;
        hash = taskbar_hash_byte(hash, (unsigned char)window->id);
        hash = taskbar_hash_byte(hash, (unsigned char)(window->id >> 8));
        hash = taskbar_hash_byte(hash, (unsigned char)(window->id >> 16));
        hash = taskbar_hash_byte(hash, (unsigned char)(window->id >> 24));
        hash = taskbar_hash_byte(hash, (unsigned char)window->visible);
        for (title = (const unsigned char *)window->title; *title; ++title)
            hash = taskbar_hash_byte(hash, *title);
        hash = taskbar_hash_byte(hash, 0);
    }
    return hash;
}

static int shell_focus_fallback(LhCompositor *compositor, LhShell *shell)
{
    size_t i;

    for (i = compositor->window_count; i > 0; --i) {
        const LhCompositorWindow *window = &compositor->windows[i - 1];
        if (shell_window(shell, window->id) || !window->visible)
            continue;
        return lh_compositor_focus(compositor, window->id);
    }
    if (shell->main_window)
        return lh_compositor_focus(compositor, shell->main_window);
    return 0;
}

static void shell_raise_chrome(LhCompositor *compositor, LhShell *shell)
{
    (void)lh_compositor_window_raise(compositor, shell->topbar_window);
    (void)lh_compositor_window_raise(compositor, shell->taskbar_window);
    if (shell->launcher_visible)
        (void)lh_compositor_window_raise(compositor, shell->launcher_window);
}

static void taskbar_draw_button(LhSurface *surface, uint32_t x,
                                uint32_t width, const LhCompositorWindow *window,
                                uint32_t focused_id)
{
    char label[24];
    size_t length = 0;
    size_t limit = width > 12 ? (width - 12) / 6 : 0;
    uint32_t top, bottom, foreground;

    if (limit > sizeof(label) - 1)
        limit = sizeof(label) - 1;
    if (!window->visible) {
        top = UINT32_C(0x00303d49);
        bottom = UINT32_C(0x0019232c);
        foreground = UINT32_C(0x00889aa6);
    } else if (window->id == focused_id) {
        top = UINT32_C(0x007db6d9);
        bottom = UINT32_C(0x00304f68);
        foreground = UINT32_C(0x00ffffff);
    } else {
        top = UINT32_C(0x005a7b91);
        bottom = UINT32_C(0x00223749);
        foreground = UINT32_C(0x00d9e7ef);
    }
    gradient(surface, (LhRect){(int32_t)x, 7, width, 30}, top, bottom);
    (void)lh_surface_fill(surface, (LhRect){(int32_t)x, 7, width, 1},
                          window->id == focused_id
                              ? UINT32_C(0x00e7f7ff)
                              : UINT32_C(0x0094b9cf));
    if (!window->title[0]) {
        (void)strcpy(label, "APPLICATION");
        length = strlen(label);
    } else {
        while (length < limit && window->title[length]) {
            label[length] = window->title[length];
            ++length;
        }
    }
    label[length] = '\0';
    text(surface, (int32_t)x + 6, 18, label, foreground);
}

int lh_shell_refresh_taskbar(LhCompositor *compositor, LhShell *shell)
{
    LhSurface *surface;
    const LhCompositorWindow *focused;
    size_t app_count, available, slots_fit, slots, shown, i;
    uint32_t usable_width, button_width;
    uint32_t page_left, page_right;
    uint64_t signature;

    if (!compositor || !shell || !shell->taskbar_window ||
        !compositor->output.pixels) {
        errno = EINVAL;
        return -1;
    }
    focused = NULL;
    for (i = 0; i < compositor->window_count; ++i)
        if (compositor->windows[i].id == compositor->focused_id) {
            focused = &compositor->windows[i];
            break;
        }
    if (!focused || shell_window(shell, focused->id) || !focused->visible) {
        if (shell_focus_fallback(compositor, shell) != 0)
            return -1;
    }

    app_count = taskbar_application_count(compositor, shell);
    surface = lh_compositor_window_surface(compositor, shell->taskbar_window);
    if (!surface) {
        errno = ENOENT;
        return -1;
    }
    if (!app_count)
        shell->taskbar_first = 0;
    if (shell->taskbar_first >= app_count)
        shell->taskbar_first = app_count ? app_count - 1 : 0;

    signature = taskbar_hash_state(compositor, shell);
    if (shell->taskbar_signature_valid &&
        signature == shell->taskbar_signature)
        return 0;

    gradient(surface, (LhRect){0, 0, surface->width, surface->height},
             UINT32_C(0x002d4357), UINT32_C(0x000b1520));
    (void)lh_surface_fill(surface, (LhRect){0, 0, surface->width, 1},
                          UINT32_C(0x0096c7e0));
    gradient(surface, (LhRect){12, 7, 92, 30},
             UINT32_C(0x0068a7d0), UINT32_C(0x00264d6c));
    (void)lh_surface_fill(surface, (LhRect){12, 7, 92, 1},
                          UINT32_C(0x00d6f3ff));
    text(surface, 35, 18, "START", UINT32_C(0x00ffffff));

    usable_width = surface->width > 160 ? surface->width - 160 : 0;
    available = usable_width;
    slots_fit = (available + 4u) / 52u;
    slots = app_count < slots_fit ? app_count : slots_fit;
    if (slots > 0) {
        button_width = (usable_width - (uint32_t)(slots - 1) * 4u) /
                       (uint32_t)slots;
        if (button_width > 120u)
            button_width = 120u;
        shown = app_count - shell->taskbar_first;
        if (shown > slots)
            shown = slots;
        for (i = 0; i < shown; ++i) {
            const LhCompositorWindow *window =
                taskbar_application_at(compositor, shell,
                                       shell->taskbar_first + i);
            if (!window)
                break;
            taskbar_draw_button(surface,
                112u + (uint32_t)i * (button_width + 4u),
                button_width, window, compositor->focused_id);
        }
    } else {
        slots = 0;
        shown = 0;
        button_width = 0;
    }

    page_left = surface->width - 42u;
    page_right = surface->width - 22u;
    if (shell->taskbar_first > 0) {
        gradient(surface, (LhRect){(int32_t)page_left, 7, 16, 30},
                 UINT32_C(0x005b8199), UINT32_C(0x00243e52));
        text(surface, (int32_t)page_left + 5, 18, "P",
             UINT32_C(0x00ffffff));
    }
    if (shell->taskbar_first + shown < app_count) {
        gradient(surface, (LhRect){(int32_t)page_right, 7, 16, 30},
                 UINT32_C(0x005b8199), UINT32_C(0x00243e52));
        text(surface, (int32_t)page_right + 5, 18, "N",
             UINT32_C(0x00ffffff));
    }
    if (lh_compositor_window_damage(compositor, shell->taskbar_window,
            (LhRect){0, 0, surface->width, surface->height}) != 0)
        return -1;
    shell_raise_chrome(compositor, shell);
    shell->taskbar_signature = signature;
    shell->taskbar_signature_valid = 1;
    return 0;
}

int lh_shell_create(LhCompositor *compositor, LhShell *shell)
{
    uint32_t width, height;
    uint32_t top_height, task_height, side_width;
    uint32_t main_width, main_height;
    uint32_t side_height;
    int32_t main_x, main_y, side_x, side_y;
    LhSurface *surface;

    if (!compositor || !shell || !compositor->output.pixels)
        return -1;
    width = compositor->output.width;
    height = compositor->output.height;
    if (width < 320 || height < 240)
        return -1;
    memset(shell, 0, sizeof(*shell));

    if (lh_compositor_set_background_gradient(compositor,
            UINT32_C(0x003c6683), UINT32_C(0x000c1c2d)) != 0)
        return -1;

    top_height = 32;
    task_height = 44;
    side_width = width >= 720 ? 220 : width / 3;
    main_width = width * 2 / 3;
    if (main_width > width - 32)
        main_width = width - 32;
    main_height = height - top_height - task_height - 64;
    if (main_height < 120)
        main_height = height - top_height - task_height - 24;
    side_height = height - top_height - task_height - 24;
    main_x = (int32_t)((width - main_width) / 2);
    main_y = (int32_t)(top_height + 28);
    side_x = (int32_t)(width - side_width - 12);
    side_y = (int32_t)(top_height + 12);

    if (create_surface(compositor, 0, 0, width, top_height,
                       &shell->topbar_window, &surface) != 0)
        return -1;
    gradient(surface, (LhRect){0, 0, width, top_height},
             UINT32_C(0x004d83aa), UINT32_C(0x0013273b));
    (void)lh_surface_fill(surface, (LhRect){0, 0, width, 1},
                          UINT32_C(0x00c6e9fa));
    (void)lh_surface_fill(surface, (LhRect){0, 30, width, 2},
                          UINT32_C(0x002c5069));
    text(surface, 14, 12, "LONGHORN 4011", UINT32_C(0x00ffffff));
    text(surface, (int32_t)width - 52, 12, "PLEX", UINT32_C(0x00e2f4ff));
    if (lh_compositor_window_set_opacity(compositor,
            shell->topbar_window, 232) != 0 ||
        lh_compositor_window_set_backdrop_blur(compositor,
            shell->topbar_window, 5) != 0)
        return -1;
    (void)lh_compositor_window_damage(compositor, shell->topbar_window,
                                      (LhRect){0, 0, width, top_height});

    if (create_surface(compositor, 0, (int32_t)(height - task_height),
                       width, task_height, &shell->taskbar_window,
                       &surface) != 0)
        return -1;
    gradient(surface, (LhRect){0, 0, width, task_height},
             UINT32_C(0x002d4357), UINT32_C(0x000b1520));
    (void)lh_surface_fill(surface, (LhRect){0, 0, width, 1},
                          UINT32_C(0x0096c7e0));
    gradient(surface, (LhRect){12, 7, 92, 30},
             UINT32_C(0x0068a7d0), UINT32_C(0x00264d6c));
    (void)lh_surface_fill(surface, (LhRect){12, 7, 92, 1},
                          UINT32_C(0x00d6f3ff));
    text(surface, 35, 18, "START", UINT32_C(0x00ffffff));
    if (lh_compositor_window_set_opacity(compositor,
            shell->taskbar_window, 224) != 0 ||
        lh_compositor_window_set_backdrop_blur(compositor,
            shell->taskbar_window, 8) != 0)
        return -1;
    (void)lh_compositor_window_damage(compositor, shell->taskbar_window,
                                      (LhRect){0, 0, width, task_height});

    if (create_surface(compositor, side_x, side_y, side_width, side_height,
                       &shell->sidebar_window, &surface) != 0)
        return -1;
    gradient(surface, (LhRect){0, 0, side_width, side_height},
             UINT32_C(0x00e9f0f4), UINT32_C(0x0096a9b7));
    gradient(surface, (LhRect){0, 0, side_width, 28},
             UINT32_C(0x0078a9c9), UINT32_C(0x00334f65));
    text(surface, 12, 10, "PLEX SIDEBAR", UINT32_C(0x00ffffff));
    text(surface, 14, 52, "TASKS", UINT32_C(0x00243d50));
    (void)lh_surface_fill(surface, (LhRect){14, 66, side_width - 28, 1},
                          UINT32_C(0x007b929f));
    text(surface, 14, 84, "SYSTEM", UINT32_C(0x00243d50));
    text(surface, 14, 104, "LOCAL SESSION", UINT32_C(0x003c5668));
    text(surface, 14, 132, "DRM KMS", UINT32_C(0x003c5668));
    text(surface, 14, 160, "EVDEV INPUT", UINT32_C(0x003c5668));
    text(surface, 14, 188, "XRGB32 OUTPUT", UINT32_C(0x003c5668));
    if (lh_compositor_window_set_opacity(compositor,
            shell->sidebar_window, 216) != 0 ||
        lh_compositor_window_set_backdrop_blur(compositor,
            shell->sidebar_window, 10) != 0)
        return -1;
    (void)lh_compositor_window_damage(compositor, shell->sidebar_window,
                                      (LhRect){0, 0, side_width, side_height});

    if (create_surface(compositor, main_x, main_y, main_width, main_height,
                       &shell->main_window, &surface) != 0)
        return -1;
    gradient(surface, (LhRect){0, 0, main_width, main_height},
             UINT32_C(0x00f6f8fa), UINT32_C(0x00c8d2dc));
    gradient(surface, (LhRect){0, 0, main_width, 32},
             UINT32_C(0x008fc6e5), UINT32_C(0x002c5d82));
    (void)lh_surface_fill(surface, (LhRect){0, 0, main_width, 1},
                          UINT32_C(0x00e4f8ff));
    (void)lh_surface_fill(surface, (LhRect){0, 31, main_width, 1},
                          UINT32_C(0x00234662));
    text(surface, 14, 12, "LONGHORN 4011 PLEX DESKTOP",
         UINT32_C(0x00ffffff));
    text(surface, 28, 62, "NATIVE DESKTOP COMPOSITOR",
         UINT32_C(0x00243e52));
    text(surface, 28, 88, "LOCAL LINUX SESSION",
         UINT32_C(0x003e5b70));
    text(surface, 28, 132, "DRM KMS OUTPUT ACTIVE",
         UINT32_C(0x003e5b70));
    text(surface, 28, 156, "EVDEV INPUT READY",
         UINT32_C(0x003e5b70));
    text(surface, 28, 180, "SHARED MEMORY CLIENTS",
         UINT32_C(0x003e5b70));
    (void)lh_surface_fill(surface, (LhRect){28, 216, main_width - 56, 1},
                          UINT32_C(0x0093a6b3));
    text(surface, 28, 238, "SOURCE OWNED. MACHINE EXPOSED.",
         UINT32_C(0x003e5b70));
    (void)lh_compositor_window_damage(compositor, shell->main_window,
                                      (LhRect){0, 0, main_width, main_height});

    shell->launcher_x = 12;
    shell->launcher_width = 250;
    shell->launcher_height = 184;
    shell->launcher_y = (int32_t)(height - task_height - shell->launcher_height);
    if (create_surface(compositor, shell->launcher_x, shell->launcher_y,
                       shell->launcher_width, shell->launcher_height,
                       &shell->launcher_window, &surface) != 0)
        return -1;
    gradient(surface, (LhRect){0, 0, shell->launcher_width,
                               shell->launcher_height},
             UINT32_C(0x00e6edf2), UINT32_C(0x008ca1b0));
    gradient(surface, (LhRect){0, 0, shell->launcher_width, 30},
             UINT32_C(0x005b8fb1), UINT32_C(0x001d3a52));
    (void)lh_surface_fill(surface,
                          (LhRect){0, 29, shell->launcher_width, 1},
                          UINT32_C(0x00c9e8f6));
    text(surface, 12, 11, "START MENU", UINT32_C(0x00ffffff));
    text(surface, 16, 52, "RUN DEMO CLIENT", UINT32_C(0x00243d50));
    (void)lh_surface_fill(surface,
                          (LhRect){12, 78, shell->launcher_width - 24, 1},
                          UINT32_C(0x007b929f));
    text(surface, 16, 96, "CLOSE ACTIVE APP", UINT32_C(0x00243d50));
    (void)lh_surface_fill(surface,
                          (LhRect){12, 122, shell->launcher_width - 24, 1},
                          UINT32_C(0x007b929f));
    text(surface, 16, 144, "DISMISS MENU", UINT32_C(0x00243d50));
    if (lh_compositor_window_set_opacity(compositor,
            shell->launcher_window, 232) != 0 ||
        lh_compositor_window_set_backdrop_blur(compositor,
            shell->launcher_window, 8) != 0)
        return -1;
    (void)lh_compositor_window_damage(compositor, shell->launcher_window,
        (LhRect){0, 0, shell->launcher_width, shell->launcher_height});
    if (lh_compositor_window_set_visible(compositor,
                                         shell->launcher_window, 0) != 0)
        return -1;
    shell->launcher_visible = 0;

    (void)lh_compositor_focus(compositor, shell->main_window);
    shell->taskbar_signature_valid = 0;
    if (lh_shell_refresh_taskbar(compositor, shell) != 0)
        return -1;
    return 0;
}

int lh_shell_dismiss_launcher(LhCompositor *compositor, LhShell *shell)
{
    if (!compositor || !shell || !shell->launcher_window)
        return -1;
    if (shell->launcher_visible &&
        lh_compositor_window_set_visible(compositor,
                                         shell->launcher_window, 0) != 0)
        return -1;
    shell->launcher_visible = 0;
    return 0;
}

int lh_shell_pointer_action(LhCompositor *compositor, LhShell *shell,
                            int32_t x, int32_t y)
{
    int64_t taskbar_y;
    int64_t menu_right, menu_bottom;
    size_t app_count, available, slots_fit, slots, shown;
    uint32_t usable_width, button_width;

    if (!compositor || !shell || !shell->launcher_window)
        return LH_SHELL_ACTION_NONE;
    if (lh_shell_refresh_taskbar(compositor, shell) != 0)
        return LH_SHELL_ACTION_CONSUMED;
    shell_raise_chrome(compositor, shell);
    taskbar_y = (int64_t)compositor->output.height - 44;
    if (y >= taskbar_y + 7 && y < taskbar_y + 37) {
        LhSurface *taskbar = lh_compositor_window_surface(
            compositor, shell->taskbar_window);
        app_count = taskbar_application_count(compositor, shell);
        usable_width = taskbar && taskbar->width > 160
            ? taskbar->width - 160 : 0;
        available = usable_width;
        slots_fit = (available + 4u) / 52u;
        slots = app_count < slots_fit ? app_count : slots_fit;
        if (slots) {
            shown = app_count - shell->taskbar_first;
            if (shown > slots)
                shown = slots;
            button_width = (usable_width - (uint32_t)(slots - 1) * 4u) /
                           (uint32_t)slots;
            if (button_width > 120u)
                button_width = 120u;
            if (x >= (int32_t)(compositor->output.width - 42u) &&
                x < (int32_t)(compositor->output.width - 26u)) {
                if (shell->taskbar_first > 0) {
                    shell->taskbar_first =
                        shell->taskbar_first > slots
                            ? shell->taskbar_first - slots : 0;
                    shell->taskbar_signature_valid = 0;
                    (void)lh_shell_refresh_taskbar(compositor, shell);
                }
                return LH_SHELL_ACTION_CONSUMED;
            }
            if (x >= (int32_t)(compositor->output.width - 22u) &&
                x < (int32_t)(compositor->output.width - 6u)) {
                if (shell->taskbar_first + shown < app_count) {
                    shell->taskbar_first += slots;
                    shell->taskbar_signature_valid = 0;
                    (void)lh_shell_refresh_taskbar(compositor, shell);
                }
                return LH_SHELL_ACTION_CONSUMED;
            }
            if (x >= 112) {
                uint32_t offset = (uint32_t)x - 112u;
                size_t slot = offset / (button_width + 4u);
                uint32_t within = offset % (button_width + 4u);
                if (slot < shown && within < button_width) {
                    const LhCompositorWindow *window =
                        taskbar_application_at(compositor, shell,
                            shell->taskbar_first + slot);
                    if (window) {
                        uint32_t id = window->id;
                        unsigned int visible = window->visible;
                        if (visible && compositor->focused_id == id) {
                            if (lh_compositor_window_set_visible(
                                    compositor, id, 0) != 0)
                                return LH_SHELL_ACTION_CONSUMED;
                            (void)shell_focus_fallback(compositor, shell);
                        } else {
                            if (!visible &&
                                lh_compositor_window_set_visible(
                                    compositor, id, 1) != 0)
                                return LH_SHELL_ACTION_CONSUMED;
                            if (lh_compositor_focus(compositor, id) != 0)
                                return LH_SHELL_ACTION_CONSUMED;
                        }
                        shell->taskbar_signature_valid = 0;
                        (void)lh_shell_refresh_taskbar(compositor, shell);
                    }
                    return LH_SHELL_ACTION_CONSUMED;
                }
            }
        }
        if (x >= 12 && x < 104) {
            if (shell->launcher_visible) {
            (void)lh_shell_dismiss_launcher(compositor, shell);
        } else {
            if (lh_compositor_window_set_visible(compositor,
                    shell->launcher_window, 1) != 0)
                return LH_SHELL_ACTION_CONSUMED;
            (void)lh_compositor_window_raise(compositor,
                                             shell->launcher_window);
            shell->launcher_visible = 1;
            }
            return LH_SHELL_ACTION_CONSUMED;
        }
    }
    if (!shell->launcher_visible)
        return LH_SHELL_ACTION_NONE;

    menu_right = (int64_t)shell->launcher_x + shell->launcher_width;
    menu_bottom = (int64_t)shell->launcher_y + shell->launcher_height;
    if (x >= shell->launcher_x && (int64_t)x < menu_right &&
        y >= shell->launcher_y && (int64_t)y < menu_bottom) {
        if (y >= shell->launcher_y + 40 && y < shell->launcher_y + 78) {
            (void)lh_shell_dismiss_launcher(compositor, shell);
            return LH_SHELL_ACTION_LAUNCH_DEMO;
        }
        if (y >= shell->launcher_y + 86 && y < shell->launcher_y + 122) {
            (void)lh_shell_dismiss_launcher(compositor, shell);
            return LH_SHELL_ACTION_CLOSE_FOCUSED;
        }
        if (y >= shell->launcher_y + 134 && y < shell->launcher_y + 172) {
            (void)lh_shell_dismiss_launcher(compositor, shell);
            return LH_SHELL_ACTION_CONSUMED;
        }
        return LH_SHELL_ACTION_CONSUMED;
    }
    (void)lh_shell_dismiss_launcher(compositor, shell);
    return LH_SHELL_ACTION_NONE;
}

int lh_shell_self_test(void)
{
    LhCompositor compositor;
    LhShell shell;
    int result = 1;
    int32_t x, y;
    uint32_t width, height;

    memset(&compositor, 0, sizeof(compositor));
    if (lh_compositor_init(&compositor, 640, 480,
                           UINT32_C(0x00000000)) != 0)
        goto done;
    if (lh_shell_create(&compositor, &shell) != 0 ||
        compositor.window_count != 5 ||
        compositor.focused_id != shell.main_window)
        goto done;
    if (lh_compositor_window_get_geometry(&compositor, shell.topbar_window,
                                          &x, &y, &width, &height) != 0 ||
        x != 0 || y != 0 || width != 640 || height != 32)
        goto done;
    if (lh_compositor_hit_test(&compositor, 2, 2) != shell.topbar_window ||
        lh_compositor_hit_test(&compositor, 620, 100) !=
            shell.sidebar_window ||
        lh_compositor_hit_test(&compositor, 320, 240) != shell.main_window ||
        lh_compositor_hit_test(&compositor, 320, 470) !=
            shell.taskbar_window)
        goto done;
    {
        int32_t launcher_y, taskbar_y;
        uint32_t launcher_height, taskbar_height;

        if (lh_compositor_window_get_geometry(
                &compositor, shell.launcher_window, NULL, &launcher_y,
                NULL, &launcher_height) != 0 ||
            lh_compositor_window_get_geometry(
                &compositor, shell.taskbar_window, NULL, &taskbar_y,
                NULL, &taskbar_height) != 0 ||
            (int64_t)launcher_y + launcher_height != taskbar_y ||
            taskbar_height != 44)
            goto done;
    }
    if (lh_compositor_compose(&compositor) < 1 ||
        compositor.output.pixels[0] == UINT32_C(0x00000000))
        goto done;
    if (lh_shell_pointer_action(&compositor, &shell, 20, 450) !=
            LH_SHELL_ACTION_CONSUMED ||
        !shell.launcher_visible)
        goto done;
    if (lh_shell_pointer_action(&compositor, &shell, 20,
                                shell.launcher_y + 56) !=
            LH_SHELL_ACTION_LAUNCH_DEMO ||
        shell.launcher_visible)
        goto done;
    if (lh_shell_pointer_action(&compositor, &shell, 20, 450) !=
            LH_SHELL_ACTION_CONSUMED ||
        !shell.launcher_visible ||
        lh_shell_pointer_action(&compositor, &shell, 20,
                                shell.launcher_y + 104) !=
            LH_SHELL_ACTION_CLOSE_FOCUSED ||
        shell.launcher_visible)
        goto done;
    if (lh_shell_pointer_action(&compositor, &shell, 20, 450) !=
            LH_SHELL_ACTION_CONSUMED ||
        !shell.launcher_visible ||
        lh_shell_pointer_action(&compositor, &shell, 20,
                                shell.launcher_y + 152) !=
            LH_SHELL_ACTION_CONSUMED ||
        shell.launcher_visible)
        goto done;
    if (lh_shell_pointer_action(&compositor, &shell, 20, 450) !=
            LH_SHELL_ACTION_CONSUMED ||
        !shell.launcher_visible ||
        lh_shell_dismiss_launcher(&compositor, &shell) != 0 ||
        shell.launcher_visible)
        goto done;

    {
        uint32_t first_id, second_id;
        uint32_t taskbar_y = compositor.output.height - 44 + 20;

        if (lh_compositor_window_create(&compositor, 140, 120, 80, 60,
                                        &first_id) != 0 ||
            lh_compositor_window_set_title(&compositor, first_id,
                                           "FIRST APP") != 0 ||
            lh_compositor_window_create(&compositor, 280, 120, 80, 60,
                                        &second_id) != 0 ||
            lh_compositor_window_set_title(&compositor, second_id,
                                           "SECOND APP") != 0 ||
            lh_compositor_focus(&compositor, first_id) != 0)
            goto done;

        if (lh_shell_pointer_action(&compositor, &shell, 116,
                                    (int32_t)taskbar_y) !=
                LH_SHELL_ACTION_CONSUMED ||
            compositor.windows[0].id == 0 ||
            lh_compositor_window_get_geometry(&compositor, first_id,
                                               NULL, NULL, NULL, NULL) != 0)
            goto done;
        {
            size_t i;
            unsigned int visible = 1;
            for (i = 0; i < compositor.window_count; ++i)
                if (compositor.windows[i].id == first_id)
                    visible = compositor.windows[i].visible;
            if (visible || compositor.focused_id != second_id)
                goto done;
        }
        if (lh_shell_pointer_action(&compositor, &shell, 116,
                                    (int32_t)taskbar_y) !=
                LH_SHELL_ACTION_CONSUMED ||
            compositor.focused_id != first_id)
            goto done;
        if (lh_shell_pointer_action(&compositor, &shell, 240,
                                    (int32_t)taskbar_y) !=
                LH_SHELL_ACTION_CONSUMED ||
            compositor.focused_id != second_id)
            goto done;
        if (lh_shell_pointer_action(&compositor, &shell, 240,
                                    (int32_t)taskbar_y) !=
                LH_SHELL_ACTION_CONSUMED ||
            compositor.focused_id != first_id)
            goto done;

        {
            uint32_t extra_ids[9];
            size_t i;

            for (i = 0; i < sizeof(extra_ids) / sizeof(extra_ids[0]); ++i) {
                if (lh_compositor_window_create(
                        &compositor, 120 + (int32_t)(i % 3) * 44,
                        100 + (int32_t)(i % 2) * 36, 80, 60,
                        &extra_ids[i]) != 0)
                    goto done;
            }
            if (lh_shell_pointer_action(&compositor, &shell, 626,
                                        (int32_t)taskbar_y) !=
                    LH_SHELL_ACTION_CONSUMED ||
                shell.taskbar_first != 9)
                goto done;
            if (lh_shell_pointer_action(&compositor, &shell, 116,
                                        (int32_t)taskbar_y) !=
                    LH_SHELL_ACTION_CONSUMED ||
                compositor.focused_id != extra_ids[7])
                goto done;
            if (lh_shell_pointer_action(&compositor, &shell, 626,
                                        (int32_t)taskbar_y) !=
                    LH_SHELL_ACTION_CONSUMED ||
                shell.taskbar_first != 9)
                goto done;
            if (lh_shell_pointer_action(&compositor, &shell, 606,
                                        (int32_t)taskbar_y) !=
                    LH_SHELL_ACTION_CONSUMED ||
                shell.taskbar_first != 0)
                goto done;
            if (lh_shell_pointer_action(&compositor, &shell, 166,
                                        (int32_t)taskbar_y) !=
                    LH_SHELL_ACTION_CONSUMED ||
                compositor.focused_id != second_id)
                goto done;
            if (lh_shell_pointer_action(&compositor, &shell, 606,
                                        (int32_t)taskbar_y) !=
                    LH_SHELL_ACTION_CONSUMED ||
                shell.taskbar_first != 0)
                goto done;
        }
    }
    result = 0;

done:
    lh_compositor_destroy(&compositor);
    return result;
}
