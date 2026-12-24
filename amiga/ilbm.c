/* Turns a rendered picture into an IFF ILBM file in memory: 8 planes and a 256-colour palette, which any AGA paint program or viewer loads.
   On screen the Copper gives the sky a new colour on every line. Here the sky takes palette entries the forest never uses. */
#include "forest.h"

static u8 *put32(u8 *p, u32 v) { *p++ = v >> 24; *p++ = v >> 16; *p++ = v >> 8; *p++ = v; return p; }
static u8 *put16(u8 *p, int v) { *p++ = v >> 8; *p++ = v; return p; }
static u8 *name(u8 *p, const char *s) { while (*s) *p++ = *s++; return p; }

/* sky: the shade of each of the 100 or 80 screen lines above the horizon. shift 1 doubles each pixel. Returns the file's size */
u32 ilbm(u8 *out, const u8 *pixels, int w, int h, int shift, const u8 *pal, const u8 *sky, int lines) {
    u8 colour[768], spare[SPARE], entry[100];
    u8 *p = out, *cmap;
    int W = w << shift, H = h << shift, i, j, n = 0, near_, x, y, k;
    for (i = 0; i < 256; i++) if (IS_SPARE(i)) spare[n++] = i;
    for (i = 0; i < 768; i++) colour[i] = pal[i];
    /* Lines share an entry while within near_ of its first line. Take the smallest near_ that leaves enough entries */
    for (near_ = 0;; near_++) {
        const u8 *was = 0;
        for (n = 0, i = 0; i < lines; i++) {
            const u8 *c = sky + 3 * i;
            int off = !was;
            for (j = 0; j < 3 && !off; j++) off = c[j] - was[j] > near_ || was[j] - c[j] > near_;
            if (off) {
                if (n == SPARE) break;
                was = c;
                for (j = 0; j < 3; j++) colour[3 * spare[n] + j] = c[j];
                n++;
            }
            entry[i] = spare[n - 1];
        }
        if (i == lines) break;
    }
    p = name(p, "FORM"); p = put32(p, ILBM_SIZE(W, H) - 8); p = name(p, "ILBMBMHD"); p = put32(p, 20);
    p = put16(p, W); p = put16(p, H); p = put32(p, 0); /* at 0, 0 */
    *p++ = 8; *p++ = 0; *p++ = 0; *p++ = 0;            /* planes, no mask, not packed */
    p = put16(p, 0); *p++ = 1; *p++ = 1;               /* square pixels */
    p = put16(p, W); p = put16(p, H);
    p = name(p, "CAMG"); p = put32(p, 4); p = put32(p, W > 320 ? 0x8004 : 0); /* high resolution, interlaced */
    p = name(p, "CMAP"); p = put32(p, 768);
    for (cmap = colour; cmap < colour + 768; ) *p++ = *cmap++;
    p = name(p, "BODY"); p = put32(p, W * H);
    for (y = 0; y < H; y++, p += W) {
        const u8 *q = pixels + (y >> shift) * w;
        int above = y < H / 2, line = above ? entry[y * lines / (H / 2)] : 0, row = W >> 3;
        for (x = 0; x < row; x++) { /* 8 pixels at a time, turned into a bit for each plane */
            u32 a = 0, b = 0, t;
            for (k = 0; k < 8; k++) {
                u8 c = *q;
                if (c == UNSET && above) c = line;
                a = a << 8 | b >> 24; b = b << 8 | c;
                if (!shift || (k & 1)) q++;
            }
            t = (a ^ a >> 7) & 0x00aa00aa; a ^= t ^ t << 7; t = (b ^ b >> 7) & 0x00aa00aa; b ^= t ^ t << 7;
            t = (a ^ a >> 14) & 0x0000cccc; a ^= t ^ t << 14; t = (b ^ b >> 14) & 0x0000cccc; b ^= t ^ t << 14;
            t = (a & 0xf0f0f0f0) | (b >> 4 & 0x0f0f0f0f); b = (a << 4 & 0xf0f0f0f0) | (b & 0x0f0f0f0f); a = t;
            for (k = 0; k < 4; k++) { p[x + k * row] = b >> 8 * k; p[x + (k + 4) * row] = a >> 8 * k; }
        }
    }
    return p - out;
}
