/* d3d9_backend.h - D3D9 hardware backend (dynamically loaded, like MILRender.dll). */
#ifndef LH_D3D9_BACKEND_H
#define LH_D3D9_BACKEND_H

#include <windows.h>
#include "compositor.h"

int  d3d9_backend_init(HWND hwnd, int w, int h, int vsync); /* 0 = unavailable */
void d3d9_backend_shutdown(void);
int  d3d9_backend_resize(int w, int h);
int  d3d9_backend_set_vsync(int vsync);
int  d3d9_backend_get_vsync(void);
/* returns 1 if presented, 0 if frame skipped (device lost), -1 if backend died */
int  d3d9_backend_draw(const LhLayer *layers, int n, int w, int h, unsigned long bg);
const char *d3d9_backend_status(void);

#endif
