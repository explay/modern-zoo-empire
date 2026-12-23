/* Sharp fonts. The game's interface text is bitmap Verdana. Each atlas is redrawn at SCALE times the
 * size with the Verdana installed in Windows, keeping every letter in exactly the same place, and
 * cached in the zemod_fonts folder. Letters that do not match (other fonts, unusual characters)
 * are enlarged from the original bitmap instead. */
#define SCALE 3
#define GLYPH_W 260
#define GLYPH_H 260

typedef struct { const char *file; BYTE cw, ch, cols, bold, outline; } FontDef;
static const FontDef g_fontdefs[] = { /* cell size, cells per row */
    { "font_Verdana_10",               12, 12, 39, 0, 0 }, { "font_Verdana_10_bold",   12, 12, 39, 1, 0 },
    { "font_Verdana_12",               14, 14, 34, 0, 0 }, { "font_Verdana_12_bold",   14, 14, 34, 1, 0 },
    { "verdana10_bold_outline",        14, 14, 69, 1, 1 }, { "verdana10_bold_outline_shadow", 17, 17, 56, 1, 1 },
    { "verdana12_bold_outline",        16, 16, 60, 1, 1 } };

static BYTE *take(DWORD n) { return VirtualAlloc(NULL, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }
static void drop(void *p) { if (p) VirtualFree(p, 0, MEM_RELEASE); }

/* bounding box of non-zero pixels; FALSE if empty */
static BOOL bounds(const BYTE *p, int pitch, int w, int h, RECT *r)
{
    int x, y;
    r->left = w; r->top = h; r->right = r->bottom = 0;
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) if (p[y * pitch + x]) {
        if (x < r->left) r->left = x;
        if (x >= r->right) r->right = x + 1;
        if (y < r->top) r->top = y;
        r->bottom = y + 1;
    }
    return r->right > 0;
}

/* shrink by averaging */
static void shrink(const BYTE *s, int pitch, int w, int h, BYTE *d, int dp, int dw, int dh)
{
    int x, y, i, j;
    for (y = 0; y < dh; y++) for (x = 0; x < dw; x++) {
        int x0 = x * w / dw, x1 = (x + 1) * w / dw, y0 = y * h / dh, y1 = (y + 1) * h / dh, n = 0, t = 0;
        if (x1 <= x0) x1 = x0 + 1;
        if (y1 <= y0) y1 = y0 + 1;
        for (j = y0; j < y1; j++) for (i = x0; i < x1; i++) { t += s[j * pitch + i]; n++; }
        d[y * dp + x] = (BYTE)(t / n);
    }
}

/* enlarge SCALE times, bilinear */
static void enlarge(const BYTE *s, int pitch, int w, int h, BYTE *d, int dp)
{
    int x, y;
    for (y = 0; y < h * SCALE; y++) for (x = 0; x < w * SCALE; x++) {
        int fx = (2 * x + 1) * 128 / SCALE - 128, fy = (2 * y + 1) * 128 / SCALE - 128, x0, y0, x1, y1;
        if (fx < 0) fx = 0;
        if (fy < 0) fy = 0;
        x0 = fx >> 8; y0 = fy >> 8; fx &= 255; fy &= 255;
        x1 = x0 + 1 < w ? x0 + 1 : x0; y1 = y0 + 1 < h ? y0 + 1 : y0;
        d[y * dp + x] = (BYTE)(((s[y0 * pitch + x0] * (256 - fx) + s[y0 * pitch + x1] * fx) * (256 - fy) +
                                (s[y1 * pitch + x0] * (256 - fx) + s[y1 * pitch + x1] * fx) * fy) >> 16);
    }
}

/* one character in large Verdana, as 8-bit coverage */
static BOOL big_glyph(HDC dc, DWORD *bits, WCHAR c, BYTE *out, RECT *box)
{
    int i;
    memset(bits, 0, GLYPH_W * GLYPH_H * 4);
    TextOutW(dc, 50, 25, &c, 1); GdiFlush();
    for (i = 0; i < GLYPH_W * GLYPH_H; i++) out[i] = (BYTE)(bits[i] >> 8);
    return bounds(out, GLYPH_W, GLYPH_W, GLYPH_H, box);
}

/* dark outline around the letters: grow by SCALE-1, soften, then add the original drop shadow */
static void outline(const BYTE *core, BYTE *a, BYTE *tmp, BYTE *alpha, int W, int H)
{
    #define AT(b, xx, yy) (b)[(yy) * BW + (xx)]
    int BW = W * SCALE, BH = H * SCALE, r = SCALE - 1, x, y, k, v, m, i; BOOL shadow = FALSE;
    for (y = 0; y < BH; y++) for (x = 0; x < BW; x++) { for (m = 0, k = -r; k <= r; k++) if (x + k >= 0 && x + k < BW && (v = AT(core, x + k, y)) > m) m = v; AT(tmp, x, y) = (BYTE)m; }
    for (y = 0; y < BH; y++) for (x = 0; x < BW; x++) { for (m = 0, k = -r; k <= r; k++) if (y + k >= 0 && y + k < BH && (v = AT(tmp, x, y + k)) > m) m = v; AT(a, x, y) = (BYTE)m; }
    for (y = 0; y < BH; y++) for (x = 0; x < BW; x++) AT(tmp, x, y) = (BYTE)((AT(a, x, y) * 4 + AT(a, x ? x - 1 : 0, y) + AT(a, x + 1 < BW ? x + 1 : x, y)) / 6);
    for (y = 0; y < BH; y++) for (x = 0; x < BW; x++) {
        v = (AT(tmp, x, y) * 4 + AT(tmp, x, y ? y - 1 : 0) + AT(tmp, x, y + 1 < BH ? y + 1 : y)) / 4; /* 1.5 times the average */
        AT(a, x, y) = (BYTE)(v > 255 ? 255 : v);
    }
    for (i = 0; i < W * H; i++) if (alpha[i] && alpha[i] < 255) shadow = TRUE;
    if (shadow) {
        for (i = 0; i < W * H; i++) if (alpha[i] == 255) alpha[i] = 0x88;
        enlarge(alpha, W, W, H, tmp, BW);
        for (i = 0; i < BW * BH; i++) if (tmp[i] > a[i]) a[i] = tmp[i];
    }
    for (i = 0; i < BW * BH; i++) if (core[i] > a[i]) a[i] = core[i];
    #undef AT
}

static BOOL make_font(const char *zf)
{
    const FontDef *f = NULL; char p[MAX_PATH]; HANDLE h; DWORD n, size, dim[2], t0 = timeGetTime();
    int i, k, W, H, BW, BH, x = 1, y = 1, col = 0, code, redrawn = 0, kept = 0;
    BYTE *raw = NULL, *lum = NULL, *alpha = NULL, *core = NULL, *a = NULL, *tmp = NULL, *big = NULL, *src, small[32 * 32]; BOOL ok = FALSE;
    BITMAPINFO bi; HDC dc; HBITMAP bm; HFONT font; DWORD *bits;

    for (i = 0; i < (int)(sizeof g_fontdefs / sizeof *g_fontdefs); i++) {
        lstrcpynA(p, g_fontdefs[i].file, MAX_PATH); lstrcatA(p, ".zf");
        if (!lstrcmpiA(p, zf)) f = &g_fontdefs[i];
    }
    if (!f) return FALSE;
    path_in_dir(p, "texture\\font\\"); lstrcatA(p, f->file); lstrcatA(p, ".dds");
    h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    size = GetFileSize(h, NULL); raw = size > 128 && size < 0x1000000 ? take(size) : NULL;
    if (!raw || !ReadFile(h, raw, size, &n, NULL) || n != size) { CloseHandle(h); drop(raw); return FALSE; }
    CloseHandle(h);
    H = *(int *)(raw + 12); W = *(int *)(raw + 16); BW = W * SCALE; BH = H * SCALE;
    if (W < 64 || H < 64 || W > 2048 || H > 2048 || size < 128 + (DWORD)W * H * 2) { drop(raw); return FALSE; } /* expects A4R4G4B4 */
    lum = take(W * H); alpha = take(W * H); core = take(BW * BH); a = take(BW * BH); tmp = take(BW * BH); big = take(GLYPH_W * GLYPH_H);
    if (!lum || !alpha || !core || !a || !tmp || !big) goto done;
    for (i = 0; i < W * H; i++) { WORD v = ((WORD *)(raw + 128))[i]; alpha[i] = (BYTE)((v >> 12) * 17); lum[i] = v >> 12 ? (BYTE)((v >> 4 & 15) * 17) : 0; }
    src = f->outline ? lum : alpha;

    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = GLYPH_W; bi.bmiHeader.biHeight = -GLYPH_H; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    dc = CreateCompatibleDC(NULL); bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    if (!bm) { DeleteDC(dc); goto done; }
    font = CreateFontA(-160, 0, 0, 0, f->bold ? FW_BOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Verdana");
    bm = SelectObject(dc, bm); font = SelectObject(dc, font); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
    for (code = 0x21; code < 0x100 && y + f->ch <= H; code++) {
        RECT o, g; const BYTE *cell = src + y * W + x;
        if (bounds(cell, W, f->cw, f->ch, &o)) {
            int bw = o.right - o.left, bh = o.bottom - o.top, best = 1 << 30; WCHAR c, pick = 0, seen = 0; char ch = (char)code;
            BYTE *to = core + (y + o.top) * SCALE * BW + (x + o.left) * SCALE;
            for (k = 0; k < 2; k++) { /* western or central European character set: whichever looks right */
                int diff = 0;
                if (!MultiByteToWideChar(k ? 1250 : 1252, 0, &ch, 1, &c, 1) || c == seen || !big_glyph(dc, bits, c, big, &g)) continue;
                seen = c;
                shrink(big + g.top * GLYPH_W + g.left, GLYPH_W, g.right - g.left, g.bottom - g.top, small, 32, bw, bh);
                for (i = 0; i < bw * bh; i++) { int e = small[i / bw * 32 + i % bw] - cell[(o.top + i / bw) * W + o.left + i % bw]; diff += e < 0 ? -e : e; }
                if (diff < best) { best = diff; pick = c; }
            }
            if (pick && best < bw * bh * 107 && big_glyph(dc, bits, pick, big, &g)) {
                shrink(big + g.top * GLYPH_W + g.left, GLYPH_W, g.right - g.left, g.bottom - g.top, to, BW, bw * SCALE, bh * SCALE); redrawn++;
            } else { enlarge(cell + o.top * W + o.left, W, bw, bh, to, BW); kept++; }
        }
        x += f->cw + 1;
        if (++col == f->cols || x + f->cw > W) { x = 1; col = 0; y += f->ch + 1; }
    }
    font = SelectObject(dc, font); DeleteObject(font); bm = SelectObject(dc, bm); DeleteObject(bm); DeleteDC(dc);
    if (f->outline) outline(core, a, tmp, alpha, W, H);

    path_in_dir(p, "zemod_fonts"); CreateDirectoryA(p, NULL); lstrcatA(p, "\\"); lstrcatA(p, zf);
    h = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) goto done;
    dim[0] = BW; dim[1] = BH; ok = WriteFile(h, dim, 8, &n, NULL);
    for (y = 0; ok && y < BH; y++) {
        static BYTE row[2 * 2048 * SCALE];
        for (x = 0; x < BW; x++) { row[2 * x] = f->outline ? core[y * BW + x] : 255; row[2 * x + 1] = f->outline ? a[y * BW + x] : core[y * BW + x]; }
        ok = WriteFile(h, row, 2 * BW, &n, NULL) && n == 2 * (DWORD)BW;
    }
    CloseHandle(h);
    if (!ok) DeleteFileA(p);
    logf1("font made: %d letters redrawn, %d kept", redrawn, kept); logf1(", %d ms\r\n", timeGetTime() - t0, 0);
done:
    drop(raw); drop(lum); drop(alpha); drop(core); drop(a); drop(tmp); drop(big);
    return ok;
}
