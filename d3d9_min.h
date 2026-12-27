/* d3d9_min.h - minimal self-contained Direct3D 9 COM declarations.
 *
 * MILRender.dll loads d3d9.dll dynamically (LoadLibrary + GetProcAddress
 * "Direct3DCreate9"); this header does the same so neither the DirectX SDK
 * nor d3d9.lib is needed, and the PE has no static d3d9.dll import.
 *
 * Vtable slot indices were checked against mingw-w64's <d3d9.h>
 * (DECLARE_INTERFACE_ method order). Only the slots used here are typed;
 * unused slots are void* placeholders so every offset stays exact.
 *
 *   IDirect3D9::CreateDevice          16
 *   IDirect3DDevice9::Release          2
 *   IDirect3DDevice9::TestCooperativeLevel 3
 *   IDirect3DDevice9::Reset           16
 *   IDirect3DDevice9::Present         17
 *   IDirect3DDevice9::CreateTexture   23
 *   IDirect3DDevice9::BeginScene      41
 *   IDirect3DDevice9::EndScene        42
 *   IDirect3DDevice9::Clear           43
 *   IDirect3DDevice9::SetRenderState  57
 *   IDirect3DDevice9::SetTexture      65
 *   IDirect3DDevice9::SetTextureStageState 67
 *   IDirect3DDevice9::SetSamplerState 69
 *   IDirect3DDevice9::DrawPrimitiveUP 83
 *   IDirect3DDevice9::SetFVF          89
 *   IDirect3DTexture9::Release         2
 *   IDirect3DTexture9::LockRect       19
 *   IDirect3DTexture9::UnlockRect     20
 */
#ifndef LH_D3D9_MIN_H
#define LH_D3D9_MIN_H

#include <windows.h>

/* Longhorn 4011 passes 0x1F to Direct3DCreate9 (modern SDKs use 32). */
#define LH_D3D_SDK_VERSION_4011 31
#define LH_D3D_SDK_VERSION_MODERN 32

typedef DWORD LH_D3DFORMAT;

#define LH_D3DFMT_A8R8G8B8              21
#define LH_D3DFMT_X8R8G8B8              22
#define LH_D3DDEVTYPE_HAL               1
#define LH_D3DDEVTYPE_REF               2
#define LH_D3DADAPTER_DEFAULT           0
#define LH_D3DSWAPEFFECT_DISCARD        1
#define LH_D3DCREATE_SOFTWARE_VERTEXPROCESSING 0x00000020L
#define LH_D3DCREATE_HARDWARE_VERTEXPROCESSING 0x00000040L
#define LH_D3DPOOL_DEFAULT              0
#define LH_D3DPOOL_MANAGED              1
#define LH_D3DPT_TRIANGLESTRIP          5
#define LH_D3DFVF_XYZRHW                0x0004
#define LH_D3DFVF_DIFFUSE               0x0040
#define LH_D3DFVF_TEX1                  0x0100
#define LH_D3DFVF_TLVERTEX (LH_D3DFVF_XYZRHW | LH_D3DFVF_DIFFUSE | LH_D3DFVF_TEX1)
#define LH_D3DRS_ZENABLE                7
#define LH_D3DRS_SRCBLEND               19
#define LH_D3DRS_DESTBLEND              20
#define LH_D3DRS_CULLMODE               22
#define LH_D3DRS_ALPHABLENDENABLE       27
#define LH_D3DRS_LIGHTING               137
#define LH_D3DZB_FALSE                  0
#define LH_D3DCULL_NONE                 1
#define LH_D3DBLEND_SRCALPHA            5
#define LH_D3DBLEND_INVSRCALPHA         6
#define LH_D3DTSS_COLOROP               1
#define LH_D3DTSS_COLORARG1             2
#define LH_D3DTSS_COLORARG2             3
#define LH_D3DTSS_ALPHAOP               4
#define LH_D3DTSS_ALPHAARG1             5
#define LH_D3DTSS_ALPHAARG2             6
#define LH_D3DTOP_MODULATE              4
#define LH_D3DTA_DIFFUSE                0
#define LH_D3DTA_TEXTURE                2
#define LH_D3DSAMP_MAGFILTER            5
#define LH_D3DSAMP_MINFILTER            6
#define LH_D3DTEXF_POINT                1
#define LH_D3DTEXF_LINEAR               2
#define LH_D3DCLEAR_TARGET              0x00000001L
#define LH_D3DPRESENT_INTERVAL_ONE       0x00000001L
#define LH_D3DPRESENT_INTERVAL_IMMEDIATE 0x80000000L
#define LH_D3DERR_DEVICELOST            ((HRESULT)0x88760868L)
#define LH_D3DERR_DEVICENOTRESET        ((HRESULT)0x88760869L)

typedef struct LH_D3DPRESENT_PARAMETERS {
    UINT         BackBufferWidth;
    UINT         BackBufferHeight;
    LH_D3DFORMAT BackBufferFormat;
    UINT         BackBufferCount;
    DWORD        MultiSampleType;
    DWORD        MultiSampleQuality;
    DWORD        SwapEffect;
    HWND         hDeviceWindow;
    BOOL         Windowed;
    BOOL         EnableAutoDepthStencil;
    LH_D3DFORMAT AutoDepthStencilFormat;
    DWORD        Flags;
    UINT         FullScreen_RefreshRateInHz;
    UINT         PresentationInterval;
} LH_D3DPRESENT_PARAMETERS;

typedef struct LH_D3DLOCKED_RECT {
    INT   Pitch;
    void *pBits;
} LH_D3DLOCKED_RECT;

/* pre-transformed vertex: D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1 */
typedef struct LH_Vertex {
    float x, y, z, rhw;
    DWORD color;
    float u, v;
} LH_Vertex;

typedef struct LH_IDirect3D9       LH_IDirect3D9;
typedef struct LH_IDirect3DDevice9  LH_IDirect3DDevice9;
typedef struct LH_IDirect3DTexture9 LH_IDirect3DTexture9;

typedef LH_IDirect3D9 *(WINAPI *LH_Direct3DCreate9_t)(UINT sdk_version);

/* ---- IDirect3D9 : slots 0..16 ---- */
typedef struct LH_IDirect3D9Vtbl {
    void *QueryInterface;          /* 0 */
    void *AddRef;                  /* 1 */
    ULONG (STDMETHODCALLTYPE *Release)(LH_IDirect3D9 *self); /* 2 */
    void *slot3, *slot4, *slot5, *slot6, *slot7, *slot8, *slot9;   /* 3..9 */
    void *slot10, *slot11, *slot12, *slot13, *slot14, *slot15;     /* 10..15 */
    HRESULT (STDMETHODCALLTYPE *CreateDevice)(LH_IDirect3D9 *self, UINT adapter, DWORD devtype,
        HWND focus, DWORD behavior, LH_D3DPRESENT_PARAMETERS *pp, LH_IDirect3DDevice9 **out); /* 16 */
} LH_IDirect3D9Vtbl;
struct LH_IDirect3D9 { const LH_IDirect3D9Vtbl *lpVtbl; };

/* ---- IDirect3DDevice9 : slots 0..89 ---- */
typedef struct LH_IDirect3DDevice9Vtbl {
    void *QueryInterface;          /* 0 */
    void *AddRef;                  /* 1 */
    ULONG (STDMETHODCALLTYPE *Release)(LH_IDirect3DDevice9 *self); /* 2 */
    HRESULT (STDMETHODCALLTYPE *TestCooperativeLevel)(LH_IDirect3DDevice9 *self); /* 3 */
    void *slot4, *slot5, *slot6, *slot7, *slot8, *slot9;           /* 4..9 */
    void *slot10, *slot11, *slot12, *slot13, *slot14, *slot15;     /* 10..15 */
    HRESULT (STDMETHODCALLTYPE *Reset)(LH_IDirect3DDevice9 *self, LH_D3DPRESENT_PARAMETERS *pp); /* 16 */
    HRESULT (STDMETHODCALLTYPE *Present)(LH_IDirect3DDevice9 *self, const RECT *src, const RECT *dst,
                                         HWND dstwnd, const RGNDATA *dirty); /* 17 */
    void *slot18, *slot19;                                         /* 18..19 */
    void *slot20, *slot21, *slot22;                                /* 20..22 */
    HRESULT (STDMETHODCALLTYPE *CreateTexture)(LH_IDirect3DDevice9 *self, UINT w, UINT h, UINT levels,
        DWORD usage, LH_D3DFORMAT fmt, DWORD pool, LH_IDirect3DTexture9 **out, HANDLE *shared); /* 23 */
    void *slot24, *slot25, *slot26, *slot27, *slot28, *slot29;     /* 24..29 */
    void *slot30, *slot31, *slot32, *slot33, *slot34, *slot35, *slot36, *slot37, *slot38, *slot39; /* 30..39 */
    void *slot40;                                                  /* 40 */
    HRESULT (STDMETHODCALLTYPE *BeginScene)(LH_IDirect3DDevice9 *self); /* 41 */
    HRESULT (STDMETHODCALLTYPE *EndScene)(LH_IDirect3DDevice9 *self);   /* 42 */
    HRESULT (STDMETHODCALLTYPE *Clear)(LH_IDirect3DDevice9 *self, DWORD count, const void *rects,
                                       DWORD flags, DWORD color, float z, DWORD stencil); /* 43 */
    void *slot44, *slot45, *slot46, *slot47, *slot48, *slot49;     /* 44..49 */
    void *slot50, *slot51, *slot52, *slot53, *slot54, *slot55, *slot56; /* 50..56 */
    HRESULT (STDMETHODCALLTYPE *SetRenderState)(LH_IDirect3DDevice9 *self, DWORD state, DWORD value); /* 57 */
    void *slot58, *slot59;                                         /* 58..59 */
    void *slot60, *slot61, *slot62, *slot63, *slot64;              /* 60..64 */
    HRESULT (STDMETHODCALLTYPE *SetTexture)(LH_IDirect3DDevice9 *self, DWORD stage, LH_IDirect3DTexture9 *tex); /* 65 */
    void *slot66;                                                  /* 66 */
    HRESULT (STDMETHODCALLTYPE *SetTextureStageState)(LH_IDirect3DDevice9 *self, DWORD stage, DWORD type, DWORD value); /* 67 */
    void *slot68;                                                  /* 68 */
    HRESULT (STDMETHODCALLTYPE *SetSamplerState)(LH_IDirect3DDevice9 *self, DWORD sampler, DWORD type, DWORD value); /* 69 */
    void *slot70, *slot71, *slot72, *slot73, *slot74, *slot75, *slot76, *slot77, *slot78, *slot79; /* 70..79 */
    void *slot80, *slot81, *slot82;                                /* 80..82 */
    HRESULT (STDMETHODCALLTYPE *DrawPrimitiveUP)(LH_IDirect3DDevice9 *self, DWORD prim, UINT prim_count,
                                                 const void *data, UINT stride); /* 83 */
    void *slot84, *slot85, *slot86, *slot87, *slot88;              /* 84..88 */
    HRESULT (STDMETHODCALLTYPE *SetFVF)(LH_IDirect3DDevice9 *self, DWORD fvf); /* 89 */
} LH_IDirect3DDevice9Vtbl;
struct LH_IDirect3DDevice9 { const LH_IDirect3DDevice9Vtbl *lpVtbl; };

/* ---- IDirect3DTexture9 : slots 0..20 ---- */
typedef struct LH_IDirect3DTexture9Vtbl {
    void *QueryInterface;          /* 0 */
    void *AddRef;                  /* 1 */
    ULONG (STDMETHODCALLTYPE *Release)(LH_IDirect3DTexture9 *self); /* 2 */
    void *slot3, *slot4, *slot5, *slot6, *slot7, *slot8, *slot9;   /* 3..9 */
    void *slot10, *slot11, *slot12, *slot13, *slot14, *slot15;     /* 10..15 */
    void *slot16, *slot17, *slot18;                                /* 16..18 */
    HRESULT (STDMETHODCALLTYPE *LockRect)(LH_IDirect3DTexture9 *self, UINT level, LH_D3DLOCKED_RECT *locked,
                                          const RECT *rect, DWORD flags); /* 19 */
    HRESULT (STDMETHODCALLTYPE *UnlockRect)(LH_IDirect3DTexture9 *self, UINT level); /* 20 */
} LH_IDirect3DTexture9Vtbl;
struct LH_IDirect3DTexture9 { const LH_IDirect3DTexture9Vtbl *lpVtbl; };

/* Compile-time slot checks against the real SDK header when it is available
 * (MinGW ships <d3d9.h>). Define LH_VERIFY_D3D9_SLOTS to enable. */
#ifdef LH_VERIFY_D3D9_SLOTS
#include <stddef.h>
#include <d3d9.h>
#define LH_SLOT_CHECK(mine, idx, real, meth) \
    typedef char lh_chk_##meth[(offsetof(mine, meth) == (idx) * sizeof(void *)) ? 1 : -1]; \
    typedef char lh_ref_##meth[(offsetof(real##Vtbl, meth) == (idx) * sizeof(void *)) ? 1 : -1];
LH_SLOT_CHECK(LH_IDirect3D9Vtbl, 16, IDirect3D9, CreateDevice)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 2, IDirect3DDevice9, Release)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 16, IDirect3DDevice9, Reset)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 17, IDirect3DDevice9, Present)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 23, IDirect3DDevice9, CreateTexture)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 41, IDirect3DDevice9, BeginScene)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 42, IDirect3DDevice9, EndScene)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 43, IDirect3DDevice9, Clear)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 57, IDirect3DDevice9, SetRenderState)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 65, IDirect3DDevice9, SetTexture)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 67, IDirect3DDevice9, SetTextureStageState)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 69, IDirect3DDevice9, SetSamplerState)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 83, IDirect3DDevice9, DrawPrimitiveUP)
LH_SLOT_CHECK(LH_IDirect3DDevice9Vtbl, 89, IDirect3DDevice9, SetFVF)
LH_SLOT_CHECK(LH_IDirect3DTexture9Vtbl, 2, IDirect3DTexture9, Release)
LH_SLOT_CHECK(LH_IDirect3DTexture9Vtbl, 19, IDirect3DTexture9, LockRect)
LH_SLOT_CHECK(LH_IDirect3DTexture9Vtbl, 20, IDirect3DTexture9, UnlockRect)
typedef char lh_chk_pp[(sizeof(LH_D3DPRESENT_PARAMETERS) == sizeof(D3DPRESENT_PARAMETERS)) ? 1 : -1];
typedef char lh_chk_lr[(sizeof(LH_D3DLOCKED_RECT) == sizeof(D3DLOCKED_RECT)) ? 1 : -1];
#endif

#endif
