/* Developer builds only (build.ps1 -Test), active when ZEMOD_TEST is set in the environment:
 * runs the game in an off-screen window that never takes focus, muted, driven by commands
 * from zemod_test.cmd: goto x y | click | rclick | dik code ms | vk code ms | wait ms | shot name | quit */
static BOOL g_test;
static BYTE t_dik[256], t_vk[256];
static struct { DWORD ofs, data; BYTE mouse; } t_ev[64];
static int t_evn;
int t_nonear;
static int t_lose;
static HRESULT WINAPI t_coop(IDirect3DDevice9 *d) { return t_lose ? D3DERR_DEVICENOTRESET : od.TestCooperativeLevel(d); }
static char t_buf[4096], *t_pos;
static DWORD t_until; static int t_rel_dik, t_rel_vk, t_rel_btn = -1, t_uses;

static void t_push(BYTE mouse, DWORD ofs, DWORD data) { if (t_evn < 64) { t_ev[t_evn].mouse = mouse; t_ev[t_evn].ofs = ofs; t_ev[t_evn++].data = data; } }

static HRESULT t_data(BYTE mouse, DWORD cb, DWORD *ev, DWORD *n, DWORD f)
{
    static DWORD seq; DWORD k = 0; int i, j = 0;
    t_uses |= mouse ? 1 : 2;
    if (!n) return S_OK;
    for (i = 0; i < t_evn; i++) {
        if (t_ev[i].mouse == mouse && k < *n) {
            if (ev) { DWORD *e = (DWORD *)((BYTE *)ev + k * cb); memset(e, 0, cb); e[0] = t_ev[i].ofs; e[1] = t_ev[i].data; e[2] = timeGetTime(); e[3] = ++seq; }
            k++;
            if (!(f & 1)) continue; /* not a peek: consumed */
        }
        t_ev[j++] = t_ev[i];
    }
    t_evn = j; *n = k;
    return S_OK;
}

static HRESULT t_state(BYTE mouse, DWORD cb, BYTE *p)
{
    t_uses |= mouse ? 4 : 8;
    memset(p, 0, cb);
    if (mouse) { if (t_rel_btn >= 0) p[12 + t_rel_btn] = 0x80; }
    else if (cb == 256) memcpy(p, t_dik, 256);
    return S_OK;
}

static HRESULT WINAPI t_ok(void *d) { (void)d; return S_OK; }
static SHORT WINAPI t_keystate(int vk) { return t_vk[vk & 255] ? (SHORT)0x8000 : 0; }
static HWND WINAPI t_nofocus(HWND h) { (void)h; return NULL; }
static BOOL WINAPI t_show(HWND h, int c) { (void)c; return ShowWindow(h, SW_SHOWNOACTIVATE); }
static HWND WINAPI t_create(DWORD ex, LPCSTR c, LPCSTR t, DWORD st, int x, int y, int w, int h, HWND p, HMENU m, HINSTANCE i, LPVOID l)
{
    (void)x; (void)y;
    return CreateWindowExA(ex | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, c, t, st, -12000, 0, w, h, p, m, i, l);
}
static void (__cdecl *o_listener)(int, float);
static int t_gain;
static void __cdecl t_listener(int p, float v) { if (p == 0x100a) t_gain = (int)(v * 1000); o_listener(p, p == 0x100a ? 0.0f : v); }

static void iat(DWORD at, void *fn) { if (writable((void *)at, 4)) *(void **)at = fn; }

static void test_init(void)
{
    char v[8];
    g_test = GetEnvironmentVariableA("ZEMOD_TEST", v, 8) != 0;
    if (!g_test) return;
    iat(0x8a72d4, t_create); iat(0x8a7304, t_show); iat(0x8a72c4, t_nofocus); iat(0x8a72cc, t_nofocus); iat(0x8a731c, t_keystate);
    o_listener = o_listenerf; o_listenerf = t_listener;
    if (GetEnvironmentVariableA("ZEMOD_WATER", v, 8)) { /* best water in the main menu, which normally forces the plain one */
        static BYTE level; BYTE *c = (BYTE *)0x401000, *end = (BYTE *)0x8a6000; int k = 0;
        level = v[0] - '0';
        if (writable(c, end - c)) for (; c < end; c++)
            if (c[0] == 0x0f && c[1] == 0xbe && *(DWORD *)(c + 3) == 0x10163f6) { *(DWORD *)(c + 3) = (DWORD)&level; k++; }
        logf1("water: %d readers\r\n", k, 0);
    }
    logf1("test mode\r\n", 0, 0);
}

static void keep_frame(IDirect3DDevice9 *d);
static int t_num(void) { int v = 0; while (*t_pos == ' ') t_pos++; while (*t_pos >= '0' && *t_pos <= '9') v = v * 10 + *t_pos++ - '0'; return v; }

static void t_shot(IDirect3DDevice9 *d, const char *name)
{
    char p[MAX_PATH]; IDirect3DSurface9 *r = NULL, *m = NULL; D3DSURFACE_DESC a; D3DLOCKED_RECT l; HANDLE f; DWORD n; int y;
    BYTE h[54];
    IDirect3DSurface9_GetDesc(g_bb, &a);
    if (SUCCEEDED(od.CreateRenderTarget(d, a.Width, a.Height, D3DFMT_X8R8G8B8, 0, 0, FALSE, &r, NULL)) &&
        SUCCEEDED(od.CreateOffscreenPlainSurface(d, a.Width, a.Height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &m, NULL)) &&
        (keep_frame(d), SUCCEEDED(od.StretchRect(d, g_copy, NULL, r, NULL, D3DTEXF_NONE))) && SUCCEEDED(od.GetRenderTargetData(d, r, m)) &&
        SUCCEEDED(IDirect3DSurface9_LockRect(m, &l, NULL, D3DLOCK_READONLY))) {
        memset(h, 0, 54);
        h[0] = 'B'; h[1] = 'M'; *(DWORD *)(h + 2) = 54 + a.Width * a.Height * 4; h[10] = 54; h[14] = 40;
        *(int *)(h + 18) = a.Width; *(int *)(h + 22) = -(int)a.Height; h[26] = 1; h[28] = 32;
        lstrcpynA(p, g_dir, MAX_PATH); lstrcatA(p, "zemod_test\\"); lstrcatA(p, name); lstrcatA(p, ".bmp");
        f = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        WriteFile(f, h, 54, &n, NULL);
        for (y = 0; y < (int)a.Height; y++) WriteFile(f, (BYTE *)l.pBits + y * l.Pitch, a.Width * 4, &n, NULL);
        CloseHandle(f); IDirect3DSurface9_UnlockRect(m);
    } else logf1("shot failed: device %x, video memory %d MB\r\n", IDirect3DDevice9_TestCooperativeLevel(d), IDirect3DDevice9_GetAvailableTextureMem(d) >> 20);
    if (r) IDirect3DSurface9_Release(r);
    if (m) IDirect3DSurface9_Release(m);
}

static BOOL t_word(const char *w)
{
    char *p = t_pos;
    while (*w) if (*p++ != *w++) return FALSE;
    t_pos = p;
    return TRUE;
}

/* "trace n": log time (us) and camera position of the next n frames */
static struct { DWORD us; float x, y; } t_tr[1200]; static int t_trn, t_trmax;
static void t_trace(void)
{
    LARGE_INTEGER c, f; BYTE *cam; int i;
    if (!t_trmax) return;
    cam = *(BYTE **)(VIEW3D + 4); QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f);
    t_tr[t_trn].us = (DWORD)c.LowPart / (DWORD)(f.LowPart / 1000000); /* 10 MHz clock */
    if (cam) { t_tr[t_trn].x = *(float *)(cam + 0xa4); t_tr[t_trn].y = *(float *)(cam + 0xa8); }
    if (++t_trn < t_trmax) return;
    for (i = 0; i < t_trn; i++) { logf1("T %u", t_tr[i].us, 0); logf1(" %x %x\r\n", *(int *)&t_tr[i].x, *(int *)&t_tr[i].y); }
    t_trn = t_trmax = 0;
}

static void test_tick(IDirect3DDevice9 *d)
{
    static BOOL active; static DWORD poll; DWORD now = timeGetTime(), n; char p[MAX_PATH]; HANDLE f;
    if (!g_test) return;
    t_trace();
    if (!active) { active = TRUE; SendMessageA(*GAME_HWND, WM_ACTIVATEAPP, 1, 0); }
    if ((int)(now - t_until) < 0) return;
    if (t_rel_btn >= 0) { t_push(1, 12 + t_rel_btn, 0); t_vk[1 + t_rel_btn] = 0; t_rel_btn = -1; t_until = now + 60; return; }
    if (t_rel_dik) { t_push(0, t_rel_dik, 0); t_dik[t_rel_dik] = 0; t_rel_dik = 0; }
    if (t_rel_vk) { t_vk[t_rel_vk] = 0; t_rel_vk = 0; t_until = now + 60; return; }
    if (!t_pos || !*t_pos) {
        if (now - poll < 60) return;
        poll = now; path_in_dir(p, "zemod_test.cmd");
        f = CreateFileA(p, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE) return;
        ReadFile(f, t_buf, sizeof t_buf - 1, &n, NULL); CloseHandle(f); t_buf[n] = 0; t_pos = t_buf; t_until = now;
        DeleteFileA(p);
    }
    while (*t_pos == ';' || *t_pos == ' ' || *t_pos == '\r' || *t_pos == '\n') t_pos++;
    if (!*t_pos) return;
    if (t_word("goto")) { int x = t_num(), y = t_num(); *(int *)0x100705c = x; *(int *)0x1007060 = y; t_push(1, 0, 1); t_push(1, 0, (DWORD)-1); }
    else if (t_word("dikdn")) { int k = t_num(); t_push(0, k, 0x80); t_dik[k & 255] = 0x80; t_until = now + 60; }
    else if (t_word("dikup")) { int k = t_num(); t_push(0, k, 0); t_dik[k & 255] = 0; t_until = now + 60; }
    else if (t_word("lose")) t_lose = 1;
    else if (t_word("near")) t_nonear = !t_num();
    else if (t_word("rdown")) t_push(1, 13, 0x80);
    else if (t_word("rup")) t_push(1, 13, 0);
    else if (t_word("mdown")) { t_push(1, 14, 0x80); }
    else if (t_word("mup")) { t_push(1, 14, 0); }
    else if (t_word("zoomin")) t_push(1, 8, (DWORD)120 * t_num());
    else if (t_word("wheel")) { t_push(1, 8, (DWORD)-120 * t_num()); }
    else if (t_word("click")) { t_rel_btn = 0; t_vk[1] = 1; t_push(1, 12, 0x80); t_until = now + 120; }
    else if (t_word("rclick")) { t_rel_btn = 1; t_vk[2] = 1; t_push(1, 13, 0x80); t_until = now + 120; }
    else if (t_word("dik")) { t_rel_dik = t_num() & 255; t_dik[t_rel_dik] = 0x80; t_push(0, t_rel_dik, 0x80); t_until = now + t_num(); }
    else if (t_word("vk")) { t_rel_vk = t_num() & 255; t_vk[t_rel_vk] = 1; t_until = now + t_num(); }
    else if (t_word("wait")) t_until = now + t_num();
    else if (t_word("shot")) { char nm[32]; int i = 0; while (*t_pos == ' ') t_pos++; while (*t_pos > ' ' && *t_pos != ';' && i < 31) nm[i++] = *t_pos++; nm[i] = 0; t_shot(d, nm); logf1("input used %x\r\n", t_uses, 0); }
    else if (t_word("wheelup")) t_push(1, 8, 120);
    else if (t_word("zoomin")) t_push(1, 8, (DWORD)120 * t_num());
    else if (t_word("wheel")) t_push(1, 8, (DWORD)-120);
    else if (t_word("away")) { g_away = t_num(); apply_focus(); logf1("away %d, volume x1000 %d\r\n", g_away, t_gain); }
    else if (t_word("cam")) { BYTE *c = *(BYTE **)(VIEW3D + 4); logf1("cam distance %d of %d\r\n", c ? (int)*(float *)(c + 0xbc) : -1, (int)*(float *)0x102e318); }
    else if (t_word("state")) { logf1("state: grass %d (base %d)", (int)(*(float *)GRASS), (int)g_grass_base); logf1(" ramp mid %d on %d\r\n", g_ramp_set ? g_ramp.green[128] : -1, g_ramp_on); }
    else if (t_word("fps")) logf1("fps %d\r\n", g_now_fps, 0);
    else if (t_word("trace")) { t_trmax = t_num(); if (t_trmax > 1200) t_trmax = 1200; t_trn = 0; }
    else if (t_word("quit")) { TerminateProcess(GetCurrentProcess(), 0); }
    while (*t_pos && *t_pos != ';' && *t_pos != '\n') t_pos++;
}
