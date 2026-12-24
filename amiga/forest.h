/* A 20-tree version of the forest for 680x0: integers only, 16-bit multiplies, and at most one divide per ray.
   pc.cpp bakes `struct Tables` once, in floating point. forest.c draws frames from it. */
#ifndef FOREST_H
#define FOREST_H
typedef signed char s8; typedef unsigned char u8; typedef short s16; typedef unsigned short u16; typedef int s32; typedef unsigned int u32;

enum {
    TREES = 20, SECTORS = 64, NEAR = 7, /* most candidates per sector */
    M = 2048,          /* one metre. The world wraps every 32 m, which is 16 bits */
    ONE = 16384,       /* 1.0 in directions (2.14) */
    ANG = 1024,        /* a full turn */
    MAX_W = 640, MAX_H = 400, /* stills; the display goes up to 320x200 */
    BINS = 512,        /* most lines down a cone */
    ORNAMENTS = 6,     /* per tree */
    RSQ = 2304, REC = 1024, SKY_STEPS = 256
};
/* Colour = tint * 32 + base. 8 tints of 32 base colours make the 256-colour palette. */
enum {
    SKY0 = 0,          /* untinted: all of the sky seen directly. The display changes this colour on every line */
    SKY_N = 16,
    FLOOR0 = 16,       /* white, pink, red, then the same in shadow */
    HAZE = 22, TRUNK = 23, TRUNK_DARK = 24,
    UNSET = SKY0       /* so the sky needs no filling */
};
enum {
    T_PLAIN = 0, T_TREE = 1, /* 2 greens */
    T_TREE2 = 5,       /* a tree seen in a tree, 2 greens: 4 more, so two bits tell trees apart */
    T_GOLD = 3, T_BLUE = 4, T_RED = 7 /* ornaments */
};

/* forest.s knows these layouts: change both together */
struct Tree { s16 x, z; s32 r14; s16 top, low, k, s, c, trunk, r, tint; }; /* k: slope; c, s: normal's level and upward parts; r14 = r << 14 */
struct Ornament { s16 x, z, y, r, ux, uz, tint; };   /* ux, uz: which side of the tree it hangs on */
struct Ball { s16 right, ahead, colour; };           /* what a chrome ball shows: a colour, or if that is -1 the floor this far off per metre of height (4.12) */
struct Tables {
    struct Tree tree[TREES];
    s16 sector[64 * 64];        /* byte offset of the sector's list, from direction x, z, in 1/16 steps; rounding can push them just past 1 */
    s16 rsq[RSQ];               /* 1/sqrt, 11 fraction bits, from (2.28 >> 18) */
    s16 rec[REC];               /* 1/(1+e), 2.14, from e = (i-512)/1024 */
    s16 sine[ANG + ANG / 4];
    s16 acos_[257];             /* angle (ANG per turn) from cosine 0..1 */
    u8 sky[SKY_STEPS];          /* from the ray's rise per metre, 0..4 */
    u8 bulge[66];               /* cos(asin(i/64)) * 128 */
    s16 near_[TREES][SECTORS][NEAR + 1]; /* byte offsets of trees a reflected ray can meet, nearest first, -1 ends */
    struct Ornament ornament[TREES][ORNAMENTS];
    struct Ball ball[256];      /* 16 x 16 over the ball's face, seen straight on */
    u8 floor[65536];            /* 256x256 texels of 1/8 m, sun shadows included */
};
struct View { s16 x, y, z, fx, fz; }; /* eye, and the level unit vector ahead */

struct Bin { s16 nx, nz, kx, kz, kb, last, pad[2]; }; /* a line down the cone: normal (1.15), run per metre of drop (0.16), last row */
struct Column { s16 dx, dz; s32 dd; };                 /* a screen column's level direction, and its square */
struct Row { /* what a run of tree pixels shares */
    const struct Bin *bin;
    const struct Tables *t;
    const s16 *near_;  /* this tree's lists */
    s32 step, upup;    /* bins per pixel, 20 fraction bits; rise squared */
    s16 up, drop2, nd, s, x, z, top; /* drop2: twice the drop from the tip */
    s16 tint, tint2;
    const u8 *floor;
    s32 bins20;        /* bins, 20 fraction bits */
    s32 edge[4];       /* exact rays 2, 4 and 8 pixels apart: how far from the sides, in bins, 20 fraction bits */
    int all, span;     /* log2 of the most pixels between exact rays */
};
/* A reflected ray. Pairs share a register, so interpolating costs three adds */
struct Ray { u32 xz, dir, ym; u8 *out; }; /* start x, z; level unit direction x, z; start y, rise per metre (4.12) */
void trace_rays(const struct Row *r, const struct Ray *a, const struct Ray *end); /* in forest.s for the 68k */
int reflect(const struct Row *r, const struct Column *c, s32 at, struct Ray *o); /* also in forest.s */
void fill_between(u8 *p, u8 *end, int sw, int tint); /* also in forest.s */
void fill_floor(u8 *p, int n, u32 a, u32 b, u32 da, u32 db, const u8 *floor); /* 4n pixels where UNSET; also in forest.s */

void render(const struct Tables *t, const struct View *v, u8 *out, int w, int h, int all /* trace an exact ray at every tree pixel, for reference */);
/* ilbm.c. Free palette entries: untinted colour 0 stands for all sky seen directly, so 1 to 15 go unused, and every tint leaves 25 to 31 */
#define IS_SPARE(c) (((c) & 31) > TRUNK_DARK || ((c) > SKY0 && (c) < SKY_N))
enum { SPARE = 15 + 8 * 7 };
#define ILBM_SIZE(w, h) (836 + (w) * (h))
u32 ilbm(u8 *out, const u8 *pixels, int w, int h, int shift, const u8 *pal, const u8 *sky, int lines);
#ifdef COUNT_WORK
extern long tree_px, tests, hits, setups;
#endif
#endif
