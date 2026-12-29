#ifndef LH_SHELL_H
#define LH_SHELL_H

#include "lh_compositor.h"

#define LH_SHELL_ACTION_NONE 0
#define LH_SHELL_ACTION_CONSUMED 1
#define LH_SHELL_ACTION_CLOSE_FOCUSED 2
#define LH_SHELL_ACTION_LAUNCH_DEMO 3

typedef struct LhShell {
    uint32_t topbar_window;
    uint32_t taskbar_window;
    uint32_t sidebar_window;
    uint32_t main_window;
    uint32_t launcher_window;
    int32_t launcher_x;
    int32_t launcher_y;
    uint32_t launcher_width;
    uint32_t launcher_height;
    unsigned int launcher_visible;
    size_t taskbar_first;
    uint64_t taskbar_signature;
    unsigned int taskbar_signature_valid;
} LhShell;

int lh_shell_create(LhCompositor *compositor, LhShell *shell);
int lh_shell_dismiss_launcher(LhCompositor *compositor, LhShell *shell);
int lh_shell_refresh_taskbar(LhCompositor *compositor, LhShell *shell);
int lh_shell_pointer_action(LhCompositor *compositor, LhShell *shell,
                            int32_t x, int32_t y);
int lh_shell_self_test(void);

#endif
