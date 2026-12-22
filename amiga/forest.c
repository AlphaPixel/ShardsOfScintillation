#include "forest.h"

#define MUL(a, b) ((s32)(s16)(a) * (s16)(b)) /* muls.w */
#define Q14(x) ((s16)((u32)(x) << 2 >> 16)) /* x >> 14 for 16-bit results: two adds and a swap, far cheaper on a 68000 */
#ifdef COUNT_WORK
long tree_px, tests, hits;
#define COUNT(x) (x)++
#else
#define COUNT(x)
#endif

/* Only used per tree and per row */
static u32 isqrt(u32 v) {
    u32 r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    for (; b; b >>= 2) if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1;
    return r;
}

struct Bin { s16 nx, nz, kx, kz, kb, last; }; /* a line down the cone: normal, run per metre of drop, last row */

/* Colour along the ray from p, on tree `self`, in direction r. Returns a palette index. */
static inline int reflected(const struct Tables *t, int self, s16 px, s16 py, s16 pz, s16 rx, s16 ry, s16 rz) {
    int tint = t->tree[self].tint << 5;
    s16 i = (MUL(rx, rx) + MUL(rz, rz)) >> 18, m;
    const s8 *c;
    if (i < 48) return tint | (SKY0 + SKY_N - 1); /* nearly straight up */
    i = t->rsq[i];
    rx = MUL(rx, i) >> 11; rz = MUL(rz, i) >> 11;
    m = MUL(ry, i) >> 13; /* rise per metre, 12 fraction bits */
    c = t->near_[self][t->sector[(((rz >> 10) + 32) << 6) + (rx >> 10) + 32]];
    for (; *c >= 0; c++) {
        const struct Tree *o = &t->tree[(int)*c];
        s16 qx = o->x - px, qz = o->z - pz, u, side, y, r;
        COUNT(tests);
        u = Q14(MUL(qx, rx) + MUL(qz, rz)); /* distance to the closest approach */
        if (u <= 0) continue;
        side = Q14(MUL(qx, rz) - MUL(qz, rx));
        if (side < 0) side = -side;
        if (side >= o->r) continue;
        y = py + (MUL(m, u) >> 12);
        if (y < o->low) {
            if (y > 0 && side < o->trunk) return tint | TRUNK_DARK;
            continue;
        }
        r = Q14(MUL(o->k, o->top - y));
        if (side >= r) continue;
        COUNT(hits);
        { /* The second bounce sees only sky or floor, by its rise */
            s16 b = t->bulge[((s32)side << 6) / r], dn = (MUL(m, o->s) >> 12) - (MUL(o->c, b) >> 7), up;
            up = (m << 2) - (MUL(dn, o->s) >> 13);
            tint = (self == 0 ? T_TREE2 : t->tree[self].tint + T_TREE2 - T_TREE) << 5;
            return tint | (up < 0 ? HAZE : t->sky[up >> 8]);
        }
    }
    if (m >= 0) return tint | t->sky[m >> 6 > 255 ? 255 : m >> 6];
    m = -m;
    if (((s32)py << 12) >= ((s32)m << 14)) return tint | HAZE; /* lands over 8 m away */
    {
        s16 u = ((s32)py << 12) / m;
        u16 x = px + Q14(MUL(rx, u)), z = pz + Q14(MUL(rz, u));
        return tint | t->floor[(z & 0xff00) | (x >> 8)];
    }
}

static void tree(const struct Tables *t, const struct View *v, int n, s16 za, s16 xa, u8 *out, int w, int h, int focal,
                 const s16 *dx, const s16 *dz, const s16 *rise, int coarse) {
    const struct Tree *o = &t->tree[n];
    static struct Bin bin[BINS];
    static s16 line[34], angle[34];
    s16 qx = o->x - v->x, qz = o->z - v->z, ex, ez, lx, lz, limit, ya = o->top - v->y;
    s32 rho = isqrt(MUL(qx, qx) + MUL(qz, qz)), xs, row0, span, width;
    int j, b, bins, y, y0, y1;
    s32 cosd = MUL(o->k, ya) / rho; /* where the cone turns away from the eye */
    if (cosd > ONE - 64) return;
    limit = cosd >= 0 ? t->acos_[cosd >> 6] : ANG / 2 - t->acos_[-cosd >> 6];
    ex = -((s32)qx * ONE / rho); ez = -((s32)qz * ONE / rho); lx = -ez; lz = ex;
    xs = ((w << 8) >> 1) + (s32)xa * focal / za * 256 + ((s32)xa * focal % za) * 256 / za; /* 24.8 pixels */
    row0 = ((h << 8) >> 1) - ((s32)ya * focal * 16 / za) * 16;

    /* Lines from the tip, evenly spread round the visible side: where each one runs on screen */
    for (j = 0; j <= 32; j++) {
        s16 d = MUL(limit, j - 16) / 16, a = d & (ANG - 1), sn = t->sine[a], cs = t->sine[a + ANG / 4];
        s16 ux = Q14(MUL(ex, cs) + MUL(lx, sn)), uz = Q14(MUL(ez, cs) + MUL(lz, sn));
        s16 ka = Q14(MUL(o->k, Q14(MUL(uz, v->fx) - MUL(ux, v->fz)))), kb = Q14(MUL(o->k, Q14(MUL(ux, v->fx) + MUL(uz, v->fz))));
        s32 den = ((s32)za << 3) + (MUL(ya, kb) >> 11), num = MUL(ka, za) - MUL(kb, xa);
        /* 4.12 pixels across per row. Slopes past 2 are off screen, and would overflow as a line nears the eye's plane */
        num = den > 64 ? num / (den >> 1) : num < 0 ? -8192 : 8192;
        line[j] = num < -8192 ? -8192 : num > 8192 ? 8192 : num;
        angle[j] = d;
    }
    if (line[0] > line[32]) for (j = 0; j < 16; j++) { s16 s = line[j]; line[j] = line[32 - j]; line[32 - j] = s; s = angle[j]; angle[j] = angle[32 - j]; angle[32 - j] = s; }
    span = line[32] - line[0];
    if (span < 8) return;

    y0 = (row0 + 255) >> 8; if (y0 < 0) y0 = 0;
    y1 = h / 2 + (s32)(v->y - o->low) * focal / (za > o->r + M / 4 ? za - o->r : M / 4); if (y1 >= h) y1 = h - 1;
    width = span * (((y1 << 8) - row0) >> 8) >> 12;
    bins = width > 90 ? 128 : width > 40 ? 64 : 32;
    for (b = 0, j = 0; b < bins; b++) {
        s16 at = line[0] + (span * (2 * b + 1)) / (2 * bins), a, sn, cs, ux, uz;
        s32 far_;
        while (j < 31 && line[j + 1] < at) j++;
        a = line[j + 1] - line[j];
        a = (angle[j] + (a > 0 ? MUL(angle[j + 1] - angle[j], at - line[j]) / a : 0)) & (ANG - 1);
        sn = t->sine[a]; cs = t->sine[a + ANG / 4];
        ux = Q14(MUL(ex, cs) + MUL(lx, sn)); uz = Q14(MUL(ez, cs) + MUL(lz, sn));
        bin[b].nx = Q14(MUL(o->c, ux)); bin[b].nz = Q14(MUL(o->c, uz));
        bin[b].kx = Q14(MUL(o->k, ux)); bin[b].kz = Q14(MUL(o->k, uz));
        bin[b].kb = Q14(MUL(bin[b].kx, v->fx) + MUL(bin[b].kz, v->fz));
        far_ = za + Q14(MUL(bin[b].kb, o->top - o->low));
        bin[b].last = far_ > M / 8 ? h / 2 + (s32)(v->y - o->low) * focal / far_ : h;
    }

    for (y = y0; y <= y1; y++) {
        s32 dy = (y << 8) + 128 - row0, left, right, step, at;
        s16 up = rise[y], drop, nd;
        u8 *p;
        int x, x1, last = -2;
        if (dy <= 0) continue;
        left = xs + (line[0] * (dy >> 2) >> 10); right = xs + (line[32] * (dy >> 2) >> 10); /* 24.8 */
        x = (left + 127) >> 8; x1 = (right - 128) >> 8;
        if (x1 < x || x1 < 0 || x >= w) continue;
        step = ((s32)bins << 16) / (((right - left) >> 4) + 1); /* bins per pixel, 12 fraction bits */
        if (x < 0) x = 0;
        if (x1 >= w) x1 = w - 1;
        at = ((x << 8) + 128 - left) * step >> 8;
        drop = ya - Q14(MUL(up, za)); /* drop from the tip along the vertical through it */
        nd = Q14(MUL(up, o->s));
        p = out + y * w + x;
        for (; x <= x1; x++, p++, at += step) {
            const struct Bin *g;
            s16 down, dn, f;
            if (*p != UNSET) continue;
            g = &bin[at >> 12 >= bins ? bins - 1 : at >> 12];
            if (y > g->last) continue;
            if (coarse && last == x - 1) { *p = p[-1]; continue; } /* outlines stay sharp: only the reflection is doubled */
            last = x;
            COUNT(tree_px);
            down = Q14(MUL(drop, t->rec[(MUL(up, g->kb) >> 18) + 512]));
            dn = Q14(MUL(dx[x], g->nx) + MUL(dz[x], g->nz)) + nd;
            if (dn > 0) dn = 0;
            f = dn; /* reflect: d - 2(d.n)n */
            *p = reflected(t, n, o->x + Q14(MUL(down, g->kx)), o->top - down, o->z + Q14(MUL(down, g->kz)),
                           dx[x] - (MUL(f, g->nx) >> 13), up - (MUL(f, o->s) >> 13), dz[x] - (MUL(f, g->nz) >> 13));
        }
    }
    { /* trunk */
        int half = (s32)o->trunk * focal / za, x0 = (xs >> 8) - half, x1 = (xs >> 8) + half, x;
        int foot = h / 2 + (s32)v->y * focal / za, from = h / 2 + (s32)(v->y - o->low) * focal / za;
        if (x0 < 0) x0 = 0;
        if (x1 >= w) x1 = w - 1;
        if (from < 0) from = 0;
        for (y = from; y <= foot && y < h; y++)
            for (x = x0; x <= x1; x++) if (out[y * w + x] == UNSET) out[y * w + x] = TRUNK;
    }
}

void render(const struct Tables *t, const struct View *v, u8 *out, int w, int h, int coarse) {
    static s16 dx[MAX_W], dz[MAX_W], rise[MAX_H], depth[TREES], across[TREES];
    static u8 order[TREES];
    int focal = h * 887 >> 10, i, j, n = 0, x, y; /* 60 degrees high */
    u32 *q = (u32 *)out;
    for (i = w * h >> 2; i; i--) *q++ = 0xffffffff;
    for (x = 0; x < w; x++) {
        s16 k = (s32)(2 * x + 1 - w) * (ONE / 2) / focal; /* right = (-fz, fx) */
        dx[x] = v->fx - Q14(MUL(k, v->fz)); dz[x] = v->fz + Q14(MUL(k, v->fx));
    }
    for (y = 0; y < h; y++) rise[y] = (s32)(h - 1 - 2 * y) * (ONE / 2) / focal;

    /* Nearest first, so hidden pixels are never traced */
    for (i = 0; i < TREES; i++) {
        s16 qx = t->tree[i].x - v->x, qz = t->tree[i].z - v->z;
        s16 za = Q14(MUL(qx, v->fx) + MUL(qz, v->fz));
        across[i] = Q14(MUL(qz, v->fx) - MUL(qx, v->fz));
        depth[i] = za;
        if (za < M / 2) continue; /* the walk keeps clear of trees, so nearer ones are beside or behind */
        for (j = n++; j > 0 && depth[order[j - 1]] > za; j--) order[j] = order[j - 1];
        order[j] = i;
    }
    for (i = 0; i < n; i++) tree(t, v, order[i], depth[order[i]], across[order[i]], out, w, h, focal, dx, dz, rise, coarse);

    for (y = 0; y < h; y++) {
        u8 *p = out + y * w;
        s16 up = rise[y];
        if (up >= 0 || (s32)v->y * ONE >= -(s32)up * (15 * M)) { /* sky, or floor beyond 15 m */
            u8 c = up >= 0 ? t->sky[up >> 8] : HAZE;
            for (x = w; x; x--, p++) if (*p == UNSET) *p = c;
        } else {
            s16 d = (s32)v->y * ONE / -up;
            s32 a = MUL(d, dx[0]) >> 6, b = MUL(d, dz[0]) >> 6; /* world position, 8 more fraction bits */
            s32 da = ((MUL(d, dx[w - 1]) >> 6) - a) / (w - 1), db = ((MUL(d, dz[w - 1]) >> 6) - b) / (w - 1);
            a += (s32)v->x << 8; b += (s32)v->z << 8;
            for (x = w; x; x--, p++, a += da, b += db)
                if (*p == UNSET) *p = t->floor[((b >> 8) & 0xff00) | ((a >> 16) & 0xff)];
        }
    }
}
