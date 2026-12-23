/* Direct3D 9 side of the mod.
 * The game believes it runs exclusive fullscreen at the layout size (e.g. 1366x768).
 * Really it gets a borderless window with a backbuffer at monitor resolution, and every
 * backbuffer viewport is scaled up, so 3D and interface are rasterised at native resolution. */
#define CINTERFACE
#define COBJMACROS
#include <d3d9.h>

#define IAT_D3DCREATE ((void **)0x8a7338)

static int g_lw, g_lh;          /* layout size the game sees */
static int g_bw, g_bh;          /* real backbuffer size */
static int g_refresh = 60;       /* monitor refresh rate */
static int g_hz = 60, g_aniso = 16, g_vsync = 0, g_msaa = 4;
static BOOL g_on_bb = TRUE;     /* render target 0 is the backbuffer */
static IDirect3DSurface9 *g_depth; /* identity only: the detached main depth buffer */
static IDirect3DSurface9 *g_bb; /* identity only, no reference held */
static IDirect3DTexture9 *g_copy_tex;
static IDirect3DSurface9 *g_copy; /* last finished frame, for photos and brightness */

static D3DGAMMARAMP g_ramp; /* the game's brightness setting */
static BOOL g_ramp_set, g_ramp_on, g_ramp_new;

static IDirect3D9Vtbl o9;
static IDirect3DDevice9Vtbl od;

#ifdef TESTMODE
static BOOL g_test;
#define NO_CURSOR g_test
#else
#define NO_CURSOR 0
#endif

#define HOOK(vt, saved, m, fn) do { if ((void *)(vt)->m != (void *)fn) { (saved).m = (vt)->m; \
    if (writable(&(vt)->m, 4)) *(void **)&(vt)->m = (void *)fn; } } while (0)

static int g_off, g_page_seen; /* full-screen page visible: its 3D previews are shifted right by this */
#define VP_OFF(v) ((int)(v)->Width < g_lw ? g_off : 0)

static void scale_vp(D3DVIEWPORT9 *v)
{
    v->X += VP_OFF(v);
    {
    int x1 = MulDiv(v->X + v->Width, g_bw, g_lw), y1 = MulDiv(v->Y + v->Height, g_bh, g_lh);
    v->X = MulDiv(v->X, g_bw, g_lw); v->Y = MulDiv(v->Y, g_bh, g_lh);
    if (x1 > g_bw) x1 = g_bw;
    if (y1 > g_bh) y1 = g_bh;
    v->Width = x1 - v->X; v->Height = y1 - v->Y;
    }
}

static HRESULT WINAPI h_SetViewport(IDirect3DDevice9 *d, const D3DVIEWPORT9 *v)
{
    D3DVIEWPORT9 s;
    if (!g_on_bb || !v) return od.SetViewport(d, v);
    s = *v; scale_vp(&s);
    return od.SetViewport(d, &s);
}

static HRESULT WINAPI h_GetViewport(IDirect3DDevice9 *d, D3DVIEWPORT9 *v)
{
    HRESULT hr = od.GetViewport(d, v);
    if (g_on_bb && SUCCEEDED(hr)) {
        int x1 = MulDiv(v->X + v->Width, g_lw, g_bw), y1 = MulDiv(v->Y + v->Height, g_lh, g_bh);
        v->X = MulDiv(v->X, g_lw, g_bw); v->Y = MulDiv(v->Y, g_lh, g_bh);
        v->Width = x1 - v->X; v->Height = y1 - v->Y;
        v->X -= VP_OFF(v);
    }
    return hr;
}

/* The game renders photos, previews, shadows and water reflections with the main depth buffer still
 * attached. That buffer is antialiased now and only fits the back buffer, so other targets get a
 * plain one of the same size instead. */
static IDirect3DSurface9 *g_plain;

static IDirect3DSurface9 *plain_depth(IDirect3DDevice9 *d, IDirect3DSurface9 *z)
{
    D3DSURFACE_DESC a;
    if (g_on_bb || !z || FAILED(IDirect3DSurface9_GetDesc(z, &a)) || !a.MultiSampleType) return z;
    if (!g_plain && FAILED(od.CreateDepthStencilSurface(d, a.Width, a.Height, a.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &g_plain, NULL))) g_plain = NULL;
    return g_plain;
}

static void match_depth(IDirect3DDevice9 *d)
{
    IDirect3DSurface9 *z = NULL, *p;
    if (FAILED(od.GetDepthStencilSurface(d, &z))) z = NULL;
    if (g_on_bb) {
        if (z && z == g_plain && g_depth) od.SetDepthStencilSurface(d, g_depth);
    } else if ((p = plain_depth(d, z)) != z) {
        g_depth = z; od.SetDepthStencilSurface(d, p);
    }
    if (z) IDirect3DSurface9_Release(z); /* the device's automatic depth buffer stays alive on its own */
}

static HRESULT WINAPI h_SetDepth(IDirect3DDevice9 *d, IDirect3DSurface9 *z)
{
    return od.SetDepthStencilSurface(d, plain_depth(d, z));
}

static HRESULT WINAPI h_SetRenderTarget(IDirect3DDevice9 *d, DWORD i, IDirect3DSurface9 *s)
{
    HRESULT hr = od.SetRenderTarget(d, i, s);
    if (i == 0 && SUCCEEDED(hr)) {
        g_on_bb = (s == g_bb);
        match_depth(d);
    }
    return hr;
}

/* Photos and screenshots: the destination has layout size, so scale down first. */
static HRESULT read_scaled(IDirect3DDevice9 *d, IDirect3DSurface9 *src, IDirect3DSurface9 *dst)
{
    D3DSURFACE_DESC a, b; IDirect3DSurface9 *t = NULL; HRESULT hr;
    if (!src || !dst) return D3DERR_INVALIDCALL;
    IDirect3DSurface9_GetDesc(src, &a); IDirect3DSurface9_GetDesc(dst, &b);
#ifdef TESTMODE
    logf1("readback src %dx%d", a.Width, a.Height); logf1(" fmt %d -> fmt %d", a.Format, b.Format); logf1(" dst %dx%d\r\n", b.Width, b.Height);
#endif
    if (a.Width == b.Width && a.Height == b.Height && !a.MultiSampleType) return od.GetRenderTargetData(d, src, dst);
    hr = od.CreateRenderTarget(d, b.Width, b.Height, b.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &t, NULL);
    if (FAILED(hr)) return hr;
    if (a.MultiSampleType) { /* must be resolved at the same size and format before scaling */
        IDirect3DSurface9 *r = NULL;
        hr = od.CreateRenderTarget(d, a.Width, a.Height, a.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &r, NULL);
        if (SUCCEEDED(hr)) hr = od.StretchRect(d, src, NULL, r, NULL, D3DTEXF_NONE);
        if (SUCCEEDED(hr)) hr = od.StretchRect(d, r, NULL, t, NULL, D3DTEXF_LINEAR);
        if (r) IDirect3DSurface9_Release(r);
    } else hr = od.StretchRect(d, src, NULL, t, NULL, D3DTEXF_LINEAR);
    if (SUCCEEDED(hr)) hr = od.GetRenderTargetData(d, t, dst);
    IDirect3DSurface9_Release(t);
    return hr;
}

static HRESULT WINAPI h_GetRenderTargetData(IDirect3DDevice9 *d, IDirect3DSurface9 *s, IDirect3DSurface9 *t)
{
    return read_scaled(d, s, t);
}

static HRESULT WINAPI h_GetFrontBufferData(IDirect3DDevice9 *d, UINT sc, IDirect3DSurface9 *t)
{
    (void)sc;
    return read_scaled(d, g_copy ? g_copy : g_bb, t);
}

static DWORD g_min[8]; /* minification filter the game asked for */

static HRESULT WINAPI h_SetSamplerState(IDirect3DDevice9 *d, DWORD s, D3DSAMPLERSTATETYPE t, DWORD v)
{
    if (s < 8 && t == D3DSAMP_MINFILTER) g_min[s] = v;
    /* the interface is scaled now, so unfiltered sampling would look blocky */
    if ((t == D3DSAMP_MAGFILTER || t == D3DSAMP_MINFILTER) && v == D3DTEXF_POINT) v = D3DTEXF_LINEAR;
    else if (g_aniso > 1) {
        if (t == D3DSAMP_MINFILTER && v == D3DTEXF_LINEAR) {
            od.SetSamplerState(d, s, D3DSAMP_MAXANISOTROPY, g_aniso);
            v = D3DTEXF_ANISOTROPIC;
        } else if (t == D3DSAMP_MAXANISOTROPY) v = g_aniso;
    }
    return od.SetSamplerState(d, s, t, v);
}

/* The game sets its filters rarely, so a new choice in the panel is applied to what is active now. */
static void refilter(IDirect3DDevice9 *d)
{
    int i;
    for (i = 0; i < 8; i++) if (g_min[i]) h_SetSamplerState(d, i, D3DSAMP_MINFILTER, g_min[i]);
}

/* The game copies pre-transformed 2D vertices (x,y,z,rhw,...) into a dynamic buffer with one
 * memcpy at 0x61f007; the caller's first argument is the vertex type (16-byte table entries). */
#define COPY_CALL ((BYTE *)0x61f007)
#define VTYPE(t)  ((DWORD *)(0x96d480 + 16 * (t)))

/* Panels are end caps plus a sliver a few texels wide stretched between them. With smooth filtering the
 * empty texels beside each piece would bleed in from the left and top (the game already stops half a texel
 * short on the right and bottom). Returns how far to move that edge inwards. The half texel also tells the
 * texture size: the lowest set bit of the length is half a texel. */
static float inset(float from, float to, float len, float scale)
{
    float d = (to - from) * 4096, texel, n, s; int k = (int)(d + 0.5f);
    if (k <= 0 || len <= 0 || d - k > 0.05f || k - d > 0.05f) return 0;
    texel = (k & -k) * 2;
    if (texel > 64) return 0; /* whole-texture quads such as particles */
    n = k / texel + 0.5f; s = len * scale / n;
    if (s <= 1) return 0;
    return texel * 0.5f * (1 - 1 / s) / 4096;
}

typedef struct { float x, y, z; DWORD c; float u, v; } Sprite; /* four of them: top left, top right, bottom right, bottom left */

static void fix_sprites(Sprite *d, const Sprite *s, int n)
{
    float sx = (float)g_bw / g_lw, sy = (float)g_bh / g_lh;
    const float edge = g_lw / 2 + 0.5f;
    for (; n >= 4; n -= 4, s += 4, d += 4) {
        float i, x0 = s[0].x, x1 = s[1].x;
        if (s[0].x != s[3].x || s[1].x != s[2].x || s[0].y != s[1].y || s[2].y != s[3].y || s[0].u != s[3].u || s[0].v != s[1].v) continue;
        /* the toolbars end in plain strips made for a 1024 wide screen: carry them on to the sides */
        if (g_lw > 1024 && s[1].u - s[0].u < 0.0125f && (s[0].y == -384.5f ? s[3].y == -360.5f : s[0].y == 344.5f && s[3].y == 383.5f)) {
            if (x0 == -512.5f) d[0].x = d[3].x = x0 = -edge;
            if (x1 >= 510 && x1 <= 512) d[1].x = d[2].x = x1 = edge;
        }
        i = inset(s[0].u, s[1].u, x1 - x0, sx); if (i > 0) d[0].u = d[3].u = s[0].u + i;
        i = inset(s[0].v, s[3].v, s[3].y - s[0].y, sy); if (i > 0) d[0].v = d[1].v = s[0].v + i;
    }
}

static void *__cdecl copy_hook(void *dst, const void *src, DWORD bytes)
{
    BYTE *caller = *(BYTE **)__builtin_frame_address(0);
    int type = *(signed char *)(caller + 8);
    DWORD stride = VTYPE(type)[1], i;
    memcpy(dst, src, bytes);
    if (g_on_bb && g_bw && VTYPE(type)[3] == (D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1) && stride == sizeof(Sprite)) fix_sprites(dst, src, bytes / stride);
    if (g_on_bb && g_bw && stride && (VTYPE(type)[3] & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW) {
        float sx = (float)g_bw / g_lw, sy = (float)g_bh / g_lh;
        for (i = 0; i + stride <= bytes; i += stride) {
            const float *s = (const float *)((const BYTE *)src + i); float *d = (float *)((BYTE *)dst + i);
            d[0] = (s[0] + 0.5f) * sx - 0.5f;
            d[1] = (s[1] + 0.5f) * sy - 0.5f;
        }
    }
    return dst;
}

static void patch_copy(void)
{
    BYTE *c = COPY_CALL;
    if (c[0] != 0xe8 || *(int *)(c + 1) != 0x884c00 - (int)(c + 5) || !writable(c, 5)) return;
    *(int *)(c + 1) = (int)copy_hook - (int)(c + 5);
}

/* Mouse: the game tracks it in layout units, Windows wants screen pixels. */
#define IAT_SETCURSORPOS ((void **)0x8a72ac)
#define IAT_GETCURSORPOS ((void **)0x8a730c)

static void cursor_origin(POINT *o) { o->x = o->y = 0; ClientToScreen(*GAME_HWND, o); }

static BOOL WINAPI SetCursorPos_hook(int x, int y)
{
    POINT o;
    if (NO_CURSOR) return TRUE;
    if (!g_bw) return SetCursorPos(x, y);
    cursor_origin(&o);
    return SetCursorPos(o.x + MulDiv(x, g_bw, g_lw), o.y + MulDiv(y, g_bh, g_lh));
}

static BOOL WINAPI GetCursorPos_hook(POINT *p)
{
    POINT o; BOOL ok = GetCursorPos(p);
    if (!ok || !g_bw) return ok;
    cursor_origin(&o);
    p->x = MulDiv(p->x - o.x, g_lw, g_bw); p->y = MulDiv(p->y - o.y, g_lh, g_bh);
    return ok;
}

static void WINAPI h_SetCursorPosition(IDirect3DDevice9 *d, int x, int y, DWORD f)
{
    POINT o;
    if (NO_CURSOR) return;
    cursor_origin(&o);
    od.SetCursorPosition(d, o.x + MulDiv(x, g_bw, g_lw), o.y + MulDiv(y, g_bh, g_lh), f);
}

static void recover(void);
#include "menu.h"
#include "fonts.h"
#ifdef TESTMODE
#include "testmode.h"
#else
static void test_tick(IDirect3DDevice9 *d) { (void)d; }
#endif

/* Sharp fonts: once the game has measured its bitmap glyphs, swap the atlas texture for a
 * larger one with the same proportions (see fonts.h). Text layout is unaffected. */
#define GAME_DEVICE (*(IDirect3DDevice9 **)0x1007cc0)

static void swap_font(DWORD font, const char *file)
{
    static struct { DWORD font; IDirect3DTexture9 *tex; } done[8];
    char p[MAX_PATH]; HANDLE f; DWORD n, dim[2], y; int i;
    BYTE *wrap = *(BYTE **)(font + 0x26); IDirect3DTexture9 **slot, *t = NULL; D3DLOCKED_RECT r;
    if (!wrap || !GAME_DEVICE) return;
    slot = (IDirect3DTexture9 **)(wrap + 4);
    if (!*slot) return;
    for (i = 0; i < 7 && done[i].font && done[i].font != font; i++) ;
    if (done[i].font == font && done[i].tex == *slot) return;
    lstrcpynA(p, g_dir, MAX_PATH); lstrcatA(p, "zemod_fonts\\"); lstrcatA(p, file);
    f = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE && make_font(file)) f = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { logf1("font: not available, keeping the original\r\n", 0, 0); g_fonts = 0; return; }
    if (ReadFile(f, dim, 8, &n, NULL) && n == 8 && dim[0] <= 8192 && dim[1] <= 8192 &&
        SUCCEEDED(IDirect3DDevice9_CreateTexture(GAME_DEVICE, dim[0], dim[1], 1, 0, D3DFMT_A8L8, D3DPOOL_MANAGED, &t, NULL))) {
        if (SUCCEEDED(IDirect3DTexture9_LockRect(t, 0, &r, NULL, 0))) {
            for (y = 0; y < dim[1]; y++) ReadFile(f, (BYTE *)r.pBits + y * r.Pitch, dim[0] * 2, &n, NULL);
            IDirect3DTexture9_UnlockRect(t, 0);
            IDirect3DTexture9_Release(*slot);
            *slot = t; done[i].font = font; done[i].tex = t;
            logf1("font: %dx%d\r\n", dim[0], dim[1]);
        } else IDirect3DTexture9_Release(t);
    }
    CloseHandle(f);
}

static void swap_fonts(void)
{
    swap_font(0xf917d8, "font_Verdana_10.zf");
    swap_font(0xfe2160, "font_Verdana_10_bold.zf");
    swap_font(0x1016438, "verdana10_bold_outline.zf");
    swap_font(0xff52a8, "verdana10_bold_outline_shadow.zf");
    swap_font(0x1016ed8, "font_Verdana_12.zf");
    swap_font(0x100a950, "font_Verdana_12_bold.zf");
    swap_font(0x1014988, "verdana12_bold_outline.zf");
}

static void test_tick(IDirect3DDevice9 *d);

/* The front buffer of a windowed, multisampled swap chain cannot be read back reliably,
 * so keep a resolved copy of each finished frame (without the mod's own panel). */
static void keep_frame(IDirect3DDevice9 *d)
{
    D3DSURFACE_DESC a;
    if (!g_bb || !g_on_bb) return;
    if (!g_copy) {
        IDirect3DSurface9_GetDesc(g_bb, &a);
        if (FAILED(od.CreateTexture(d, a.Width, a.Height, 1, D3DUSAGE_RENDERTARGET, a.Format, D3DPOOL_DEFAULT, &g_copy_tex, NULL))) { g_copy_tex = NULL; return; }
        IDirect3DTexture9_GetSurfaceLevel(g_copy_tex, 0, &g_copy);
    }
    od.StretchRect(d, g_bb, NULL, g_copy, NULL, D3DTEXF_NONE);
}

/* Frame pacing. The game's own limiter counts whole milliseconds, and Direct3D's vertical sync
 * drops a borderless window to a fraction of the refresh rate, so both are done here. */
static double g_noflush;
static double g_dt; /* smoothed frame time, ms */

static double now_ms(void)
{
    static LARGE_INTEGER f, t0; LARGE_INTEGER c;
    if (!f.QuadPart) { QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0); }
    QueryPerformanceCounter(&c);
    return (double)(c.QuadPart - t0.QuadPart) * 1000.0 / (double)f.QuadPart;
}

static void pace(void)
{
    static double next; double left, period = 1000.0 / fps_limit();
    while ((left = next - now_ms()) > 0) if (left > 2.0) Sleep(1); else __asm__ volatile("pause");
    if (left < -period) next = now_ms(); /* too slow: do not try to catch up */
    next += period;
}

static void measure(void)
{
    static double last; double t = now_ms(), dt = t - last;
    last = t;
    if (g_dt > 0 && dt > g_dt * 0.6 && dt < g_dt * 1.5) g_dt += (dt - g_dt) * 0.1; else g_dt = dt;
}

static void brighten(IDirect3DDevice9 *d);

/* The game resets a lost device only when it gets the focus back, but a borderless window can lose it at
 * any time (monitor asleep, display mode changed) and would stay frozen. Runs outside of drawing. */
static BOOL g_lost;
static void recover(void)
{
    static DWORD last; DWORD now = timeGetTime();
    if (!g_lost || now - last < 500 || !GAME_DEVICE) return;
    last = now;
    if (IDirect3DDevice9_TestCooperativeLevel(GAME_DEVICE) == D3DERR_DEVICENOTRESET) ((void (__attribute__((thiscall)) *)(void *))0x621491)(NULL);
}

static HRESULT WINAPI h_Present(IDirect3DDevice9 *d, const RECT *a, const RECT *b, HWND w, const RGNDATA *r)
{
    static DWORD t0; static int n; DWORD t = timeGetTime();
    n++;
    if (t - t0 >= 1000) { g_now_fps = MulDiv(n, 1000, t - t0); t0 = t; n = 0; if (g_showfps) g_dirty = 1; }
    g_off = g_page_seen; g_page_seen = 0;
    keep_frame(d);
    brighten(d);
    draw_overlay(d);
    test_tick(d);
    pace();
    {
        static HRESULT (WINAPI *flush)(void); static BOOL tried;
        HRESULT hr = od.Present(d, a, b, w, r); 
        if (g_lost != (hr == D3DERR_DEVICELOST)) { g_lost = !g_lost; logf1(g_lost ? "device lost\r\n" : "device back\r\n", 0, 0); }
#ifdef TESTMODE
        if (t_lose) g_lost = TRUE;
#endif
        if (g_vsync) {
            if (!tried) { HMODULE m = LoadLibraryA("dwmapi.dll"); tried = TRUE; if (m) flush = (void *)GetProcAddress(m, "DwmFlush"); }
            if (flush && now_ms() >= g_noflush) { /* it stalls while the monitor is off: leave it for a while */
                double t1 = now_ms(); flush();
                if (now_ms() - t1 > 100) g_noflush = now_ms() + 3000;
            }
        }
        measure();
        return hr;
    }
}

/* The brightness slider uses the gamma ramp, which Direct3D ignores outside exclusive full screen.
 * Apply the ramp to the finished frame instead. Photos read it back and apply it themselves. */
static void WINAPI h_SetGammaRamp(IDirect3DDevice9 *d, UINT sc, DWORD f, const D3DGAMMARAMP *r)
{
    int i;
    (void)d; (void)sc; (void)f;
    memcpy(&g_ramp, r, sizeof g_ramp); g_ramp_set = g_ramp_new = TRUE; g_ramp_on = FALSE;
    for (i = 0; i < 256; i++) { int e = g_ramp.green[i] - i * 257; if (e > 256 || e < -256) g_ramp_on = TRUE; }
}

static void WINAPI h_GetGammaRamp(IDirect3DDevice9 *d, UINT sc, D3DGAMMARAMP *r)
{
    int i;
    (void)d; (void)sc;
    if (!g_ramp_set) for (i = 0; i < 256; i++) g_ramp.red[i] = g_ramp.green[i] = g_ramp.blue[i] = (WORD)(i * 257);
    memcpy(r, &g_ramp, sizeof g_ramp);
}

static void brighten(IDirect3DDevice9 *d)
{
    /* ps_2_0: each channel of s0 looked up in the 256x1 table s1 */
    static const DWORD code[] = {
        0xffff0200u, 0x5000051u, 0xa00f0000u, 0x3f7f0000u, 0x3b000000u, 0x3f000000u, 0x3f800000u, 0x200001fu,
        0x80000000u, 0xb0030000u, 0x200001fu, 0x90000000u, 0xa00f0800u, 0x200001fu, 0x90000000u, 0xa00f0801u,
        0x3000042u, 0x800f0000u, 0xb0e40000u, 0xa0e40800u, 0x2000001u, 0x80020001u, 0xa0aa0000u, 0x4000004u,
        0x80010001u, 0x80000000u, 0xa0000000u, 0xa0550000u, 0x4000004u, 0x80010000u, 0x80550000u, 0xa0000000u,
        0xa0550000u, 0x4000004u, 0x80010002u, 0x80aa0000u, 0xa0000000u, 0xa0550000u, 0x2000001u, 0x80020000u,
        0xa0aa0000u, 0x2000001u, 0x80020002u, 0xa0aa0000u, 0x3000042u, 0x800f0001u, 0x80e40001u, 0xa0e40801u,
        0x3000042u, 0x800f0000u, 0x80e40000u, 0xa0e40801u, 0x3000042u, 0x800f0002u, 0x80e40002u, 0xa0e40801u,
        0x2000001u, 0x80010000u, 0x80550001u, 0x2000001u, 0x80040000u, 0x80550002u, 0x2000001u, 0x80080000u,
        0xa0ff0000u, 0x2000001u, 0x800f0800u, 0x80e40000u, 0xffffu };
    static IDirect3DTexture9 *lut; static IDirect3DPixelShader9 *ps; static BOOL failed;
    D3DLOCKED_RECT l; int i;
    if (!g_ramp_on || !g_copy_tex || !g_on_bb || failed) return;
    if (!ps && FAILED(IDirect3DDevice9_CreatePixelShader(d, code, &ps))) { ps = NULL; failed = TRUE; logf1("brightness: no pixel shader\r\n", 0, 0); return; }
    if (!lut) {
        if (FAILED(od.CreateTexture(d, 256, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &lut, NULL))) { lut = NULL; failed = TRUE; return; }
        g_ramp_new = TRUE;
    }
    if (g_ramp_new && SUCCEEDED(IDirect3DTexture9_LockRect(lut, 0, &l, NULL, 0))) {
        for (i = 0; i < 256; i++) ((DWORD *)l.pBits)[i] = 0xff000000 | (g_ramp.green[i] >> 8) * 0x10101;
        IDirect3DTexture9_UnlockRect(lut, 0); g_ramp_new = FALSE;
    }
    draw_quad(d, g_copy_tex, lut, ps, 0, 0, g_bw, g_bh, 1, 1);
}

static void real_params(IDirect3D9 *d3d, const D3DPRESENT_PARAMETERS *in, D3DPRESENT_PARAMETERS *out)
{
    MONITORINFO mi;
    *out = *in;
    mi.cbSize = sizeof mi;
    g_bw = in->BackBufferWidth; g_bh = in->BackBufferHeight;
    if (g_fill && GetMonitorInfoA(MonitorFromWindow(*GAME_HWND, MONITOR_DEFAULTTOPRIMARY), &mi)) {
        g_bw = mi.rcMonitor.right - mi.rcMonitor.left; g_bh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    }
    out->BackBufferWidth = g_bw; out->BackBufferHeight = g_bh;
    out->Windowed = TRUE;
    out->FullScreen_RefreshRateInHz = 0;
    out->SwapEffect = D3DSWAPEFFECT_DISCARD;
    out->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    out->Flags &= ~D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    out->MultiSampleType = D3DMULTISAMPLE_NONE; out->MultiSampleQuality = 0;
    if (g_msaa > 1 && d3d &&
        SUCCEEDED(o9.CheckDeviceMultiSampleType(d3d, 0, D3DDEVTYPE_HAL, out->BackBufferFormat, TRUE, g_msaa, NULL)) &&
        SUCCEEDED(o9.CheckDeviceMultiSampleType(d3d, 0, D3DDEVTYPE_HAL, out->AutoDepthStencilFormat, TRUE, g_msaa, NULL)))
        out->MultiSampleType = g_msaa;
}

static void track_bb(IDirect3DDevice9 *d)
{
    g_bb = NULL;
    if (SUCCEEDED(IDirect3DDevice9_GetBackBuffer(d, 0, 0, D3DBACKBUFFER_TYPE_MONO, &g_bb))) IDirect3DSurface9_Release(g_bb);
    g_on_bb = TRUE;
}

static HRESULT WINAPI h_Reset(IDirect3DDevice9 *d, D3DPRESENT_PARAMETERS *pp)
{
    D3DPRESENT_PARAMETERS r; IDirect3D9 *d3d = NULL; HRESULT hr;
    IDirect3DDevice9_GetDirect3D(d, &d3d);
    overlay_release();
    if (g_copy) { IDirect3DSurface9_Release(g_copy); g_copy = NULL; IDirect3DTexture9_Release(g_copy_tex); g_copy_tex = NULL; }
    if (g_plain) { IDirect3DSurface9_Release(g_plain); g_plain = NULL; }
    real_params(d3d, pp, &r);
    if (d3d) IDirect3D9_Release(d3d);
    hr = od.Reset(d, &r);
#ifdef TESTMODE
    if (SUCCEEDED(hr)) t_lose = 0;
#endif
    logf1("Reset: hr %x\r\n", hr, 0);
    if (SUCCEEDED(hr)) track_bb(d);
    return hr;
}

static UINT WINAPI h_ModeCount(IDirect3D9 *d, UINT a, D3DFORMAT f)
{
    UINT n = o9.GetAdapterModeCount(d, a, f);
    if (f == D3DFMT_A2R10G10B10) return 0; /* the game would pick it, but cannot save photos from it */
    return n ? n + 1 : 0;
}

static HRESULT WINAPI h_EnumModes(IDirect3D9 *d, UINT a, D3DFORMAT f, UINT i, D3DDISPLAYMODE *m)
{
    UINT n = o9.GetAdapterModeCount(d, a, f);
    if (!n || i != n) return o9.EnumAdapterModes(d, a, f, i, m);
    m->Width = g_lw; m->Height = g_lh; m->RefreshRate = g_hz; m->Format = f;
    return D3D_OK;
}

static HRESULT WINAPI h_CreateDevice(IDirect3D9 *d3d, UINT a, D3DDEVTYPE t, HWND w, DWORD fl,
                                     D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out)
{
    D3DPRESENT_PARAMETERS r; HRESULT hr; IDirect3DDevice9Vtbl *v;
    logf1("game asked for %dx%d\r\n", pp->BackBufferWidth, pp->BackBufferHeight);
    real_params(d3d, pp, &r);
    fl &= ~D3DCREATE_PUREDEVICE; /* the panel saves and restores device state */
    hr = o9.CreateDevice(d3d, a, t, w, fl, &r, out);
    if (FAILED(hr) && r.MultiSampleType) {
        r.MultiSampleType = D3DMULTISAMPLE_NONE;
        hr = o9.CreateDevice(d3d, a, t, w, fl, &r, out);
    }
    logf1("CreateDevice: hr %x, msaa %d\r\n", hr, r.MultiSampleType);
    logf1("backbuffer %dx%d\r\n", g_bw, g_bh);
    if (FAILED(hr)) return hr;
    v = (*out)->lpVtbl;
    od = *v;
    HOOK(v, od, Reset, h_Reset);
#ifdef TESTMODE
    HOOK(v, od, TestCooperativeLevel, t_coop);
#endif
    HOOK(v, od, SetViewport, h_SetViewport);
    HOOK(v, od, GetViewport, h_GetViewport);
    HOOK(v, od, SetRenderTarget, h_SetRenderTarget);
    HOOK(v, od, SetDepthStencilSurface, h_SetDepth);
    HOOK(v, od, GetRenderTargetData, h_GetRenderTargetData);
    HOOK(v, od, GetFrontBufferData, h_GetFrontBufferData);
    HOOK(v, od, SetSamplerState, h_SetSamplerState);
    HOOK(v, od, Present, h_Present);
    HOOK(v, od, SetGammaRamp, h_SetGammaRamp);
    HOOK(v, od, GetGammaRamp, h_GetGammaRamp);
    HOOK(v, od, SetCursorPosition, h_SetCursorPosition);
    track_bb(*out);
    return hr;
}

static IDirect3D9 *WINAPI h_Create9(UINT ver)
{
    IDirect3D9 *(WINAPI *real)(UINT) = (void *)GetProcAddress(GetModuleHandleA("d3d9.dll"), "Direct3DCreate9");
    IDirect3D9 *d = real ? real(ver) : NULL;
    if (d) {
        IDirect3D9Vtbl *v = d->lpVtbl;
        if ((void *)v->CreateDevice != (void *)h_CreateDevice) o9 = *v;
        HOOK(v, o9, GetAdapterModeCount, h_ModeCount);
        HOOK(v, o9, EnumAdapterModes, h_EnumModes);
        HOOK(v, o9, CreateDevice, h_CreateDevice);
    }
    return d;
}
