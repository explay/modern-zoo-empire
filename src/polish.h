/* Polish game files with the English 1.22 exe. Only the Polish exe can type Polish letters, and only it
 * converts resource\Std.set, whose texts are still in the DOS code page 852. Do both here. */
#define KEY_CHAR 0x5d1bde /* what a key types: (key, modifiers, wanted character or 0, flags) */
static const BYTE pl_dos[] = { 0xa5,0x86,0xa9,0x88,0xe4,0xa2,0x98,0xab,0xbe, 0xa4,0x8f,0xa8,0x9d,0xe3,0xe0,0x97,0x8d,0xbd, 0x82 };
static const BYTE pl_win[] = { 0xb9,0xe6,0xea,0xb3,0xf1,0xf3,0x9c,0x9f,0xbf, 0xa5,0xc6,0xca,0xa3,0xd1,0xd3,0x8c,0x8f,0xaf, 0xe9 };
static const BYTE pl_key[] = { 0x1e,0x2e,0x12,0x26,0x31,0x18,0x1f,0x2d,0x2c }; /* A C E L N O S X Z */

static int pl_state; /* 0: not known yet, 1: Polish game files, use the converted copy, 2: other */

int polish_key(int key, int mods, int want, int flags)
{
    int i, upper;
    if (pl_state != 1 || !(mods & 0x20) || LOWORD(GetKeyboardLayout(0)) != 0x415) return -1; /* 0x20: right Alt */
    upper = !!(mods & 3) != !!(mods & 0x80); /* Shift, Caps Lock */
    for (i = 0; i < 9; i++) if (pl_key[i] == key)
        return (want & 0xffff) || !(flags & 0x8000) ? 0 : pl_win[i + (upper ? 9 : 0)]; /* a letter is not a shortcut: Alt+C saves a screenshot */
    return -1;
}
DWORD key_next;
void key_hook(void);
__asm__(".globl _key_hook\n_key_hook:\n pushl 16(%esp)\n pushl 16(%esp)\n pushl 16(%esp)\n pushl 16(%esp)\n call _polish_key\n addl $16, %esp\n"
" cmpl $-1, %eax\n jne 1f\n pushl %ebp\n movl %esp, %ebp\n subl $0x34, %esp\n jmp *_key_next\n1: ret\n");

/* Std.set: number of tables, then name (9 bytes) and position of each; every table is a dBase file. */
static BOOL convert_set(BYTE *b, DWORD size)
{
    int n = *(WORD *)b, i, k, dos = 0, pass; DWORD o, p, end;
    if (size < 2 || size < 2 + 13 * (DWORD)n) return FALSE;
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < n; i++) {
            o = *(DWORD *)(b + 2 + 13 * i + 9);
            if (o + 32 > size || b[o] != 3) continue;
            p = o + *(WORD *)(b + o + 8); end = p + *(DWORD *)(b + o + 4) * *(WORD *)(b + o + 10);
            if (end > size || end < p) continue;
            for (; p < end; p++) if (b[p] >= 0x80) for (k = 0; k < (int)sizeof pl_dos; k++) if (b[p] == pl_dos[k]) {
                if (pass) b[p] = pl_win[k]; else if (k < 9) dos++;
                break;
            }
        }
        if (dos < 500) return FALSE; /* another language, or converted already (then other bytes are used) */
    }
    return TRUE;
}

/* The database code translates some texts from the Western DOS code page; leave the converted ones alone. */
static void keep_letters(void)
{
    BYTE *p = (BYTE *)0x964a18; int i;
    if (*(DWORD *)p == 0xe2e9fcc7 && writable(p, 128)) for (i = 0; i < 128; i++) p[i] = (BYTE)(128 + i);
}

static HANDLE WINAPI h_CreateFileA(LPCSTR name, DWORD acc, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disp, DWORD fl, HANDLE tm)
{
    static char copy[MAX_PATH];
    int l = name ? lstrlenA(name) : 0;
    if (pl_state != 2 && l >= 7 && acc == GENERIC_READ && !lstrcmpiA(name + l - 7, "std.set")) {
        if (!pl_state) {
            HANDLE f = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL); DWORD size, n; BYTE *b;
            pl_state = 2;
            if (f != INVALID_HANDLE_VALUE) {
                size = GetFileSize(f, NULL); b = size < 0x4000000 ? VirtualAlloc(NULL, size + 16, MEM_COMMIT, PAGE_READWRITE) : NULL;
                if (b && ReadFile(f, b, size, &n, NULL) && n == size && convert_set(b, size)) {
                    HANDLE o;
                    path_in_dir(copy, "zemod_fonts"); CreateDirectoryA(copy, NULL); path_in_dir(copy, "zemod_fonts\\Std.set");
                    o = CreateFileA(copy, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
                    if (o != INVALID_HANDLE_VALUE) { if (WriteFile(o, b, size, &n, NULL) && n == size) { pl_state = 1; keep_letters(); } CloseHandle(o); }
                    logf1(pl_state == 1 ? "Polish texts converted\r\n" : "Polish texts: cannot write the copy\r\n", 0, 0);
                }
                if (b) VirtualFree(b, 0, MEM_RELEASE);
                CloseHandle(f);
            }
        }
        if (pl_state == 1) name = copy;
    }
    return CreateFileA(name, acc, share, sa, disp, fl, tm);
}

static void patch_polish(void)
{
    BYTE *p = (BYTE *)KEY_CHAR;
    if (*(DWORD *)p != 0x83ec8b55 || *(WORD *)(p + 4) != 0x34ec || !writable(p, 6)) return; /* the Polish 1.21 exe can do it itself */
    key_next = (DWORD)p + 6;
    p[0] = 0xe9; *(int *)(p + 1) = (int)key_hook - (int)(p + 5);
    if (writable((void *)0x8a7058, 4)) *(void **)0x8a7058 = (void *)h_CreateFileA;
}
