/* zemod: Zoo Empire widescreen / high-FPS mod.
 * Loaded as DINPUT8.dll (see main.c). Patches ze.exe in memory only; the file on disk is untouched.
 *
 * All addresses here are those of version 1.21. For other versions build.ps1 replaces them using
 * addr_*.txt and compiles this file again; each copy exports its own zemod_init and zemod_input. */
#include <windows.h>

#define MODE1      ((int *)(0x94c1f8 + 0x70)) /* layout preset 1: 1024x768 */
#define FPS_PUSH   ((BYTE *)0x49e292)         /* push 30 / push 30 / mov ecx / call SetRate */
#define FPS_CALL   ((BYTE *)0x49e29b)
#define SETRATE    0x5c4b90
#define GAME_HWND  ((HWND *)0xfd4030)
#define IAT_SETWINDOWPOS ((void **)0x8a7308)

typedef void (__attribute__((thiscall)) *SetRate_t)(void *, int, int, int, DWORD);

static char g_dir[MAX_PATH], g_ini[MAX_PATH];
#define VERSION "1.2"
static int g_fps, g_fill = 1, g_fonts = 1;
static HANDLE g_log = INVALID_HANDLE_VALUE;

/* gcc may emit calls to these even in freestanding mode */
void *memset(void *d, int c, size_t n) { volatile char *p = d; while (n--) *p++ = (char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { void *r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory"); return r; }

static void logf1(const char *fmt, int a, int b)
{
    char buf[256]; DWORD n;
    if (g_log == INVALID_HANDLE_VALUE) return;
    n = wsprintfA(buf, fmt, a, b);
    WriteFile(g_log, buf, n, &n, NULL);
}

static void path_in_dir(char *out, const char *name)
{
    lstrcpynA(out, g_dir, MAX_PATH);
    lstrcatA(out, name);
}

/* Borderless fullscreen: window covers the monitor, backbuffer matches it (see d3dhook.h). */
static BOOL fill_monitor(HWND h)
{
    MONITORINFO mi;
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoA(MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY), &mi)) return FALSE;
#ifdef TESTMODE
    { char v[4]; if (GetEnvironmentVariableA("ZEMOD_TEST", v, 4)) return SetWindowPos(h, HWND_BOTTOM, -12000, 0, mi.rcMonitor.right - mi.rcMonitor.left,
        mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_SHOWWINDOW | SWP_FRAMECHANGED | SWP_NOACTIVATE); }
#endif
    return SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                        mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_SHOWWINDOW | SWP_FRAMECHANGED);
}

static BOOL WINAPI SetWindowPos_hook(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags)
{
    if (g_fill && h == *GAME_HWND) return fill_monitor(h);
    return SetWindowPos(h, after, x, y, cx, cy, flags);
}

static int writable(void *p, DWORD n)
{
    DWORD old;
    return VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old);
}

#include "d3dhook.h"

/* Main loop frame cap: replaces the hardcoded 30/30 arguments. */
static void __attribute__((thiscall)) set_rate_hook(void *self, int logic, int draw, int skip, DWORD now)
{
    (void)logic; (void)draw;
    if (g_fonts) swap_fonts();
    if (g_fill && *GAME_HWND) fill_monitor(*GAME_HWND); /* again, now that the device exists */
    ((SetRate_t)SETRATE)(self, fps_limit(), fps_limit(), skip, now);
    ((int *)self)[2] = ((int *)self)[4] = 1; /* interval: pace() does the waiting */
}

static void patch_layout(int w, int h)
{
    int *m = MODE1;
    if (m[0] != 1 || m[1] != 1024 || m[2] != 768) { logf1("layout: unknown exe, skipped\r\n", 0, 0); return; }
    if (!writable(m, 0x70)) return;
    m[1] = w;        m[2] = h;
    m[6] = w - 1;    m[7] = h - 1;
    m[12] = w - 1;   m[13] = h - 1;  m[14] = w;  m[15] = h;
    m[16] += w - 1024; m[17] += h - 768; m[18] += w - 1024; m[19] += h - 768;
    m[24] = w - 1;   m[25] = h - 1;  m[26] = w;  m[27] = h;
    logf1("layout: %dx%d\r\n", w, h);
}

static void patch_fps(void)
{
    BYTE *p = FPS_PUSH, *c = FPS_CALL;
    if (p[0] != 0x6a || p[1] != 30 || p[2] != 0x6a || p[3] != 30 || c[0] != 0xe8 ||
        *(int *)(c + 1) != SETRATE - (int)(c + 5)) { logf1("fps: unknown exe, skipped\r\n", 0, 0); return; }
    if (!writable(c, 5)) return;
    *(int *)(c + 1) = (int)set_rate_hook - (int)(c + 5);
    FlushInstructionCache(GetCurrentProcess(), c, 5);
    logf1("fps: limit %d, monitor %d Hz\r\n", fps_limit(), g_refresh);
}

/* Screens with fixed positions made for a 1024-wide layout: move them to the centre. */
static void shift16(DWORD at, DWORD insn, short old, int dx)
{
    BYTE *p = (BYTE *)at; short *v = (short *)(p + 4);
    if (*(DWORD *)p == insn && *v == old && writable(p, 6)) *v = (short)(old + dx);
}

/* Setup code of the in-game bars: mov word [reg+field], constant. Shift every X position,
 * leave Y positions, widths and heights (listed in skip) alone. */
static void shift_fields(DWORD from, DWORD to, const WORD *skip, int dx)
{
    BYTE *p, *end = (BYTE *)to; int i, n = 0;
    if (!writable((void *)from, to - from)) return;
    for (p = (BYTE *)from; p < end; p++) {
        short *v; DWORD f;
        if (p[0] != 0x66 || p[1] != 0xc7) continue;
        if ((p[2] & 0xf8) == 0x40) { f = p[3]; v = (short *)(p + 4); }
        else if ((p[2] & 0xf8) == 0x80) { f = *(DWORD *)(p + 3); v = (short *)(p + 7); }
        else continue;
        for (i = 0; skip[i] && skip[i] != f; i++) ;
        if (!skip[i]) { *v = (short)(*v + dx); n++; }
        p = (BYTE *)v + 1;
    }
    logf1("bar: moved %d positions by %d\r\n", n, dx);
}

static void patch_bars(int w)
{
    static const WORD bottom[] = { 0x7, 0xb, 0x600e, 0x605e, 0x6060, 0x6062, 0x6064, 0x6082, 0x6084, 0x6090, 0 };
    static const WORD top[] = { 0x7, 0xb, 0x1d6c, 0x1d7a, 0x1d7c, 0x1d7e, 0 };
    int dx = (w - 1024) / 2, *last = (int *)0x740342;
    if (*(DWORD *)0x67adf1 != 0x0540c766 || *(DWORD *)0x740051 != 0x0541c766) return;
    shift_fields(0x67adee, 0x67b0f6, bottom, dx);
    shift_fields(0x74004e, 0x740156, top, dx);
    if (*last == 0x29b && writable(last, 4)) *last += dx; /* rightmost top button */
}

static void patch_menu(int w)
{
    int dx = (w - 1024) / 2;
    int *logo = (int *)0x6c18a9;
    shift16(0x6c110f, 0x0542c766, 0x16e, dx); /* main menu box */
    if (*(BYTE *)0x6c18a7 == 0x81 && *logo == 0x98 && writable(logo, 4)) *logo += dx;
}

/* Panels the game right-aligns with "add reg, 772 + (1024x768 ? 224 : 0)". */
static void shift_right(DWORD at, int w)
{
    BYTE *p = (BYTE *)at + 4; int *v; /* skip neg, sbb */
    p += p[0] == 0x25 ? 5 : 6;
    v = (int *)(p[0] == 0x05 ? p + 1 : p + 2);
    if (*v == 0x304 && writable(v, 4)) *v += w - 1024; else logf1("panel at %x: unknown exe, skipped\r\n", at, 0);
}

/* Full-screen pages (new career, free game) are fixed 1024 wide at x = 0. Shift everything they
 * draw to the centre, and give them the mouse in their own coordinates. */
typedef int (__attribute__((thiscall)) *Page_t)(void *);
typedef int (__attribute__((thiscall)) *Page1_t)(void *, int); /* update */
int page_shift;
static Page_t o_page[21];
static int g_page_dx;

static int page_call(int i, void *self, int arg)
{
    int k, r, was = page_shift, d = g_page_dx - was; int *x = (int *)0x100705c;
    /* cursor, and the press and release position of each mouse button */
    #define MOVE_MOUSE(n) do { *x += (n); for (k = 0; k < 4; k++) *(int *)(0x10075a0 + 0x1c * k) += (n), *(int *)(0x10075a8 + 0x1c * k) += (n); } while (0)
    MOVE_MOUSE(-d); page_shift = g_page_dx;
    if (i < 18 && i % 3 == 1 && (((BYTE *)self)[0x22] & 4)) g_page_seen = g_page_dx; /* visible page drawn */
    r = i % 3 || i >= 18 ? o_page[i](self) : ((Page1_t)o_page[i])(self, arg);
    page_shift = was; MOVE_MOUSE(d);
    return r;
}
#define PAGE(i) static int __attribute__((thiscall)) page##i(void *s) { return page_call(i, s, 0); }
#define PAGE_UPDATE(i) static int __attribute__((thiscall)) page##i(void *s, int a) { return page_call(i, s, a); }
PAGE_UPDATE(0) PAGE(1) PAGE(2) PAGE_UPDATE(3) PAGE(4) PAGE(5) PAGE_UPDATE(6) PAGE(7) PAGE(8) PAGE_UPDATE(9) PAGE(10) PAGE(11) PAGE_UPDATE(12) PAGE(13) PAGE(14) PAGE_UPDATE(15) PAGE(16) PAGE(17)
/* second drawing pass of the free game and career pages, called directly */
#define PAGE_TOP(i) static int __attribute__((thiscall)) page##i(void *s) { return page_call(i, s, 0); }
PAGE_TOP(18) PAGE_TOP(19) PAGE_TOP(20)

/* The game queues its sprites, so the shift is applied where they are queued (x0, x1, clip). */
DWORD sprite_next = 0x63d9ce, line_next = 0x63d2ac;
void sprite_hook(void), line_hook(void);
__asm__(".globl _sprite_hook, _line_hook\n"
"_sprite_hook:\n pushl %eax\n movl _page_shift, %eax\n addw %ax, 8(%esp)\n addw %ax, 16(%esp)\n"
" cmpw $-1, 64(%esp)\n je 1f\n addw %ax, 64(%esp)\n1: cmpw $-1, 72(%esp)\n je 2f\n addw %ax, 72(%esp)\n2: popl %eax\n"
" pushl %ebp\n movl %esp, %ebp\n subl $0x140, %esp\n jmp *_sprite_next\n"
"_line_hook:\n pushl %eax\n movl _page_shift, %eax\n addw %ax, 8(%esp)\n addw %ax, 16(%esp)\n popl %eax\n"
" pushl %ebp\n movl %esp, %ebp\n subl $0xb0, %esp\n jmp *_line_next\n");

static void hook_entry(DWORD at, DWORD frame, void (*fn)(void))
{
    BYTE *p = (BYTE *)at; /* push ebp / mov ebp,esp / sub esp,frame */
    if (*(DWORD *)p != 0x81ec8b55 || p[4] != 0xec || *(DWORD *)(p + 5) != frame || !writable(p, 9)) { logf1("draw %x: skipped\r\n", at, 0); return; }
    p[0] = 0xe9; *(int *)(p + 1) = (int)fn - (int)(p + 5);
}

static void patch_pages(int w)
{
    static const struct { DWORD slot, fn; Page_t hook; } t[] = {
        { 0x8ac30c, 0x69b7d3, (Page_t)page0 }, /* free game update */
        { 0x8ac310, 0x69c80d, page1 }, /* free game draw */
        { 0x8ac314, 0x69f8db, page2 }, /* free game input */
        { 0x8ac58c, 0x716e4e, (Page_t)page3 }, /* new career update */
        { 0x8ac590, 0x717087, page4 }, /* new career draw */
        { 0x8ac594, 0x717475, page5 }, /* new career input */
        { 0x8ac22c, 0x688c3c, (Page_t)page6 }, /* its attributes update */
        { 0x8ac230, 0x68991c, page7 }, /* its attributes draw */
        { 0x8ac234, 0x68a56f, page8 }, /* its attributes input */
        { 0x8ac12c, 0x64ff50, (Page_t)page9 }, /* its character update */
        { 0x8ac130, 0x64ff5f, page10 }, /* its character draw */
        { 0x8ac134, 0x64ff6c, page11 }, /* its character input */
        { 0x8ac10c, 0x71cde7, (Page_t)page12 }, /* 71cb20 page update */
        { 0x8ac110, 0x71cf20, page13 }, /* 71cb20 page draw */
        { 0x8ac114, 0x71d026, page14 }, /* 71cb20 page input */
        { 0x8ac2ac, 0x68fcdb, (Page_t)page15 }, /* 68fb30 page update */
        { 0x8ac2b0, 0x68fd28, page16 }, /* 68fb30 page draw */
        { 0x8ac2b4, 0x690958, page17 }, /* 68fb30 page input */
    };
    int i;
    g_page_dx = (w - 1024) / 2;
    hook_entry(0x63d9c5, 0x140, sprite_hook);
    hook_entry(0x63d2a3, 0xb0, line_hook);
    for (i = 0; i < 18; i++) {
        DWORD *v = (DWORD *)t[i].slot;
        if (*v == t[i].fn && writable(v, 4)) { o_page[i] = (Page_t)*v; *v = (DWORD)t[i].hook; }
        else logf1("page %x: skipped\r\n", t[i].slot, 0);
    }
    {
        static const struct { DWORD call, fn; Page_t hook; } c[] = {
            { 0x58e9a6, 0x69f602, page18 }, { 0x58e9b0, 0x718239, page19 }, { 0x58e9ce, 0x71854f, page20 } };
        for (i = 0; i < 3; i++) {
            BYTE *p = (BYTE *)c[i].call;
            if (p[0] == 0xe8 && *(int *)(p + 1) == (int)(c[i].fn - (c[i].call + 5)) && writable(p, 5)) {
                o_page[18 + i] = (Page_t)c[i].fn; *(int *)(p + 1) = (int)c[i].hook - (int)(p + 5);
            } else logf1("page call %x: skipped\r\n", c[i].call, 0);
        }
    }
}

/* Options and save/load windows: fixed in the top left corner, over the logo in the main menu. */
static void center_panel(DWORD from, DWORD to, int oldx, int oldy, int x, int y)
{
    BYTE *p; short *v;
    if (!writable((void *)from, to - from)) return;
    for (p = (BYTE *)from; p < (BYTE *)to; p++) {
        if (p[0] != 0x66 || p[1] != 0xc7 || (p[2] & 0xf8) != 0x40) continue;
        v = (short *)(p + 4);
        if ((p[3] == 0x5 || p[3] == 0x15) && *v == oldx) *v = (short)x;
        else if ((p[3] == 0x7 || p[3] == 0x17) && *v == oldy) *v = (short)y;
        p += 5;
    }
}

/* Camera scroll, drag and rotate: every frame restarts a 200 ms glide towards "speed * frame time",
 * so frame time counts twice and high FPS crawls. Use the original 33 ms step instead. */
static DWORD g_step = 33;
static void patch_camera(void)
{
    static const DWORD at[] = { 0x58ef68, 0x58ef8a, 0x58f507, 0x58f526, 0x6a150c, 0x6a152e, 0x6a1851, 0x6a186f };
    int i;
    for (i = 0; i < 8; i++) {
        DWORD *v = (DWORD *)at[i];
        if (*v == 0xfd4056 && writable(v, 4)) *v = (DWORD)&g_step; else logf1("camera %x: skipped\r\n", at[i], 0);
    }
}

/* The glide moves by whole milliseconds, which is uneven at high FPS (5, 6, 6, 5...). Right after a
 * restart, that is while scrolling, scale the step to the real frame time. */
#define GLIDE_AT 0x411431 /* mov eax, [edx+0x88] with edx = glide */
void glide_fix(float *g)
{
    DWORD dt = *(DWORD *)0xfd4056, t = *(DWORD *)0xfd4052 - *(DWORD *)&g[0x9c / 4];
    if (dt && t == dt && dt < 60 && g[0x98 / 4] < 1.0f && g_dt > 0 && g_dt < 60) g[0x98 / 4] *= (float)(g_dt / dt);
}
void glide_hook(void);
__asm__(".globl _glide_hook\n_glide_hook:\n pushal\n pushl %edx\n call _glide_fix\n addl $4, %esp\n popal\n movl 0x88(%edx), %eax\n ret\n");

static void patch_glide(void)
{
    BYTE *p = (BYTE *)GLIDE_AT;
    if (*(WORD *)p != 0x828b || *(DWORD *)(p + 2) != 0x88 || !writable(p, 6)) { logf1("glide: skipped\r\n", 0, 0); return; }
    p[0] = 0xe8; *(int *)(p + 1) = (int)glide_hook - (int)(p + 5); p[5] = 0x90;
}

/* Middle button: grab the ground and move the camera with it. Runs inside the game's own scrolling code
 * (local variables: scroll amounts at ebp-8 and ebp-12, the view at ebp-0x5c). */
#define DRAG_AT 0x58ed48 /* fld [ebp-8] / fcomp 0 */
#define MOUSE_MIDDLE (*(int *)0x1007070)
#define MOUSE_SCHEME (*(signed char *)0xf4a3a1) /* 2: the game rotates the camera with the middle button */
int drag_camera(BYTE *view)
{
    static int on, px, py; float c[16], k, si, co; int x = *(int *)0x100705c, y = *(int *)0x1007060, dx = px - x, dy = py - y;
    BYTE *cam = *(BYTE **)(view + 4), *glide = *(BYTE **)(view + 8);
    if (!MOUSE_MIDDLE || !g_drag || g_open || MOUSE_SCHEME == 2 || !cam || !glide) { on = 0; return 0; }
    px = x; py = y;
    if (!on) { on = 1; return 1; }
    if (!dx && !dy) return 1;
    memcpy(c, cam + 0xa0, 40); /* 1, 2: ground point looked at, 5: angle, 7: distance, 8: field of view */
    __asm__("fsincos" : "=t"(co), "=u"(si) : "0"(c[8] * 0.5f));
    k = 1.5f * c[7] * si / co / g_lh; /* ground units per pixel mid-screen; the field of view is that of a 4:3 width */
    __asm__("fsincos" : "=t"(co), "=u"(si) : "0"(c[5]));
#ifdef TESTMODE
    logf1("drag: angle %d dist %d", (int)(c[5] * 1000), (int)c[7]); logf1(" fov %d %d", (int)(c[8] * 1000), (int)(c[9] * 1000)); logf1(" move %d %d\r\n", dx, dy);
#endif
    if (si < 0) si = -si;
    if (si < 0.3f) si = 0.3f;
    ((void (__attribute__((thiscall)) *)(void *, float, float))0x62dbfb)(c, dx * k, dy * k / si);
    ((void (__attribute__((thiscall)) *)(void *, void *))0x59470d)(view, c); /* keep inside the zoo */
    ((void (__attribute__((thiscall)) *)(void *, void *, void *))0x411641)(glide, cam + 0xa0, c);
    *(int *)(glide + 0x7c) = 1; /* ms: at once */
    return 1;
}
void drag_hook(void);
__asm__(".globl _drag_hook\n_drag_hook:\n pushal\n pushl -0x5c(%ebp)\n call _drag_camera\n addl $4, %esp\n testl %eax, %eax\n je 1f\n"
" movl $0, -8(%ebp)\n movl $0, -12(%ebp)\n1: popal\n pushl $0\n flds -8(%ebp)\n fcomps (%esp)\n leal 4(%esp), %esp\n ret\n");

static void patch_drag(void)
{
    BYTE *p = (BYTE *)DRAG_AT;
    if (*(DWORD *)p != 0xd8f845d9 || p[4] != 0x1d || !writable(p, 9)) { logf1("drag: skipped\r\n", 0, 0); return; }
    p[0] = 0xe8; *(int *)(p + 1) = (int)drag_hook - (int)(p + 5); *(DWORD *)(p + 5) = 0x90909090;
}

/* The game's own screenshot (Alt+C) keeps one row in a buffer for 1024 pixels and crashed with wider screens.
 * It also did not pad the rows to 4 bytes, so at widths like 1366 the picture came out broken. */
static BYTE shot_row[16384 * 3 + 16];
void shot_pad(void);
__asm__(".globl _shot_pad\n_shot_pad:\n movl -0x40(%ebp), %edx\n leal 3(%edx,%edx,2), %edx\n andl $-4, %edx\n ret\n");
static void patch_shot(void)
{
    static const DWORD at[] = { 0x62a884, 0x62a8dc, 0x62aa16 }; int i;
    for (i = 0; i < 3; i++) { BYTE *p = (BYTE *)at[i]; if (p[0] != 0x8d || (p[1] & 0xc7) != 0x85 || *(int *)(p + 2) != -0xd68) return; }
    for (i = 0; i < 3; i++) { BYTE *p = (BYTE *)at[i]; if (!writable(p, 6)) return;
        p[0] = 0xb8 + (p[1] >> 3 & 7); *(DWORD *)(p + 1) = (DWORD)shot_row; p[5] = 0x90; }
    { BYTE *p = (BYTE *)0x62a86c; if (*(DWORD *)p == 0x6bc0558b && writable(p, 6)) { p[0] = 0xe8; *(int *)(p + 1) = (int)shot_pad - (int)(p + 5); p[5] = 0x90; } }
}

#include "polish.h"

#ifdef PERSONAL
#include "personal.h" /* your own additions: defines patch_personal(); ignored by git */
#endif

/* Water reflections are drawn into 512x512 textures: push 512 / push 512. */
#define WATER_TEX 0x5775a9
static void patch_water(void)
{
    BYTE *p = (BYTE *)WATER_TEX;
    if (p[0] != 0x68 || *(int *)(p + 1) != 512 || p[5] != 0x68 || *(int *)(p + 6) != 512 || !writable(p, 10)) { logf1("water: skipped\r\n", 0, 0); return; }
    *(int *)(p + 1) = *(int *)(p + 6) = 1024;
}

/* The game selects its display mode from VIDEO.DAT (width, height, bpp, refresh, flag). */
static void sync_video_dat(int w, int h)
{
    char p[MAX_PATH]; int v[4]; DWORD n; HANDLE f;
    path_in_dir(p, "VIDEO.DAT");
    f = CreateFileA(p, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { /* never configured: width, height, bits, refresh rate, full screen */
        BYTE d[17]; int *q = (int *)d;
        q[0] = w; q[1] = h; q[2] = 32; q[3] = g_hz = g_refresh; d[16] = 1;
        f = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) { WriteFile(f, d, 17, &n, NULL); CloseHandle(f); logf1("VIDEO.DAT: created\r\n", 0, 0); }
        return;
    }
    if (ReadFile(f, v, 16, &n, NULL) && n == 16) {
        g_hz = v[3]; /* our extra display mode must report the same refresh rate */
        if (v[0] != w || v[1] != h) {
        v[0] = w; v[1] = h;
        SetFilePointer(f, 0, NULL, FILE_BEGIN);
        WriteFile(f, v, 8, &n, NULL);
        logf1("VIDEO.DAT: set to %dx%d\r\n", w, h);
        }
    }
    CloseHandle(f);
}

/* Crash details for bug reports. */
static LONG WINAPI on_crash(EXCEPTION_POINTERS *e)
{
    MEMORY_BASIC_INFORMATION m; char name[MAX_PATH]; DWORD at = (DWORD)e->ExceptionRecord->ExceptionAddress, *sp = (DWORD *)e->ContextRecord->Esp, k; int i, n = 0;
    name[0] = 0; m.AllocationBase = 0;
    if (VirtualQuery((void *)at, &m, sizeof m)) GetModuleFileNameA(m.AllocationBase, name, MAX_PATH);
    logf1("CRASH: code %x at %x", e->ExceptionRecord->ExceptionCode, at); logf1(" (+%x) in ", at - (DWORD)m.AllocationBase, 0);
    for (i = lstrlenA(name); i > 0 && name[i - 1] != '\\'; i--) ; /* file name only: the path may be private */
    if (g_log != INVALID_HANDLE_VALUE) WriteFile(g_log, name + i, lstrlenA(name + i), &k, NULL);
    logf1("\r\n  stack:", 0, 0);
    for (i = 0; i < 400 && n < 12 && !IsBadReadPtr(sp + i, 4); i++) if (sp[i] > 0x401000 && sp[i] < 0x8a6000) { logf1(" %x", sp[i], 0); n++; }
    logf1("\r\n", 0, 0);
    return EXCEPTION_CONTINUE_SEARCH;
}

void zemod_init(HINSTANCE self)
{
    char ini[MAX_PATH], log[MAX_PATH]; int i, w, h;
    BOOL (WINAPI *dpi)(HANDLE);

    i = GetModuleFileNameA(self, g_dir, MAX_PATH);
    while (i > 0 && g_dir[i - 1] != '\\') i--;
    g_dir[i] = 0;
    path_in_dir(ini, "zemod.ini");
    path_in_dir(log, "zemod.log");
    lstrcpynA(g_ini, ini, MAX_PATH);

    /* Only touch the game itself, not the launcher or settings tool. */
    if ((DWORD)GetModuleHandleA(NULL) != 0x400000 || IsBadReadPtr(MODE1, 0x70) || IsBadReadPtr(FPS_PUSH, 16)) return;
    g_log = CreateFileA(log, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);

    /* Real pixels instead of a DPI-stretched window. */
    dpi = (void *)GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDpiAwarenessContext");
    if (!dpi || !dpi((HANDLE)-4)) SetProcessDPIAware();
    timeBeginPeriod(1);

    logf1("zemod " VERSION "\r\n", 0, 0);
    SetUnhandledExceptionFilter(on_crash);
    {
        HDC dc = GetDC(NULL); int hz = GetDeviceCaps(dc, VREFRESH);
        ReleaseDC(NULL, dc);
        if (hz >= 30 && hz <= 500) g_refresh = hz;
    }
    w = GetPrivateProfileIntA("Display", "Width", 0, ini);
    h = GetPrivateProfileIntA("Display", "Height", 768, ini);
    g_fps = GetPrivateProfileIntA("Display", "FPS", 0, ini);
    if (h < 768 || h > 4320) h = 768;
    if (w < 1024 || w > 8192) { /* automatic: the shape of the main monitor */
        w = (MulDiv(h, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)) + 1) & ~1;
        if (w < 1024) w = 1024;
    }
    if (g_fps && g_fps < 30) g_fps = 30;
    if (g_fps > 500) g_fps = 500;
    set_key(GetPrivateProfileIntA("Display", "MenuKey", VK_INSERT, ini));

    g_aniso = GetPrivateProfileIntA("Display", "Anisotropy", 16, ini);
    g_msaa = GetPrivateProfileIntA("Display", "Antialiasing", 4, ini);
    g_fonts = GetPrivateProfileIntA("Display", "SharpFonts", 1, ini);
    g_showfps = GetPrivateProfileIntA("Display", "ShowFPS", 0, ini);
    g_view = GetPrivateProfileIntA("Display", "ViewDistance", 200, ini);
    g_grass = GetPrivateProfileIntA("Display", "GrassDistance", 150, ini);
    if (g_view < 50 || g_view > 400) g_view = 100;
    if (g_grass < 50 || g_grass > 300) g_grass = 100;
    g_zoom = GetPrivateProfileIntA("Display", "ZoomOut", 150, ini);
    if (g_zoom < 100 || g_zoom > 300) g_zoom = 100;
    g_zspeed = GetPrivateProfileIntA("Display", "ZoomSpeed", 100, ini);
    if (g_zspeed < 10 || g_zspeed > 500) g_zspeed = 100;
    g_drag = GetPrivateProfileIntA("Display", "MiddleDrag", 1, ini);
    g_quiet = GetPrivateProfileIntA("Display", "QuietInBackground", 1, ini);
    g_lock = GetPrivateProfileIntA("Display", "KeepMouse", 1, ini);
    o_listenerf = *(void **)0x8a724c;
    if (writable((void *)0x8a724c, 4)) *(void **)0x8a724c = (void *)h_listenerf;
    g_vsync = GetPrivateProfileIntA("Display", "VSync", 1, ini);
    g_wide = GetPrivateProfileIntA("Display", "Widescreen", 1, ini);
    if (!g_wide) { w = 1024; h = 768; }
    g_lw = w; g_lh = h;
    if (writable(IAT_D3DCREATE, 4)) *IAT_D3DCREATE = (void *)h_Create9;
    patch_copy();
    if (writable(IAT_SETCURSORPOS, 4)) *IAT_SETCURSORPOS = (void *)SetCursorPos_hook;
    if (writable(IAT_GETCURSORPOS, 4)) *IAT_GETCURSORPOS = (void *)GetCursorPos_hook;

    if (g_wide && w > 1024) { patch_layout(w, h); patch_menu(w); patch_bars(w); shift_right(0x6c5c5e, w); shift_right(0x6c76be, w); patch_pages(w);
        center_panel(0x6a2940, 0x6a29c0, 8, 31, (w - 552) / 2, 125);   /* options */
        center_panel(0x712ef0, 0x712f60, 15, 33, (w - 505) / 2, 175);  /* save / load */
        center_panel(0x727ae0, 0x727b50, 15, 33, (w - 505) / 2, 175);
        sync_video_dat(w, h); }
    else { g_lw = 1024; g_lh = 768; sync_video_dat(1024, 768); }
    g_fill = GetPrivateProfileIntA("Display", "FillScreen", 1, ini);
    if (writable(IAT_SETWINDOWPOS, 4)) *IAT_SETWINDOWPOS = (void *)SetWindowPos_hook;
    patch_fps();
    patch_camera();
    patch_glide();
    patch_drag();
    patch_polish();
    patch_shot();
    patch_water();
#ifdef PERSONAL
    patch_personal();
#endif
    patch_distance();
    c_msaa = g_msaa; c_fonts = g_fonts; c_wide = g_wide; c_fill = g_fill;
#ifdef TESTMODE
    test_init();
#endif
}

/* Called with the DirectInput object right after the game created it. */
void zemod_input(void *di) { if (g_ini[0]) hook_dinput(di); }
