/* Shows the forest on an AGA Amiga: 256 colours, triple buffered. Run from the shell; needs 68020+ and Kickstart 3.0+.
   forest      times 8 fixed views at each size, writes forest.txt (width, frames per second shown, ms to draw, ms to convert), then walks
   forest 1    walks at once at 160x100; forest 2 at 256x160; forest 3 at 320x200
   forest 4    picks the largest of these that holds 6 frames a second; forest 4 9 holds 9, and so on
   Right mouse button: next of the four. Left: quit.
   P saves the picture as forest-001.iff, forest-002.iff and so on. Shift+P draws it again first, at 640x400 with every tree pixel traced */
#include "forest.h"

extern const u8 baked[]; /* tables.bin: struct Tables, 256 views round the walk, the palette, the sky's colour on each line */
typedef volatile u16 REG;
#define CUSTOM ((REG *)0xdff000)
#define CIA(a) (*(volatile u8 *)(a))

/* The few system calls needed, without an SDK */
static void *exec, *dos, *gfx;
static void *open_library(const char *n) { register const char *a asm("a1") = n; register long v asm("d0") = 39; register void *b asm("a6") = exec;
    asm volatile("jsr -552(%%a6)" : "+r"(v), "+r"(a) : "r"(b) : "d1", "a0", "cc", "memory"); return (void *)v; }
static void close_library(void *l) { register void *a asm("a1") = l; register void *b asm("a6") = exec;
    asm volatile("jsr -414(%%a6)" : "+r"(a) : "r"(b) : "d0", "d1", "a0", "cc", "memory"); }
static u8 *alloc(long n, long flags) { register long v asm("d0") = n, f asm("d1") = flags; register void *b asm("a6") = exec;
    asm volatile("jsr -198(%%a6)" : "+r"(v), "+r"(f) : "r"(b) : "a0", "a1", "cc", "memory"); return (u8 *)v; }
static void free_mem(u8 *p, long n) { register u8 *a asm("a1") = p; register long v asm("d0") = n; register void *b asm("a6") = exec;
    asm volatile("jsr -210(%%a6)" : "+r"(v), "+r"(a) : "r"(b) : "d1", "a0", "cc", "memory"); }
static void load_view(void *view) { register void *a asm("a1") = view; register void *b asm("a6") = gfx;
    asm volatile("jsr -222(%%a6)" : "+r"(a) : "r"(b) : "d0", "d1", "a0", "cc", "memory"); }
static void wait_tof(void) { register void *b asm("a6") = gfx; asm volatile("jsr -270(%%a6)" : : "r"(b) : "d0", "d1", "a0", "a1", "cc", "memory"); }
static long dos_call(long offset, long d1_, long d2_, long d3_) {
    register long r asm("d0"), a asm("d1") = d1_, b asm("d2") = d2_, c asm("d3") = d3_, o asm("a0") = offset; register void *l asm("a6") = dos;
    asm volatile("jsr (%%a6,%%a0.l)" : "=r"(r), "+r"(a), "+r"(b), "+r"(c), "+a"(o) : "r"(l) : "a1", "cc", "memory"); return r; }
enum { OLD_FILE = 1005, NEW_FILE };
#define dos_open(name, mode) dos_call(-30, (long)(name), mode, 0)
#define dos_close(f) dos_call(-36, f, 0, 0)
#define dos_read(f, p, n) dos_call(-42, f, (long)(p), n)
#define dos_write(f, p, n) dos_call(-48, f, (long)(p), n)
#define dos_input() dos_call(-54, 0, 0, 0)
#define dos_output() dos_call(-60, 0, 0, 0)
#define dos_delete(name) dos_call(-72, (long)(name), 0, 0)
#define dos_wait_for_char(f, us) dos_call(-204, f, us, 0)
#define dos_is_interactive(f) dos_call(-216, f, 0, 0)
#define dos_set_mode(f, raw) dos_call(-426, f, raw, 0)

/* The system's clock: about 709379 ticks a second on PAL */
static u8 request[64] __attribute__((aligned(4)));
static u32 per_second;
static int open_timer(void) { register const char *n asm("a0") = "timer.device"; register void *q asm("a1") = request; register long u asm("d0") = 0, g asm("d1") = 0;
    register void *b asm("a6") = exec; asm volatile("jsr -444(%%a6)" : "+r"(u), "+r"(g), "+r"(n), "+r"(q) : "r"(b) : "cc", "memory"); return !(u & 255); }
static void close_timer(void) { register void *q asm("a1") = request; register void *b asm("a6") = exec;
    asm volatile("jsr -450(%%a6)" : "+r"(q) : "r"(b) : "d0", "d1", "a0", "cc", "memory"); }
static u32 now(void) { u32 v[2]; register u32 *p asm("a0") = v; register long f asm("d0"); register void *b asm("a6") = *(void **)(request + 20);
    asm volatile("jsr -60(%%a6)" : "=r"(f), "+r"(p) : "r"(b) : "d1", "a1", "cc", "memory"); per_second = f; return v[1]; }

#define BLOCKS(m) ((m)->w == 160 ? 10 * (m)->h : (m)->w / 32 * (m)->h) /* of 32 screen pixels */
enum { PIXELS = 320 * 200, PLANE = PIXELS / 8, LIST = 7168, LISTS = 9, TOP = 0x48 };
static u8 chunky[PIXELS] __attribute__((aligned(4))), solid[3][PIXELS / 32];
static void forget(void) { int i; for (i = 0; i < PIXELS / 32; i++) solid[0][i] = solid[1][i] = solid[2][i] = 255; }

/* planes.s */
void planes320(const u8 *from, u32 *out, u8 *solid, int blocks);
void planes160(const u8 *from, u32 *out, u8 *solid, int blocks); /* each pixel twice; the copper repeats the lines */

struct Mode { s16 w, h; };
static const struct Mode modes[3] = {{160, 100}, {256, 160}, {320, 200}};

/* Everything the display needs each frame, palette included, as a copper list */
static void copper(u16 *c, const u8 *planes, const u8 *pal, const u8 *sky, const struct Mode *m) {
    int bank, low, i, half = m->w == 160, small = m->w == 256, lines = small ? 160 : 200, top = TOP + (200 - lines) / 2, side = small ? 32 : 0;
#define MOVE(reg, val) (*c++ = (reg), *c++ = (val))
    MOVE(0x1fc, 3);                          /* fetch 64 bits at a time */
    MOVE(0x100, 0x0211); MOVE(0x102, small ? 0x8800 : 0); /* 32 pixels right */ MOVE(0x104, 0); MOVE(0x10c, 0x0011); /* 8 planes */
    MOVE(0x08e, top << 8 | (0x81 + side)); MOVE(0x090, ((top + lines) & 255) << 8 | (0xc1 - side));
    MOVE(0x092, 0x38); MOVE(0x094, small ? 0x80 : 0xa0); /* 5 blocks of 64 pixels, or 4 */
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
    for (i = 0; i < (half ? lines : lines / 2); i++) {
        if (top + i == 256) { *c++ = 0xffdf; *c++ = 0xfffe; }
        *c++ = ((top + i) & 255) << 8 | 0x07; *c++ = 0xfffe;
        if (half) { MOVE(0x108, i & 1 ? 0 : -40); MOVE(0x10a, i & 1 ? 0 : -40); } /* repeat a line, then step on */
        if (i < lines / 2) { /* the sky is all colour 0, so give it this line's shade */
            const u8 *p = sky + 3 * i;
            MOVE(0x106, 0x0c20); MOVE(0x180, (p[0] >> 4) << 8 | (p[1] >> 4) << 4 | p[2] >> 4);
            MOVE(0x106, 0x0e20); MOVE(0x180, (p[0] & 15) << 8 | (p[1] & 15) << 4 | (p[2] & 15));
        }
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

/* The shell's window still gets what is typed, in either case. Returns 'p' or 'P' if that was typed since last time */
static int typed(long keys) {
    char c, p = 0;
    while (keys && dos_wait_for_char(keys, 1) && dos_read(keys, &c, 1) == 1) if (c == 'p' || c == 'P') p = c;
    return p;
}

/* Saves what is in chunky or, if finest, a still drawn for the purpose. Adds a line to the report */
static char *picture(char *t, const struct Tables *tables, const struct View *v, const u8 *pal, const u8 *sky, const struct Mode *m, int finest) {
    int w = finest ? MAX_W : m->w, h = finest ? MAX_H : m->h, shift = w == 160, n, ok = 0;
    long size = ILBM_SIZE(w << shift, h << shift), all = size + (finest ? w * h : 0), f;
    char name[] = "forest-000.iff";
    const char *s;
    u8 *file = alloc(all, 0), *pixels = finest ? file + size : chunky;
    if (file) {
        if (finest) render(tables, v, pixels, w, h, 1);
        ilbm(file, pixels, w, h, shift, pal, h == 160 ? sky + 300 : sky, h == 160 ? 80 : 100);
        for (n = 1; n < 1000; n++) { /* the first free name */
            name[7] = '0' + n / 100; name[8] = '0' + n / 10 % 10; name[9] = '0' + n % 10;
            if (!(f = dos_open(name, OLD_FILE))) break;
            dos_close(f);
        }
        if (n < 1000 && (f = dos_open(name, NEW_FILE))) {
            ok = dos_write(f, file, size) == size;
            dos_close(f);
            if (!ok) dos_delete(name);
        }
        free_mem(file, all);
    }
    for (s = ok ? "Saved " : "Could not save a picture"; *s; ) *t++ = *s++;
    if (ok) for (s = name; *s; ) *t++ = *s++;
    *t++ = '\n';
    return t;
}

int demo(const char *arg) { /* not main: gcc would place that ahead of _start */
    const struct Tables *tables = (const struct Tables *)baked;
    const struct View *walk = (const struct View *)(baked + sizeof *tables);
    const u8 *pal = (const u8 *)(walk + 256), *sky = pal + 768;
    static char text[600];
    char *t = text;
    u8 *chip, *base;
    void *old;
    int mode, shown = 0, i, chosen = arg[0] >= '1' && arg[0] <= '4', automatic = arg[0] == '4', slow = 0, fast = 0;
    long f, keys;
    u32 start, last, flipped, target = 0;
    exec = *(void *volatile *)4;
    if (!(gfx = open_library("graphics.library"))) return 20;
    if (!(dos = open_library("dos.library"))) { close_library(gfx); return 20; }
    if ((CUSTOM[0x07c / 2] & 0xff) != 0xf8 || !open_timer()) { close_library(dos); close_library(gfx); return 10; } /* needs AGA */
    chip = alloc(3 * 8 * PLANE + LISTS * LIST + 8, 0x10002); /* chip, cleared */
    if (!chip) { close_timer(); close_library(dos); close_library(gfx); return 20; }
    base = (u8 *)(((u32)chip + 7) & ~7);
    for (i = 0; i < LISTS; i++) copper((u16 *)(base + 24 * PLANE + i * LIST), base + i % 3 * 8 * PLANE, pal, i / 3 == 1 ? sky + 300 : sky, &modes[i / 3]);
    if (automatic) for (i = 1; arg[i] == ' ' || (arg[i] >= '0' && arg[i] <= '9'); i++) if (arg[i] != ' ') target = target * 10 + arg[i] - '0';
    if (!target || target > 50) target = 6;

    keys = dos_input();
    if (keys && !dos_is_interactive(keys)) keys = 0;
    if (keys) dos_set_mode(keys, 1); /* every key at once, not a line at a time */
    typed(keys); /* at boot this opens the shell's window, which must come before `old` */
    old = *(void **)((u8 *)gfx + 34); /* the view now showing */
    load_view(0); wait_tof(); wait_tof();
    CUSTOM[0x096 / 2] = 0x0020; /* sprites off */
    /* A new list takes over at the next refresh. The buffer after next is free by then, unless frames come faster than that */
#define SHOW(mode) { while (now() - flipped < per_second / 45) ; flipped = now(); \
    *(volatile u32 *)0xdff080 = (u32)(base + 24 * PLANE + ((mode) * 3 + shown) * LIST); shown = (shown + 1) % 3; }

    flipped = now();
    SHOW(0)
    CUSTOM[0x096 / 2] = 0x8380; /* bitplanes and copper on */

    for (mode = 0; mode < 3 && !chosen; mode++) {
        const struct Mode *m = &modes[mode];
        u32 drawing = 0, turning = 0, begun = now();
        forget();
        for (i = 0; i < 8; i++) {
            u32 a = now();
            render(tables, &walk[i * 32], chunky, m->w, m->h, 0);
            drawing += now() - a; a = now();
            (m->w == 160 ? planes160 : planes320)(chunky, (u32 *)(base + shown * 8 * PLANE), solid[shown], BLOCKS(m));
            turning += now() - a;
            SHOW(mode)
        }
        t = number(t, m->w * 10); *t++ = ' ';
        t = number(t, per_second * 80 / (now() - begun)); *t++ = ' ';
        t = number(t, drawing / 8 * 10 / (per_second / 1000)); *t++ = ' '; t = number(t, turning / 8 * 10 / (per_second / 1000)); *t++ = '\n'; /* ms per frame */
    }
    f = chosen ? 0 : dos_open("forest.txt", NEW_FILE);
    if (f) { dos_write(f, text, t - text); dos_close(f); }
    t = text; /* now for the pictures saved */

    forget();
    mode = chosen && !automatic ? arg[0] - '1' : 0;
    start = last = now();
    while (CIA(0xbfe001) & 0x40) {
        const struct Mode *m = &modes[mode];
        char s[8];
        u32 t0 = now();
        const struct View *v = &walk[((t0 - start) >> 17) & 255]; /* round in 47 s */
        int key;
        render(tables, v, chunky, m->w, m->h, 0);
        if ((key = typed(keys))) { /* time stands still meanwhile */
            u32 from = now();
            if (t > text + sizeof text - 32) t = text;
            t = picture(t, tables, v, pal, sky, m, key == 'P');
            from = now() - from;
            t0 += from; last += from; start += from;
        }
        draw(chunky + 3 * m->w + 3, m->w, s, number(s, per_second * 10 / ((t0 - last) | 1)));
        last = t0;
        (m->w == 160 ? planes160 : planes320)(chunky, (u32 *)(base + shown * 8 * PLANE), solid[shown], BLOCKS(m));
        if (automatic) { /* the next size up takes about 1.8 or 1.5 times as long. Four frames must agree before a change */
            u32 took = (now() - t0) * target, up = mode ? took + took / 2 : took / 5 * 9;
            slow = took > per_second && mode ? slow + 1 : 0;
            fast = up < per_second / 10 * 9 && mode < 2 ? fast + 1 : 0;
        }
        SHOW(mode)
        if (slow == 4 || fast == 4) { mode += slow == 4 ? -1 : 1; slow = fast = 0; forget(); }
        if (!(CUSTOM[0x016 / 2] & 0x400)) { /* 1, 2, 3, automatic */
            if (automatic) { automatic = 0; mode = 0; } else if (mode == 2) automatic = 1; else mode++;
            slow = fast = 0; forget();
            while (!(CUSTOM[0x016 / 2] & 0x400)) ;
        }
    }
    CUSTOM[0x096 / 2] = 0x8020;
    load_view(old); wait_tof(); wait_tof();
    *(volatile u32 *)0xdff080 = *(u32 *)((u8 *)gfx + 38); /* the system's copper list */
    typed(keys);
    if (keys) dos_set_mode(keys, 0);
    if (t > text && (f = dos_output())) dos_write(f, text, t - text);
    free_mem(chip, 3 * 8 * PLANE + LISTS * LIST + 8);
    close_timer(); close_library(dos); close_library(gfx);
    return 0;
}
