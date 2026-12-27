/* d3d9_backend.c - textured-quad D3D9 renderer modeled on DCE.DLL's quad loop.
 * d3d9.dll is loaded with LoadLibraryA/GetProcAddress, SDK version 31 (0x1F).
 * Supports uncapped 240+ FPS (INTERVAL_IMMEDIATE) and VSync toggle (INTERVAL_ONE). */
#include "d3d9_backend.h"
#include "d3d9_min.h"
#include "plex_theme.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define TEX_CACHE 80

typedef struct TexEntry {
    uint32_t key;
    uint32_t gen;
    UINT     tw, th;
    int      w, h;
    int      seen;
    LH_IDirect3DTexture9 *tex;
} TexEntry;

static HMODULE g_dll;
static LH_IDirect3D9 *g_d3d;
static LH_IDirect3DDevice9 *g_dev;
static LH_D3DPRESENT_PARAMETERS g_pp;
static HWND g_hwnd;
static TexEntry g_cache[TEX_CACHE];
static char g_status[96] = "D3D9 not initialized";
static int g_lost;
static int g_vsync;
static int g_w, g_h;

static void release_textures(void)
{
    int i;
    for (i = 0; i < TEX_CACHE; i++) {
        if (g_cache[i].tex) g_cache[i].tex->lpVtbl->Release(g_cache[i].tex);
        memset(&g_cache[i], 0, sizeof(g_cache[i]));
    }
}

static void fill_pp(int w, int h)
{
    g_w = w; g_h = h;
    memset(&g_pp, 0, sizeof(g_pp));
    g_pp.BackBufferWidth = (UINT)w;
    g_pp.BackBufferHeight = (UINT)h;
    g_pp.BackBufferFormat = LH_D3DFMT_X8R8G8B8;
    g_pp.BackBufferCount = 1;
    g_pp.SwapEffect = LH_D3DSWAPEFFECT_DISCARD;
    g_pp.hDeviceWindow = g_hwnd;
    g_pp.Windowed = TRUE;
    g_pp.PresentationInterval = g_vsync ? LH_D3DPRESENT_INTERVAL_ONE : LH_D3DPRESENT_INTERVAL_IMMEDIATE;
}

static void set_states(void)
{
    const LH_IDirect3DDevice9Vtbl *v = g_dev->lpVtbl;
    v->SetFVF(g_dev, LH_D3DFVF_TLVERTEX);
    v->SetRenderState(g_dev, LH_D3DRS_ZENABLE, LH_D3DZB_FALSE);
    v->SetRenderState(g_dev, LH_D3DRS_LIGHTING, FALSE);
    v->SetRenderState(g_dev, LH_D3DRS_CULLMODE, LH_D3DCULL_NONE);
    v->SetRenderState(g_dev, LH_D3DRS_ALPHABLENDENABLE, TRUE);
    v->SetRenderState(g_dev, LH_D3DRS_SRCBLEND, LH_D3DBLEND_SRCALPHA);
    v->SetRenderState(g_dev, LH_D3DRS_DESTBLEND, LH_D3DBLEND_INVSRCALPHA);
    v->SetTextureStageState(g_dev, 0, LH_D3DTSS_COLOROP, LH_D3DTOP_MODULATE);
    v->SetTextureStageState(g_dev, 0, LH_D3DTSS_COLORARG1, LH_D3DTA_TEXTURE);
    v->SetTextureStageState(g_dev, 0, LH_D3DTSS_COLORARG2, LH_D3DTA_DIFFUSE);
    v->SetTextureStageState(g_dev, 0, LH_D3DTSS_ALPHAOP, LH_D3DTOP_MODULATE);
    v->SetTextureStageState(g_dev, 0, LH_D3DTSS_ALPHAARG1, LH_D3DTA_TEXTURE);
    v->SetTextureStageState(g_dev, 0, LH_D3DTSS_ALPHAARG2, LH_D3DTA_DIFFUSE);
    v->SetSamplerState(g_dev, 0, LH_D3DSAMP_MINFILTER, LH_D3DTEXF_POINT);
    v->SetSamplerState(g_dev, 0, LH_D3DSAMP_MAGFILTER, LH_D3DTEXF_POINT);
}

int d3d9_backend_init(HWND hwnd, int w, int h, int vsync)
{
    LH_Direct3DCreate9_t create;
    HRESULT hr;
    UINT sdk = LH_D3D_SDK_VERSION_4011;

    g_hwnd = hwnd;
    g_vsync = vsync ? 1 : 0;
    if (!g_dll) g_dll = LoadLibraryA("d3d9.dll");
    if (!g_dll) { strcpy(g_status, "d3d9.dll not found"); return 0; }
    create = (LH_Direct3DCreate9_t)(void *)GetProcAddress(g_dll, "Direct3DCreate9");
    if (!create) { strcpy(g_status, "Direct3DCreate9 missing"); return 0; }

    g_d3d = create(sdk);
    if (!g_d3d) { sdk = LH_D3D_SDK_VERSION_MODERN; g_d3d = create(sdk); }
    if (!g_d3d) { strcpy(g_status, "Direct3DCreate9 failed"); return 0; }

    fill_pp(w, h);
    hr = g_d3d->lpVtbl->CreateDevice(g_d3d, LH_D3DADAPTER_DEFAULT, LH_D3DDEVTYPE_HAL, hwnd,
                                     LH_D3DCREATE_HARDWARE_VERTEXPROCESSING, &g_pp, &g_dev);
    if (FAILED(hr))
        hr = g_d3d->lpVtbl->CreateDevice(g_d3d, LH_D3DADAPTER_DEFAULT, LH_D3DDEVTYPE_HAL, hwnd,
                                         LH_D3DCREATE_SOFTWARE_VERTEXPROCESSING, &g_pp, &g_dev);
    if (FAILED(hr))
        hr = g_d3d->lpVtbl->CreateDevice(g_d3d, LH_D3DADAPTER_DEFAULT, LH_D3DDEVTYPE_REF, hwnd,
                                         LH_D3DCREATE_SOFTWARE_VERTEXPROCESSING, &g_pp, &g_dev);
    if (FAILED(hr) || !g_dev) {
        g_d3d->lpVtbl->Release(g_d3d);
        g_d3d = NULL;
        sprintf(g_status, "CreateDevice failed 0x%08lX", (unsigned long)hr);
        return 0;
    }
    set_states();
    sprintf(g_status, "D3D9 device ok (SDK %u)", (unsigned)sdk);
    g_lost = 0;
    return 1;
}

void d3d9_backend_shutdown(void)
{
    release_textures();
    if (g_dev) { g_dev->lpVtbl->Release(g_dev); g_dev = NULL; }
    if (g_d3d) { g_d3d->lpVtbl->Release(g_d3d); g_d3d = NULL; }
    if (g_dll) { FreeLibrary(g_dll); g_dll = NULL; }
}

int d3d9_backend_resize(int w, int h)
{
    HRESULT hr;
    if (!g_dev || w <= 0 || h <= 0) return 0;
    fill_pp(w, h);
    hr = g_dev->lpVtbl->Reset(g_dev, &g_pp);
    if (FAILED(hr)) { g_lost = 1; return 0; }
    set_states();
    g_lost = 0;
    return 1;
}

int d3d9_backend_set_vsync(int vsync)
{
    g_vsync = vsync ? 1 : 0;
    if (!g_dev) return 1;
    return d3d9_backend_resize(g_w, g_h);
}

int d3d9_backend_get_vsync(void) { return g_vsync; }

static TexEntry *get_texture(const LhLayer *L)
{
    int i, free_i = -1, oldest = 0;
    TexEntry *e = NULL;
    for (i = 0; i < TEX_CACHE; i++) {
        if (g_cache[i].tex && g_cache[i].key == L->key) { e = &g_cache[i]; break; }
        if (!g_cache[i].tex && free_i < 0) free_i = i;
        if (!g_cache[i].seen) oldest = i;
    }
    if (!e) {
        if (free_i < 0) {
            free_i = oldest;
            if (g_cache[free_i].tex) g_cache[free_i].tex->lpVtbl->Release(g_cache[free_i].tex);
            memset(&g_cache[free_i], 0, sizeof(g_cache[free_i]));
        }
        e = &g_cache[free_i];
        e->key = L->key;
        e->gen = L->gen - 1;
    }
    if (e->tex && (e->w != L->w || e->h != L->h)) {
        e->tex->lpVtbl->Release(e->tex);
        e->tex = NULL;
    }
    if (!e->tex) {
        HRESULT hr = g_dev->lpVtbl->CreateTexture(g_dev, (UINT)L->w, (UINT)L->h, 1, 0,
                        LH_D3DFMT_A8R8G8B8, LH_D3DPOOL_MANAGED, &e->tex, NULL);
        if (FAILED(hr) || !e->tex) { e->tex = NULL; return NULL; }
        e->w = L->w; e->h = L->h;
        e->tw = (UINT)L->w; e->th = (UINT)L->h;
        e->gen = L->gen - 1;
    }
    e->seen = 1;
    if (e->gen != L->gen) {
        LH_D3DLOCKED_RECT lr;
        if (SUCCEEDED(e->tex->lpVtbl->LockRect(e->tex, 0, &lr, NULL, 0))) {
            int y;
            for (y = 0; y < L->h; y++)
                memcpy((char *)lr.pBits + (size_t)y * (size_t)lr.Pitch, L->px + y * L->w, (size_t)L->w * 4);
            e->tex->lpVtbl->UnlockRect(e->tex, 0);
            e->gen = L->gen;
        }
    }
    return e;
}

static void draw_quad(TexEntry *e, const LhLayer *L)
{
    LH_Vertex v[4];
    float sc = (L->scale > 0.05f) ? L->scale : 1.0f;
    float tilt = L->tilt_x;
    float cx = (float)L->x + (float)L->w * 0.5f;
    float cy = (float)L->y + (float)L->h * 0.5f;
    float hw = (float)L->w * 0.5f * sc;
    float hh = (float)L->h * 0.5f * sc;
    float x0 = cx - hw - 0.5f, y0 = cy - hh - 0.5f;
    float x1 = cx + hw - 0.5f, y1 = cy + hh - 0.5f;
    float u1 = (float)L->w / (float)e->tw, v1 = (float)L->h / (float)e->th;
    DWORD col = ((DWORD)(L->alpha & 255) << 24) | 0x00FFFFFFu;
    int smooth = (sc < 0.999f || sc > 1.001f || tilt > 0.05f || tilt < -0.05f);
    int i;
    if (tilt > 6.0f) tilt = 6.0f;
    if (tilt < -6.0f) tilt = -6.0f;
    /* Subtle DCE/UXDESK perspective foreshortening when dragging horizontally */
    v[0].x = x0; v[0].y = y0 + tilt; v[0].u = 0;  v[0].v = 0;
    v[1].x = x1; v[1].y = y0 - tilt; v[1].u = u1; v[1].v = 0;
    v[2].x = x0; v[2].y = y1 - tilt; v[2].u = 0;  v[2].v = v1;
    v[3].x = x1; v[3].y = y1 + tilt; v[3].u = u1; v[3].v = v1;
    for (i = 0; i < 4; i++) { v[i].z = 0.0f; v[i].rhw = 1.0f; v[i].color = col; }
    g_dev->lpVtbl->SetSamplerState(g_dev, 0, LH_D3DSAMP_MINFILTER, smooth ? LH_D3DTEXF_LINEAR : LH_D3DTEXF_POINT);
    g_dev->lpVtbl->SetSamplerState(g_dev, 0, LH_D3DSAMP_MAGFILTER, smooth ? LH_D3DTEXF_LINEAR : LH_D3DTEXF_POINT);
    g_dev->lpVtbl->SetTexture(g_dev, 0, e->tex);
    g_dev->lpVtbl->DrawPrimitiveUP(g_dev, LH_D3DPT_TRIANGLESTRIP, 2, v, sizeof(LH_Vertex));
}

int d3d9_backend_draw(const LhLayer *layers, int n, int w, int h, unsigned long bg)
{
    const LH_IDirect3DDevice9Vtbl *v;
    HRESULT hr;
    int i;
    (void)w; (void)h;
    if (!g_dev) return -1;
    v = g_dev->lpVtbl;

    hr = v->TestCooperativeLevel(g_dev);
    if (hr == LH_D3DERR_DEVICELOST) { g_lost = 1; return 0; }
    if (hr == LH_D3DERR_DEVICENOTRESET || g_lost) {
        if (FAILED(v->Reset(g_dev, &g_pp))) return 0;
        set_states();
        g_lost = 0;
    }

    for (i = 0; i < TEX_CACHE; i++) g_cache[i].seen = 0;

    v->Clear(g_dev, 0, NULL, LH_D3DCLEAR_TARGET, 0xFF000000u | (DWORD)bg, 1.0f, 0);
    if (FAILED(v->BeginScene(g_dev))) return 0;
    for (i = 0; i < n; i++) {
        TexEntry *e;
        if (!layers[i].px || layers[i].w <= 0 || layers[i].h <= 0) continue;
        e = get_texture(&layers[i]);
        if (e) draw_quad(e, &layers[i]);
    }
    v->SetTexture(g_dev, 0, NULL);
    v->EndScene(g_dev);
    hr = v->Present(g_dev, NULL, NULL, NULL, NULL);
    if (hr == LH_D3DERR_DEVICELOST) g_lost = 1;
    return 1;
}

const char *d3d9_backend_status(void) { return g_status; }
