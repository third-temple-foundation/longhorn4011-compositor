#ifndef LH_SHELL_H
#define LH_SHELL_H

#include "lh_compositor.h"

typedef struct LhShell {
    uint32_t topbar_window;
    uint32_t taskbar_window;
    uint32_t sidebar_window;
    uint32_t main_window;
} LhShell;

int lh_shell_create(LhCompositor *compositor, LhShell *shell);
int lh_shell_self_test(void);

#endif
