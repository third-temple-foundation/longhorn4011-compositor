/* gdi_backend.h - MILRender-style software backend: top-down 32-bpp DIB + BitBlt */
#ifndef LH_GDI_BACKEND_H
#define LH_GDI_BACKEND_H

#include <windows.h>
#include "compositor.h"

int  gdi_backend_init(HWND hwnd, int w, int h);
void gdi_backend_shutdown(void);
int  gdi_backend_resize(int w, int h);
int  gdi_backend_draw(const LhLayer *layers, int n, int w, int h, unsigned long bg);

#endif
