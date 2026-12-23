/* Shows the forest on an AGA Amiga: 256 colours, double buffered. Run from the shell; needs 68020+ and Kickstart 3.0+.
   forest      times 8 fixed views in each mode, writes forest.txt (width, rows per traced row, ms to draw, ms to convert), then walks
   forest 1-4  walks at once: 160x100 reusing rows, 160x100, 320x200 reusing rows, 320x200
   Right mouse button: next mode. Left: quit. */
#include "forest.h"

extern const u8 baked[]; /* tables.bin: struct Tables, 256 views round the walk, the palette */
typedef volatile u16 REG;
#define CUSTOM ((REG *)0xdff000)
#define CIA(a) (*(volatile u8 *)(a))

/* The few system calls needed, without an SDK */
static void *exec, *dos, *gfx;
static void *open_library(const char *n) { register const char *a asm("a1") = n; register long v asm("d0") = 39; register void *b asm("a6") = exec;
    asm volatile("jsr -552(%%a6)" : "+r"(v), "+r"(a) : "r"(b) : "d1", "a0", "cc", "memory"); return (void *)v; }
static void close_library(void *l) { register void *a asm("a1") = l; register void *b asm("a6") = exec;
    asm volatile("jsr -414(%%a6)" : "+r"(a) : "r"(b) : "d0", "d1", "a0", "cc", "memory"); }
static u8 *alloc_chip(long n) { register long v asm("d0") = n, f asm("d1") = 0x10002; register void *b asm("a6") = exec; /* chip, cleared */
    asm volatile("jsr -198(%%a6)" : "+r"(v), "+r"(f) : "r"(b) : "a0", "a1", "cc", "memory"); return (u8 *)v; }
static void free_mem(u8 *p, long n) { register u8 *a asm("a1") = p; register long v asm("d0") = n; register void *b asm("a6") = exec;
    asm volatile("jsr -210(%%a6)" : "+r"(v), "+r"(a) : "r"(b) : "d1", "a0", "cc", "memory"); }
static void load_view(void *view) { register void *a asm("a1") = view; register void *b asm("a6") = gfx;
    asm volatile("jsr -222(%%a6)" : "+r"(a) : "r"(b) : "d0", "d1", "a0", "cc", "memory"); }
static void wait_tof(void) { register void *b asm("a6") = gfx; asm volatile("jsr -270(%%a6)" : : "r"(b) : "d0", "d1", "a0", "a1", "cc", "memory"); }
static long dos_open(const char *n) { register const char *x asm("d1") = n; register long m asm("d2") = 1006; register void *b asm("a6") = dos; register long r asm("d0");
    asm volatile("jsr -30(%%a6)" : "=r"(r), "+r"(x), "+r"(m) : "r"(b) : "a0", "a1", "cc", "memory"); return r; }
static void dos_write(long f, const void *p, long n) { register long h asm("d1") = f; register const void *x asm("d2") = p; register long l asm("d3") = n; register void *b asm("a6") = dos;
    asm volatile("jsr -48(%%a6)" : "+r"(h), "+r"(x), "+r"(l) : "r"(b) : "d0", "a0", "a1", "cc", "memory"); }
static void dos_close(long f) { register long h asm("d1") = f; register void *b asm("a6") = dos;
    asm volatile("jsr -36(%%a6)" : "+r"(h) : "r"(b) : "d0", "a0", "a1", "cc", "memory"); }

/* The system's clock: about 709379 ticks a second on PAL */
static u8 request[64] __attribute__((aligned(4)));
static u32 per_second;
static int open_timer(void) { register const char *n asm("a0") = "timer.device"; register void *q asm("a1") = request; register long u asm("d0") = 0, g asm("d1") = 0;
    register void *b asm("a6") = exec; asm volatile("jsr -444(%%a6)" : "+r"(u), "+r"(g), "+r"(n), "+r"(q) : "r"(b) : "cc", "memory"); return !(u & 255); }
static void close_timer(void) { register void *q asm("a1") = request; register void *b asm("a6") = exec;
    asm volatile("jsr -450(%%a6)" : "+r"(q) : "r"(b) : "d0", "d1", "a0", "cc", "memory"); }
static u32 now(void) { u32 v[2]; register u32 *p asm("a0") = v; register long f asm("d0"); register void *b asm("a6") = *(void **)(request + 20);
    asm volatile("jsr -60(%%a6)" : "=r"(f), "+r"(p) : "r"(b) : "d1", "a1", "cc", "memory"); per_second = f; return v[1]; }

enum { PLANE = 40 * MAX_H, LIST = 5120, TOP = 0x48 };
static u8 chunky[MAX_W * MAX_H] __attribute__((aligned(4))), solid[2][MAX_W * MAX_H / 32];
static void forget(void) { int i; for (i = 0; i < MAX_W * MAX_H / 32; i++) solid[0][i] = solid[1][i] = 255; }

/* 32 pixels, one byte each, to a longword in each of 8 planes: swap ever smaller blocks between register pairs */
#define SWAP(a, b, n, mask) { u32 t_ = ((b >> n) ^ a) & mask; a ^= t_; b ^= t_ << n; }
#define WORDS(a, b) { u32 t_ = a << 16 | (b & 0xffff); a = (a & 0xffff0000) | b >> 16; b = t_; }
static u16 twice[256]; /* a byte with every bit doubled */

/* solid: for each 32 pixels, the one colour they already show in this buffer, or 255 */
static void to_planes(const u8 *from, u32 *out, int w, int h, u8 *solid) {
    const u32 *c = (const u32 *)from;
    int i;
    for (i = w * h >> 5; i; i--, c += 8, solid++) {
        u32 a = c[0];
        if (a == c[1] && a == c[7] && a == c[4] && a == c[2] && a == c[3] && a == c[5] && a == c[6] && (u16)a == a >> 16 && (u8)a == (u8)(a >> 8)) {
            if (*solid == (u8)a) { out += w == 320 ? 1 : 2; continue; } /* mostly sky */
            *solid = a;
        } else *solid = 255;
        {
        u32 b = c[1], d = c[2], e = c[3], f = c[4], g = c[5], j = c[6], k = c[7];
        /* four at a time, to stay in registers */
        SWAP(a, d, 8, 0x00ff00ff) SWAP(b, e, 8, 0x00ff00ff) SWAP(a, b, 4, 0x0f0f0f0f) SWAP(d, e, 4, 0x0f0f0f0f)
        SWAP(f, j, 8, 0x00ff00ff) SWAP(g, k, 8, 0x00ff00ff) SWAP(f, g, 4, 0x0f0f0f0f) SWAP(j, k, 4, 0x0f0f0f0f)
        WORDS(a, f) WORDS(d, j) SWAP(a, f, 2, 0x33333333) SWAP(d, j, 2, 0x33333333) SWAP(a, d, 1, 0x55555555) SWAP(f, j, 1, 0x55555555)
        WORDS(b, g) WORDS(e, k) SWAP(b, g, 2, 0x33333333) SWAP(e, k, 2, 0x33333333) SWAP(b, e, 1, 0x55555555) SWAP(g, k, 1, 0x55555555)
#define EACH_PLANE PUT(7, a) PUT(6, d) PUT(5, f) PUT(4, j) PUT(3, b) PUT(2, e) PUT(1, g) PUT(0, k)
        if (w == 320) {
#define PUT(n, v) out[n * PLANE / 4] = v;
            EACH_PLANE
            out++;
        } else { /* each pixel twice; the copper repeats the lines */
#undef PUT
#define PUT(n, v) out[n * PLANE / 4] = (u32)twice[v >> 24] << 16 | twice[v >> 16 & 255]; out[n * PLANE / 4 + 1] = (u32)twice[v >> 8 & 255] << 16 | twice[v & 255];
            EACH_PLANE
            out += 2;
        }
        }
    }
}

/* Everything the display needs each frame, palette included, as a copper list */
static void copper(u16 *c, const u8 *planes, const u8 *pal, int half) {
    int bank, low, i;
#define MOVE(reg, val) (*c++ = (reg), *c++ = (val))
    MOVE(0x1fc, 3);                          /* fetch 64 bits at a time */
    MOVE(0x100, 0x0211); MOVE(0x102, 0); MOVE(0x104, 0); MOVE(0x10c, 0x0011); /* 8 planes */
    MOVE(0x08e, TOP << 8 | 0x81); MOVE(0x090, ((TOP + 200) & 255) << 8 | 0xc1); MOVE(0x092, 0x38); MOVE(0x094, 0xa0); /* 5 blocks of 64 pixels */
    MOVE(0x108, half ? -40 : 0); MOVE(0x10a, half ? -40 : 0);
    for (i = 0; i < 8; i++) { u32 a = (u32)planes + i * PLANE; MOVE(0x0e0 + 4 * i, a >> 16); MOVE(0x0e2 + 4 * i, a); }
    for (bank = 0; bank < 8; bank++)
        for (low = 0; low < 2; low++) {
            MOVE(0x106, bank << 13 | 0x0c20 | (low ? 0x200 : 0));
            for (i = 0; i < 32; i++) {
                const u8 *p = pal + 3 * (32 * bank + i);
                MOVE(0x180 + 2 * i, low ? (p[0] & 15) << 8 | (p[1] & 15) << 4 | (p[2] & 15) : (p[0] >> 4) << 8 | (p[1] >> 4) << 4 | p[2] >> 4);
            }
        }
    MOVE(0x106, 0x0c20); /* 0x20: black border */
    if (half) for (i = 0; i < 200; i++) { /* repeat a line, then step on */
        if (TOP + i == 256) { *c++ = 0xffdf; *c++ = 0xfffe; }
        *c++ = ((TOP + i) & 255) << 8 | 0x07; *c++ = 0xfffe;
        MOVE(0x108, i & 1 ? 0 : -40); MOVE(0x10a, i & 1 ? 0 : -40);
    }
    *c++ = 0xffff; *c++ = 0xfffe;
}

static char *number(char *s, u32 tenths) { /* 123 -> 12.3 */
    char d[12]; int n = 0;
    do d[n++] = '0' + tenths % 10; while ((tenths /= 10) || n < 2);
    while (n) { *s++ = d[--n]; if (n == 1) *s++ = '.'; }
    return s;
}
static void draw(u8 *p, int w, const char *s, const char *end) { /* 3x5 digits, white on dark */
    static const u16 font[11] = {075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717, 000002};
    int x, y;
    for (; s < end; s++, p += 4) {
        u16 g = font[*s == '.' ? 10 : *s - '0'];
        for (y = 0; y < 5; y++) for (x = 0; x < 3; x++) p[y * w + x] = g >> (14 - 3 * y - x) & 1 ? FLOOR0 : TRUNK_DARK;
    }
}

struct Mode { s16 w, h, rows; };
static const struct Mode modes[4] = {{160, 100, 4}, {160, 100, 1}, {320, 200, 4}, {320, 200, 1}};

int demo(const char *arg) { /* not main: gcc would place that ahead of _start */
    const struct Tables *tables = (const struct Tables *)baked;
    const struct View *walk = (const struct View *)(baked + sizeof *tables);
    const u8 *pal = (const u8 *)(walk + 256);
    static char text[600];
    char *t = text;
    u8 *chip, *base;
    void *old;
    int mode, shown = 0, i, chosen = arg[0] >= '1' && arg[0] <= '4';
    long f;
    u32 start, last;
    exec = *(void *volatile *)4;
    if (!(gfx = open_library("graphics.library"))) return 20;
    if (!(dos = open_library("dos.library"))) { close_library(gfx); return 20; }
    if ((CUSTOM[0x07c / 2] & 0xff) != 0xf8 || !open_timer()) { close_library(dos); close_library(gfx); return 10; } /* needs AGA */
    chip = alloc_chip(2 * 8 * PLANE + 4 * LIST + 8);
    if (!chip) { close_timer(); close_library(dos); close_library(gfx); return 20; }
    base = (u8 *)(((u32)chip + 7) & ~7);
    for (i = 0; i < 4; i++) copper((u16 *)(base + 16 * PLANE + i * LIST), base + (i & 1) * 8 * PLANE, pal, i < 2);

    for (i = 0; i < 256; i++) { int k; for (k = 0; k < 8; k++) if (i >> k & 1) twice[i] |= 3 << 2 * k; }

    old = *(void **)((u8 *)gfx + 34); /* the view now showing */
    load_view(0); wait_tof(); wait_tof();
    CUSTOM[0x096 / 2] = 0x0020; /* sprites off */
#define SHOW(half) { u32 a_ = (u32)(base + 16 * PLANE + ((half) ? 0 : 2 * LIST) + shown * LIST); *(volatile u32 *)0xdff080 = a_; wait_tof(); shown ^= 1; }

    SHOW(1)
    CUSTOM[0x096 / 2] = 0x8380; /* bitplanes and copper on */

    for (mode = 0; mode < 4 && !chosen; mode++) {
        const struct Mode *m = &modes[mode];
        u32 drawing = 0, turning = 0;
        forget();
        for (i = 0; i < 8; i++) {
            u32 a = now();
            render(tables, &walk[i * 32], chunky, m->w, m->h, m->rows);
            drawing += now() - a; a = now();
            to_planes(chunky, (u32 *)(base + shown * 8 * PLANE), m->w, m->h, solid[shown]);
            turning += now() - a;
            SHOW(m->w == 160)
        }
        t = number(t, m->w * 10); *t++ = ' '; t = number(t, m->rows * 10); *t++ = ' ';
        t = number(t, drawing / 8 * 10 / (per_second / 1000)); *t++ = ' '; t = number(t, turning / 8 * 10 / (per_second / 1000)); *t++ = '\n'; /* ms per frame */
    }
    f = chosen ? 0 : dos_open("forest.txt");
    if (f) { dos_write(f, text, t - text); dos_close(f); }

    forget();
    mode = chosen ? arg[0] - '1' : 0;
    start = last = now();
    while (CIA(0xbfe001) & 0x40) {
        const struct Mode *m = &modes[mode];
        char s[8];
        u32 t0 = now();
        render(tables, &walk[((t0 - start) >> 17) & 255], chunky, m->w, m->h, m->rows); /* round in 47 s */
        draw(chunky + 3 * m->w + 3, m->w, s, number(s, per_second * 10 / ((t0 - last) | 1)));
        last = t0;
        to_planes(chunky, (u32 *)(base + shown * 8 * PLANE), m->w, m->h, solid[shown]);
        SHOW(m->w == 160)
        if (!(CUSTOM[0x016 / 2] & 0x400)) { mode = (mode + 1) & 3; forget(); while (!(CUSTOM[0x016 / 2] & 0x400)) ; }
    }
    CUSTOM[0x096 / 2] = 0x8020;
    load_view(old); wait_tof(); wait_tof();
    *(volatile u32 *)0xdff080 = *(u32 *)((u8 *)gfx + 38); /* the system's copper list */
    free_mem(chip, 2 * 8 * PLANE + 4 * LIST + 8);
    close_timer(); close_library(dos); close_library(gfx);
    return 0;
}
