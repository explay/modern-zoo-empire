/* In-game settings panel (Insert by default, as the game uses F1-F12 itself), start-up hint and FPS counter.
 * Text is drawn with GDI into one texture, which is drawn over the finished frame. */

typedef struct { const char *label, *key; int *val; const short *opt; char n, restart; const char *unit; } Item;

static int g_wide = 1, g_showfps, g_view = 100, g_grass = 100, g_zoom = 150, g_zspeed = 100, g_drag = 1, g_quiet = 1, g_lock = 1, g_open;
static int c_msaa, c_fonts, c_wide, c_fill; /* need a restart: edited copies */
static const short o_fps[] = { 0, 30, 60, 90, 120, 144, 165, 240 }, o_bool[] = { 0, 1 }, o_aa[] = { 0, 2, 4, 8 },
                   o_af[] = { 0, 2, 4, 8, 16 }, o_view[] = { 100, 150, 200, 300 }, o_grass[] = { 100, 125, 150, 200 }, o_zoom[] = { 100, 125, 150, 200 },
                    o_zspeed[] = { 25, 50, 75, 100, 150, 200, 300 };
static const Item g_items[] = {
    { "Frame rate limit",       "FPS",          &g_fps,     o_fps,   8, 0, " FPS" },
    { "Show FPS",               "ShowFPS",      &g_showfps, o_bool,  2, 0, NULL },
    { "View distance",          "ViewDistance", &g_view,    o_view,  4, 0, "%" },
    { "Grass distance",         "GrassDistance",&g_grass,   o_grass, 4, 0, "%" },
    { "Zoom-out range",         "ZoomOut",      &g_zoom,    o_zoom,  4, 0, "%" },
    { "Zoom speed",             "ZoomSpeed",    &g_zspeed,  o_zspeed,7, 0, "%" },
    { "Middle button drags",    "MiddleDrag",   &g_drag,    o_bool,  2, 0, NULL },
    { "Texture filtering",      "Anisotropy",   &g_aniso,   o_af,    5, 0, "x" },
    { "Antialiasing",           "Antialiasing", &c_msaa,    o_aa,    4, 1, "x" },
    { "Vertical sync",          "VSync",        &g_vsync,   o_bool,  2, 0, NULL },
    { "Quiet in background",    "QuietInBackground", &g_quiet, o_bool, 2, 0, NULL },
    { "Keep mouse in game",     "KeepMouse",    &g_lock,    o_bool,  2, 0, NULL },
    { "Sharp fonts",            "SharpFonts",   &c_fonts,   o_bool,  2, 1, NULL },
    { "Widescreen layout",      "Widescreen",   &c_wide,    o_bool,  2, 1, NULL },
    { "Borderless full screen", "FillScreen",   &c_fill,    o_bool,  2, 1, NULL },
};
#define N_ITEMS ((int)(sizeof g_items / sizeof *g_items))

/* ---- things that can change while playing ---- */
#define VIEW3D      0xf82d08
#define IN_ZOO      (*(DWORD *)(VIEW3D + 4) != 0)
#define GRASS       0xf5a2f8
static float g_grass_base, g_near_base, g_near;

static void __attribute__((thiscall)) set_clip_hook(void *self, float n, float f1, float f2)
{
    float k = g_view / 100.0f;
    g_near_base = g_near = n;
#ifdef TESTMODE
    logf1("clip near %d/1000 far %d\r\n", (int)(n * 1000), (int)f1);
#endif
    ((void (__attribute__((thiscall)) *)(void *, float, float, float))0x62ba6d)(self, n, f1 * k, f2 * k);
}

static void __attribute__((thiscall)) set_grass_hook(float *self, float dist)
{
    g_grass_base = dist;
    *self = dist * g_grass / 100.0f;
}

/* The game keeps the near clipping plane one unit from the eye, which leaves so little depth precision far
 * away that surfaces close to each other flicker. Nothing is that near when looking from high above. */
static void apply_near(void)
{
    BYTE *cam = *(BYTE **)(VIEW3D + 4); float n;
    if (!cam || g_near_base <= 0) return;
    n = *(float *)(cam + 0xbc) * 0.02f; /* camera distance */
    if (n > 40) n = 40;
    if (n < g_near_base) n = g_near_base;
#ifdef TESTMODE
    { extern int t_nonear; if (t_nonear) n = g_near_base; }
#endif
    if (n < g_near * 1.1f && n > g_near * 0.9f) return;
#ifdef TESTMODE
    logf1("near %d for distance %x", (int)n, *(int *)(cam + 0xbc)); logf1(" far %x %x\r\n", *(int *)(cam + 0x4c), *(int *)(cam + 0x50));
#endif
    g_near = n;
    ((void (__attribute__((thiscall)) *)(void *, float, float, float))0x62ba6d)(cam, n, 0, 0); /* 0: unchanged */
}

/* Farthest camera distance and the zoom speed of the wheel and of dragging: the game reads them
 * from Gameplay.res when they are first needed. */
static void apply_zoom(void)
{
    static float base[3], mine[3]; int i;
    float *v[3] = { (float *)0x102e318, (float *)0x102e2e0, (float *)0x102e2e4 };
    for (i = 0; i < 3; i++) {
        if (*v[i] == 0) continue;
        if (*v[i] != mine[i]) base[i] = *v[i];
        *v[i] = mine[i] = base[i] * (i ? g_zspeed : g_zoom) / 100.0f;
    }
}

/* Switched to another program: mute, slow down, and let the mouse go. */
#define FRAME_TIMER ((int *)0xff54b0)
static void (__cdecl *o_listenerf)(int, float);
static float g_gain = -1; /* unknown until the game has opened its sound device */
static BOOL g_away; static int g_refilter;

static void __cdecl h_listenerf(int p, float v)
{
    if (p == 0x100a) { g_gain = v; if (g_away && g_quiet) v = 0; } /* AL_GAIN */
    o_listenerf(p, v);
}

static void apply_focus(void)
{
    FRAME_TIMER[2] = FRAME_TIMER[4] = g_away && g_quiet ? 50 : 1; /* ms per frame; pace() does the normal waiting */
    if (g_gain >= 0) h_listenerf(0x100a, g_gain);
}

static void hold_mouse(void)
{
    static BOOL held; static DWORD last; RECT r; DWORD now = timeGetTime();
    if (NO_CURSOR || (now - last < 250 && !g_away)) return;
    last = now;
    if (g_lock && !g_away && GetForegroundWindow() == *GAME_HWND) { if (GetWindowRect(*GAME_HWND, &r)) held = ClipCursor(&r); }
    else if (held) { ClipCursor(NULL); held = FALSE; }
}

static int fps_limit(void) { return g_fps ? g_fps : g_refresh; } /* 0 = follow the monitor */

static void apply_live(void)
{
    FRAME_TIMER[1] = FRAME_TIMER[3] = fps_limit();
    g_refilter = 1;
    apply_focus();
    if (!IN_ZOO) return;
    ((void (__attribute__((thiscall)) *)(void *))0x592c4f)((void *)VIEW3D);
    if (g_grass_base > 0) {
        *(float *)GRASS = g_grass_base * g_grass / 100.0f;
        ((void (__attribute__((thiscall)) *)(void *, int))0x41ae10)((void *)GRASS, 1);
    }
}

static void patch_distance(void)
{
    BYTE *c = (BYTE *)0x592d1a, *g = (BYTE *)0x41adb0;
    if (c[0] == 0xe8 && *(int *)(c + 1) == 0x62ba6d - (int)(c + 5) && writable(c, 5)) *(int *)(c + 1) = (int)set_clip_hook - (int)(c + 5);
    if (*(DWORD *)g == 0x51ec8b55 && writable(g, 5)) { g[0] = 0xe9; *(int *)(g + 1) = (int)set_grass_hook - (int)(g + 5); }
}

#ifdef TESTMODE
static HRESULT t_data(BYTE, DWORD, DWORD *, DWORD *, DWORD), t_state(BYTE, DWORD, BYTE *);
static HRESULT WINAPI t_ok(void *);
static SHORT WINAPI t_keystate(int);
#define REAL_STATE(d, cb, p) (g_test ? t_state(d == g_mouse, cb, p) : o_state(d, cb, p))
#define REAL_DATA(d, cb, ev, n, f) (g_test ? t_data(d == g_mouse, cb, ev, n, f) : o_data(d, cb, ev, n, f))
#define ASYNC_KEY(vk) (g_test ? t_keystate(vk) : GetAsyncKeyState(vk))
#else
#define REAL_STATE o_state
#define REAL_DATA o_data
#define ASYNC_KEY GetAsyncKeyState
#endif

/* ---- input: keep the game from reacting while the panel is open ---- */
static WNDPROC o_wnd;
static void *g_mouse;
static HRESULT (WINAPI *o_state)(void *, DWORD, void *);
static HRESULT (WINAPI *o_data)(void *, DWORD, DWORD *, DWORD *, DWORD);
static HRESULT (WINAPI *o_dev)(void *, const DWORD *, void **, void *);

static HRESULT WINAPI h_state(void *d, DWORD cb, void *p)
{
    HRESULT hr;
    recover();
    hr = REAL_STATE(d, cb, p);
    if (g_open && SUCCEEDED(hr)) {
        if (d != g_mouse) memset(p, 0, cb);
        else if (cb > 12) memset((BYTE *)p + 12, 0, cb - 12);
    }
    return hr;
}

static HRESULT WINAPI h_data(void *d, DWORD cb, DWORD *ev, DWORD *n, DWORD f)
{
    HRESULT hr;
    recover();
    hr = REAL_DATA(d, cb, ev, n, f);
    if (g_open && SUCCEEDED(hr) && ev && n) { /* drop presses; releases pass so nothing gets stuck */
        DWORD i, k = 0;
        for (i = 0; i < *n; i++) {
            DWORD *e = (DWORD *)((BYTE *)ev + i * cb);
            if ((d != g_mouse || e[0] >= 12) && (e[1] & 0x80)) continue;
            if (k != i) memcpy((BYTE *)ev + k * cb, e, cb);
            k++;
        }
        *n = k;
    }
    return hr;
}

static HRESULT WINAPI h_dev(void *di, const DWORD *guid, void **out, void *outer)
{
    HRESULT hr = o_dev(di, guid, out, outer);
    if (SUCCEEDED(hr) && out && *out) {
        void **v = *(void ***)*out;
        if (guid[0] == 0x6f1d2b60) g_mouse = *out;
        if (v[9] != (void *)h_state && writable(v + 9, 8)) {
            o_state = v[9]; o_data = v[10];
            v[9] = h_state; v[10] = h_data;
        }
#ifdef TESTMODE
        if (g_test && writable(v + 7, 8)) v[7] = v[8] = t_ok; /* never acquire the real mouse/keyboard */
#endif
    }
    return hr;
}

static void hook_dinput(void *di)
{
    void **v = *(void ***)di;
    if (v[3] != (void *)h_dev && writable(v + 3, 4)) { o_dev = v[3]; v[3] = h_dev; }
}

static LRESULT CALLBACK wnd_hook(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (NO_CURSOR && m == WM_ACTIVATEAPP && !w) return 0;
    if (m == WM_ACTIVATEAPP) { g_away = !w; apply_focus(); hold_mouse(); }
    if (g_open && (m == WM_KEYDOWN || m == WM_CHAR || m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_LBUTTONDBLCLK)) return 0;
    return CallWindowProcA(o_wnd, h, m, w, l);
}

/* ---- drawing ---- */
static IDirect3DTexture9 *g_tex;
static IDirect3DStateBlock9 *g_sb;
static int g_tw, g_th, g_row, g_pw, g_ph; /* texture size, row height, used part */
static BOOL hint(void) { static DWORD t0; if (!t0) t0 = timeGetTime(); return timeGetTime() - t0 < 20000; }
static int g_key = VK_INSERT; static char g_keyname[32] = "Insert";
static void set_key(int vk)
{
    LONG sc;
    if (vk < 8 || vk > 254) vk = VK_INSERT;
    g_key = vk; sc = MapVirtualKeyA(vk, 0) << 16;
    if (vk >= VK_PRIOR && vk <= VK_DELETE) sc |= 1 << 24; /* not the numeric keypad twin */
    if (vk != VK_INSERT) GetKeyNameTextA(sc, g_keyname, sizeof g_keyname);
}
static int g_sel, g_dirty = 1, g_mode, g_now_fps, g_changed;

static void overlay_release(void)
{
    if (g_sb) { IDirect3DStateBlock9_Release(g_sb); g_sb = NULL; }
    if (g_tex) { IDirect3DTexture9_Release(g_tex); g_tex = NULL; }
    g_dirty = 1;
}

static void text(HDC dc, int x0, int y, int x1, const char *s, DWORD col, UINT align)
{
    RECT r;
    r.left = x0; r.top = y; r.right = x1; r.bottom = y + g_row;
    SetTextColor(dc, col);
    DrawTextA(dc, s, -1, &r, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

static void box(HDC dc, int x, int y, int w, int h, DWORD col)
{
    RECT r; HBRUSH b = CreateSolidBrush(col);
    r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    FillRect(dc, &r, b); DeleteObject(b);
}

static void render_text(int mode)
{
    BITMAPINFO bi; HDC dc; HBITMAP bm; HFONT f; void *bits; char s[96]; int i, y, pad = g_row / 2; D3DLOCKED_RECT lr;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = g_tw; bi.bmiHeader.biHeight = -g_th;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    dc = CreateCompatibleDC(NULL);
    bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bm) { DeleteDC(dc); return; }
    f = CreateFontA(-g_row * 5 / 9, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Verdana");
    bm = SelectObject(dc, bm); f = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    if (mode == 2) {
        g_pw = g_tw; g_ph = g_row * (N_ITEMS + 3) + pad;
        box(dc, 0, 0, g_pw, g_ph, RGB(150, 88, 24));
        box(dc, 3, 3, g_pw - 6, g_ph - 6, RGB(14, 66, 20));
        box(dc, 3, 3, g_pw - 6, g_row + 4, RGB(30, 110, 34));
        text(dc, pad, 3, g_pw - pad, "Mod settings  " VERSION, RGB(255, 236, 150), DT_LEFT);
        wsprintfA(s, "Close (%s)", g_keyname);
        text(dc, pad, 3, g_pw - pad, s, RGB(255, 236, 150), DT_RIGHT);
        for (i = 0; i < N_ITEMS; i++) {
            const Item *it = &g_items[i];
            y = g_row * (i + 1) + pad;
            if (i == g_sel) box(dc, 3, y, g_pw - 6, g_row, RGB(40, 130, 44));
            wsprintfA(s, it->restart ? "%s *" : "%s", it->label);
            text(dc, pad, y, g_pw, s, RGB(255, 255, 255), DT_LEFT);
            if (!it->unit) wsprintfA(s, "<  %s  >", *it->val ? "On" : "Off");
            else if (!*it->val && it->val == &g_fps) wsprintfA(s, "<  Monitor (%d)  >", g_refresh);
            else if (!*it->val) wsprintfA(s, "<  Off  >");
            else wsprintfA(s, "<  %d%s  >", *it->val, it->unit);
            text(dc, pad, y, g_pw - pad, s, RGB(255, 224, 110), DT_RIGHT);
        }
        y = g_row * (N_ITEMS + 1) + pad;
        text(dc, pad, y, g_pw - pad, g_changed ? "* Restart the game to apply" : "* Applies after a restart", g_changed ? RGB(255, 170, 90) : RGB(170, 210, 170), DT_LEFT);
        text(dc, pad, y + g_row, g_pw - pad, "Arrow keys or mouse: change", RGB(170, 210, 170), DT_LEFT);
    } else {
        RECT r = { 0, 0, 0, 0 };
        if (g_showfps) wsprintfA(s, "%d FPS", g_now_fps); else s[0] = 0;
        if (hint()) { if (s[0]) lstrcatA(s, "   "); lstrcatA(s, g_keyname); lstrcatA(s, ": mod settings"); }
        DrawTextA(dc, s, -1, &r, DT_CALCRECT | DT_SINGLELINE);
        g_pw = r.right + pad * 2; g_ph = g_row;
        box(dc, 0, 0, g_pw, g_ph, RGB(14, 66, 20));
        text(dc, pad, 0, g_pw, s, RGB(255, 236, 150), DT_LEFT);
    }
    GdiFlush();
    if (SUCCEEDED(IDirect3DTexture9_LockRect(g_tex, 0, &lr, NULL, 0))) {
        for (y = 0; y < g_ph; y++) {
            DWORD *d = (DWORD *)((BYTE *)lr.pBits + y * lr.Pitch), *q = (DWORD *)bits + y * g_tw;
            for (i = 0; i < g_pw; i++) d[i] = q[i] | 0xeb000000;
        }
        IDirect3DTexture9_UnlockRect(g_tex, 0);
    }
    f = SelectObject(dc, f); DeleteObject(f);
    bm = SelectObject(dc, bm); DeleteObject(bm);
    DeleteDC(dc);
}

static void change(int i, int dir)
{
    const Item *it = &g_items[i]; char s[16]; int k, at = -1, best = 0;
    for (k = 0; k < it->n; k++) { if (it->opt[k] == *it->val) at = k; if (it->opt[k] <= *it->val) best = k; }
    if (at < 0) at = best;
    *it->val = it->opt[(at + dir + it->n) % it->n];
    wsprintfA(s, "%d", *it->val);
    WritePrivateProfileStringA("Display", it->key, s, g_ini);
    if (it->restart) g_changed = 1; else apply_live();
    g_dirty = 1;
}

static BOOL pressed(int slot, int vk)
{
    static BYTE was[8]; BOOL now = (ASYNC_KEY(vk) & 0x8000) != 0, hit = now && !was[slot];
    was[slot] = (BYTE)now;
    return hit;
}

static void panel_pos(int mode, int *x, int *y)
{
    if (mode == 2) { *x = (g_bw - g_pw) / 2; *y = (g_bh - g_ph) / 2; }
    else { *x = g_row / 2; *y = g_row * 3 / 2; }
}

static void handle_input(void)
{
    int up, dn, lt, rt, key, esc, lb, rb, x, y, mx, my, row;
    if (!NO_CURSOR && GetForegroundWindow() != *GAME_HWND) return;
    key = pressed(0, g_key); esc = pressed(1, VK_ESCAPE); up = pressed(2, VK_UP); dn = pressed(3, VK_DOWN);
    lt = pressed(4, VK_LEFT); rt = pressed(5, VK_RIGHT); lb = pressed(6, VK_LBUTTON); rb = pressed(7, VK_RBUTTON);
    panel_pos(g_mode, &x, &y);
    mx = MulDiv(*(int *)0x100705c, g_bw, g_lw) - x; my = MulDiv(*(int *)0x1007060, g_bh, g_lh) - y;
    if (mx < 0 || mx >= g_pw || my < 0 || my >= g_ph) mx = my = -1;
    if (key || (!g_open && g_mode == 1 && hint() && lb && my >= 0)) { g_open = !g_open; g_dirty = 1; return; }
    if (!g_open || g_mode != 2) return;
    if (esc) { g_open = 0; g_dirty = 1; return; }
    if (up) g_sel = (g_sel + N_ITEMS - 1) % N_ITEMS;
    if (dn) g_sel = (g_sel + 1) % N_ITEMS;
    if (up || dn) g_dirty = 1;
    if (lt) change(g_sel, -1);
    if (rt) change(g_sel, 1);
    if (my >= 0 && (lb || rb)) {
        if (my < g_row + 4) { g_open = 0; g_dirty = 1; return; }
        row = (my - g_row - g_row / 2) / g_row;
        if (my >= g_row * 3 / 2 && row < N_ITEMS) { g_sel = row; change(row, rb ? -1 : 1); }
    }
}

/* One textured rectangle over the finished frame, in back buffer pixels; leaves no state behind. */
static void draw_quad(IDirect3DDevice9 *d, IDirect3DTexture9 *tex, IDirect3DTexture9 *tex1, IDirect3DPixelShader9 *ps, int x, int y, int w, int h, float u, float v)
{
    struct { float x, y, z, w, u, v; } q[4]; int i;
    D3DVIEWPORT9 vp = { 0, 0, g_bw, g_bh, 0, 1 };
    static const WORD rs[][2] = { { D3DRS_ZENABLE, 0 }, { D3DRS_SRCBLEND, D3DBLEND_SRCALPHA },
        { D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA }, { D3DRS_BLENDOP, D3DBLENDOP_ADD }, { D3DRS_CULLMODE, D3DCULL_NONE }, { D3DRS_ALPHATESTENABLE, 0 },
        { D3DRS_FOGENABLE, 0 }, { D3DRS_STENCILENABLE, 0 }, { D3DRS_SCISSORTESTENABLE, 0 }, { D3DRS_FILLMODE, D3DFILL_SOLID },
        { D3DRS_COLORWRITEENABLE, 15 }, { D3DRS_SEPARATEALPHABLENDENABLE, 0 }, { D3DRS_SRGBWRITEENABLE, 0 }, { D3DRS_CLIPPLANEENABLE, 0 } };
    static const BYTE ts[][2] = { { D3DTSS_COLOROP, D3DTOP_SELECTARG1 }, { D3DTSS_COLORARG1, D3DTA_TEXTURE }, { D3DTSS_ALPHAOP, D3DTOP_SELECTARG1 },
        { D3DTSS_ALPHAARG1, D3DTA_TEXTURE }, { D3DTSS_TEXCOORDINDEX, 0 }, { D3DTSS_TEXTURETRANSFORMFLAGS, 0 } };
    if (!g_sb && FAILED(IDirect3DDevice9_CreateStateBlock(d, D3DSBT_ALL, &g_sb))) { g_sb = NULL; return; }
    for (i = 0; i < 4; i++) {
        q[i].x = x + (i & 1 ? w : 0) - 0.5f; q[i].y = y + (i & 2 ? h : 0) - 0.5f; q[i].z = 0; q[i].w = 1;
        q[i].u = i & 1 ? u : 0; q[i].v = i & 2 ? v : 0;
    }
    if (FAILED(IDirect3DDevice9_BeginScene(d))) return;
    IDirect3DStateBlock9_Capture(g_sb);
    od.SetViewport(d, &vp);
    IDirect3DDevice9_SetVertexShader(d, NULL); IDirect3DDevice9_SetPixelShader(d, ps);
    IDirect3DDevice9_SetRenderState(d, D3DRS_ALPHABLENDENABLE, !ps);
    for (i = 0; i < (int)(sizeof rs / sizeof *rs); i++) IDirect3DDevice9_SetRenderState(d, rs[i][0], rs[i][1]);
    for (i = 0; i < (int)(sizeof ts / sizeof *ts); i++) IDirect3DDevice9_SetTextureStageState(d, 0, ts[i][0], ts[i][1]);
    IDirect3DDevice9_SetTextureStageState(d, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    for (i = 0; i < 2; i++) {
        od.SetSamplerState(d, i, D3DSAMP_MINFILTER, D3DTEXF_POINT); od.SetSamplerState(d, i, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        od.SetSamplerState(d, i, D3DSAMP_MIPFILTER, D3DTEXF_NONE); od.SetSamplerState(d, i, D3DSAMP_SRGBTEXTURE, 0);
        od.SetSamplerState(d, i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); od.SetSamplerState(d, i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    IDirect3DDevice9_SetTexture(d, 0, (IDirect3DBaseTexture9 *)tex);
    if (tex1) IDirect3DDevice9_SetTexture(d, 1, (IDirect3DBaseTexture9 *)tex1);
    od.SetFVF(d, D3DFVF_XYZRHW | D3DFVF_TEX1);
    IDirect3DDevice9_DrawPrimitiveUP(d, D3DPT_TRIANGLESTRIP, 2, q, sizeof *q);
    IDirect3DStateBlock9_Apply(g_sb);
    IDirect3DDevice9_EndScene(d);
}

static void draw_overlay(IDirect3DDevice9 *d)
{
    int x, y, mode, zoo = hint(); static int last_zoo = -1;
    if (!g_bw || !g_on_bb) return;
    if (!o_wnd && *GAME_HWND) o_wnd = (WNDPROC)SetWindowLongA(*GAME_HWND, GWL_WNDPROC, (LONG)wnd_hook);
    apply_zoom();
    apply_near();
    hold_mouse();
    handle_input();
    if (g_refilter) { g_refilter = 0; refilter(d); }
    if (zoo != last_zoo) { last_zoo = zoo; g_dirty = 1; }
    mode = g_open ? 2 : (g_showfps || zoo) ? 1 : 0;
    if (mode != g_mode) { g_mode = mode; g_dirty = 1; }
    if (!mode) return;
    if (!g_tex) {
        g_row = g_bh / 30; g_tw = g_row * 17; g_th = g_row * (N_ITEMS + 4);
        if (FAILED(IDirect3DDevice9_CreateTexture(d, g_tw, g_th, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_tex, NULL))) { g_tex = NULL; return; }
    }
    if (g_dirty) { render_text(mode); g_dirty = 0; }
    panel_pos(mode, &x, &y);
    draw_quad(d, g_tex, NULL, NULL, x, y, g_pw, g_ph, (float)g_pw / g_tw, (float)g_ph / g_th);
}
