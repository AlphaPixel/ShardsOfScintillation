/* A 20-tree version of the forest for 680x0: integers only, 16-bit multiplies, no divides per pixel.
   pc.cpp bakes `struct Tables` once, in floating point. forest.c draws frames from it. */
#ifndef FOREST_H
#define FOREST_H
typedef signed char s8; typedef unsigned char u8; typedef short s16; typedef unsigned short u16; typedef int s32; typedef unsigned int u32;

enum {
    TREES = 20, SECTORS = 64, NEAR = 5, /* most candidates per sector */
    M = 2048,          /* one metre. The world wraps every 32 m, which is 16 bits */
    ONE = 16384,       /* 1.0 in directions (2.14) */
    ANG = 1024, MAX_W = 320, MAX_H = 200, BINS = 128,
    RSQ = 2304, REC = 1024, SKY_STEPS = 256
};
/* Colour = tint * 32 + base. 8 tints of 32 base colours make the 256-colour palette. */
enum { SKY0 = 0, SKY_N = 16, FLOOR0 = 16 /* white, pink, red, then the same in shadow */, HAZE = 22, TRUNK = 23, TRUNK_DARK = 24, UNSET = 255 };
enum { T_PLAIN = 0, T_TREE = 1 /* 2 greens */, T_TREE2 = 3 /* a tree seen in a tree, 2 greens */ };

struct Tree { s16 x, z, top, low; s16 k, c, s, r, trunk, tint; }; /* k: slope 2.14; c, s: normal's level and upward parts */
struct Tables {
    struct Tree tree[TREES];
    s16 sine[ANG + ANG / 4];
    s16 acos_[257];             /* angle (ANG per turn) from cosine 0..1 */
    s16 rsq[RSQ];               /* 1/sqrt, 11 fraction bits, from (2.28 >> 18) */
    s16 rec[REC];               /* 1/(1+e), 2.14, from e = (i-512)/1024 */
    s8 near_[TREES][SECTORS][NEAR + 1]; /* trees a reflected ray can meet, nearest first, -1 ends */
    u8 sector[64 * 64];         /* from direction x, z, in 1/16 steps; rounding can push them just past 1 */
    u8 bulge[65];               /* cos(asin(i/64)) * 128 */
    u8 sky[SKY_STEPS];          /* from the ray's rise per metre, 0..4 */
    u8 floor[65536];            /* 256x256 texels of 1/8 m, sun shadows included */
};
struct View { s16 x, y, z, fx, fz; }; /* eye, and the level unit vector ahead */

void render(const struct Tables *t, const struct View *v, u8 *out, int w, int h, int coarse /* trace every second tree pixel */);
#ifdef COUNT_WORK
extern long tree_px, tests, hits;
#endif
#endif
