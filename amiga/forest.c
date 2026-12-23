#include "forest.h"

#define MUL(a, b) ((s32)(s16)(a) * (s16)(b)) /* muls.w */
#define Q14(x) ((s16)((u32)(x) << 2 >> 16)) /* x >> 14 for 16-bit results: two adds and a swap, far cheaper on a 68000 */
#ifdef COUNT_WORK
long tree_px, tests, hits, setups;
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

#define PAIR(a, b) ((u32)(a) << 16 | (u16)(b))

#ifndef TRACE_ASM
/* Colours the pixels these rays left from. forest.s is this by hand, and must give the same bytes. */
void trace_rays(const struct Row *r, const struct Ray *a, const struct Ray *end) {
    const struct Tables *t = r->t;
    for (; a < end; a++) {
        s16 px = a->xz >> 16, pz = a->xz, rx = a->dir >> 16, rz = a->dir, py = a->ym >> 16, m = a->ym;
        const s16 *list = (const s16 *)((const char *)r->near_ + t->sector[((rz >> 10) << 6) + (rx >> 10) + 32 * 64 + 32]);
        int out;
        COUNT(tree_px);
        for (out = -1; *list >= 0; list++) {
            const struct Tree *o = (const struct Tree *)((const char *)t->tree + *list);
            s16 qx = o->x - px, qz = o->z - pz, u, y, dn2, up;
            s32 side = MUL(qx, rz) - MUL(qz, rx), wide;
            COUNT(tests);
            if (side < 0) side = -side;
            if (side >= o->r14) continue; /* passes beside it: most trees end here, after two multiplies */
            u = Q14(MUL(qx, rx) + MUL(qz, rz)); /* distance to the closest approach */
            if (u <= 0) continue;
            y = py + (MUL(m, u) >> 12);
            if (y < o->low) {
                if (y > 0 && Q14(side) < o->trunk) { out = r->tint | TRUNK_DARK; break; }
                continue;
            }
            wide = MUL(o->k, o->top - y);
            if (side >= wide) continue;
            COUNT(hits);
            /* The second bounce sees only sky or floor, by its rise */
            dn2 = (MUL(m, o->s) >> 12) - (MUL(o->c, t->bulge[((s32)Q14(side) << 6) / (s16)(Q14(wide) + 1)]) >> 7);
            up = (m << 2) - (MUL(dn2, o->s) >> 13);
            out = r->tint2 | (up < 0 ? HAZE : t->sky[up >> 8]);
            break;
        }
        if (out < 0) {
            if (m >= 0) out = r->tint | t->sky[m >> 6 > 255 ? 255 : m >> 6];
            else if (py >> 2 >= -m) out = r->tint | HAZE; /* lands over 8 m away */
            else {
                s16 u = ((s32)py << 12) / (s16)-m;
                u16 x = px + Q14(MUL(rx, u)), z = pz + Q14(MUL(rz, u));
                out = r->tint | r->floor[(z & 0xff00) | (x >> 8)];
            }
        }
        *a->out = out;
    }
}

/* The floor at a, b: texels in bits 16-23 and 24-31. Kept as two registers, each with one's texel and the other's
   fraction, so that the carries chain round (addx) and a texel's address is two moves. */
void fill_floor(u8 *p, int n, u32 a, u32 b, u32 da, u32 db, const u8 *floor) {
    u32 v = a << 16 | b >> 16, u = b << 16 | a >> 16, dv = da << 16 | db >> 16, du = db << 16 | da >> 16, was = v;
    int x = (v += da << 16) < was; /* its carry is used a pixel late, so start a pixel ahead */
#define ADDX(r, d) (was = r, r += d + x, x = x ? r <= was : r < was)
    for (n *= 4; n; n--, p++) {
        if (*p == UNSET) *p = floor[(v & 0xff00) | (u & 0xff)];
        ADDX(u, du); ADDX(v, dv);
    }
}
#endif

/* The exact reflected ray at one pixel; 0 if it goes nearly straight up */
static int reflect(const struct Row *r, const struct Column *c, s32 at, struct Ray *o) {
    const struct Tables *t = r->t;
    const struct Bin *g = &r->bin[at >> 20];
    s16 down, dn, rx, ry, rz, i;
    COUNT(setups);
    /* where on the cone, and the reflection d - 2(d.n)n */
    down = (u32)MUL(r->drop2, t->rec[(MUL(r->up, g->kb) >> 20) + REC / 2]) << 1 >> 16;
    o->xz = PAIR(r->x + (MUL(down, g->kx) >> 16), r->z + (MUL(down, g->kz) >> 16));
    dn = (u32)(MUL(c->dx, g->nx) + MUL(c->dz, g->nz)) >> 15;
    dn += r->nd;
    if (dn > 0) dn = 0;
    rx = c->dx - Q14(MUL(dn, g->nx)); rz = c->dz - Q14(MUL(dn, g->nz));
    ry = r->up - (MUL(dn, r->s) >> 13);
    /* make the level part unit length; reflecting keeps the total, so one square gives its size */
    i = (c->dd + r->upup - MUL(ry, ry)) >> 18;
    if (i < 48) return 0;
    i = t->rsq[i];
    o->dir = PAIR(MUL(rx, i) >> 11, MUL(rz, i) >> 11);
    o->ym = PAIR(r->top - down, MUL(ry, i) >> 13);
    return 1;
}
static u32 slope(u32 a, u32 b, int shift) { /* per pixel, for a pair */
    s16 hi = (s16)((b >> 16) - (a >> 16)) >> shift, lo = (s16)(b - a) >> shift;
    return ((u32)hi << 16) + lo;
}

/* Traces n pixels of one tree on one row. Reflected rays change smoothly along it, so most are interpolated
   between exact ones: up to 8 pixels apart in the middle, and closer near the sides, where the cone curves away. */
static void trace_run(const struct Row *r, u8 *p, const struct Column *c, int n, s32 at) {
    static struct Ray rays[MAX_W];
    struct Ray *q = rays, a, b;
    int ready = 0; /* `a` is already the exact ray here */
    while (n > 0) {
        int s = r->span, m, i;
        while (s && (n <= 1 << s || at < r->edge[s] || at + (r->step << s) >= r->bins20 - r->edge[s])) s--;
        m = 1 << s;
        for (i = 0; i < m && p[i] != UNSET; i++) ;
        if (i == m) ready = 0; /* all hidden */
        else if (r->y > r->whole && r->y > r->bin[at >> 20].last && r->y > r->bin[(at + (r->step << s)) >> 20].last) ready = 0; /* all below the cone's edge */
        else if (!ready && !reflect(r, c, at, &a)) { if (*p == UNSET) *p = r->tint | (SKY0 + SKY_N - 1); m = 1; }
        else if (!s) {
            if (r->y <= r->whole || r->y <= r->bin[at >> 20].last) { *q = a; q->out = p; q++; }
            ready = 0;
        } else {
            u32 xz, dir, ym;
            if (!reflect(r, c + m, at + (r->step << s), &b)) b = a; /* only when looking straight along the slope */
            xz = slope(a.xz, b.xz, s); dir = slope(a.dir, b.dir, s); ym = slope(a.ym, b.ym, s);
            if (r->y <= r->whole) {
                for (i = 0; i < m; i++) {
                    if (p[i] == UNSET) { *q = a; q->out = p + i; q++; }
                    a.xz += xz; a.dir += dir; a.ym += ym;
                }
            } else {
                s32 on = at;
                for (i = 0; i < m; i++, on += r->step) {
                    if (p[i] == UNSET && r->y <= r->bin[on >> 20].last) { *q = a; q->out = p + i; q++; }
                    a.xz += xz; a.dir += dir; a.ym += ym;
                }
            }
            a = b; ready = 1;
        }
        p += m; c += m; n -= m; at += r->step << s;
    }
    trace_rays(r, rays, q);
}

static void tree(const struct Tables *t, const struct View *v, int n, s16 za, s16 xa, u8 *out, int w, int h, int focal,
                 const struct Column *col, const s16 *rise, int rows) {
    const struct Tree *o = &t->tree[n];
    static struct Bin bin[BINS + 1]; /* rounding can step one past the end */
    struct Row k;
    static s16 line[34], angle[34];
    s16 qx = o->x - v->x, qz = o->z - v->z, ex, ez, lx, lz, limit, ya = o->top - v->y;
    s32 rho = isqrt(MUL(qx, qx) + MUL(qz, qz)), xs, row0, span, width;
    int i, j, b, bins, y, y0, y1, whole = h; /* whole: last row that all lines down the cone reach */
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
        bin[b].nx = MUL(o->c, ux) >> 13; bin[b].nz = MUL(o->c, uz) >> 13;
        bin[b].kx = MUL(o->k, ux) >> 12; bin[b].kz = MUL(o->k, uz) >> 12;
        bin[b].kb = Q14(MUL(bin[b].kx, v->fx) + MUL(bin[b].kz, v->fz));
        far_ = za + (MUL(bin[b].kb, o->top - o->low) >> 16);
        bin[b].last = far_ > M / 8 ? h / 2 + (s32)(v->y - o->low) * focal / far_ : h;
        if (bin[b].last < whole) whole = bin[b].last;
    }

    bin[bins] = bin[bins - 1];

    k.bin = bin; k.t = t; k.near_ = t->near_[n][0];
    k.s = o->s; k.x = o->x; k.z = o->z; k.top = o->top;
    k.tint = o->tint << 5; k.tint2 = (o->tint + T_TREE2 - T_TREE) << 5;
    k.bins20 = bins << 20; k.whole = whole;
    k.edge[1] = (bins * 3 << 20) / 100; k.edge[2] = (bins * 6 << 20) / 100; k.edge[3] = (bins * 10 << 20) / 100; k.floor = t->floor;
    for (y = y0; y <= y1; y++) {
        s32 dy = (y << 8) + 128 - row0, left, right, at;
        int x, x1;
        if (dy <= 0) continue;
        left = xs + (line[0] * (dy >> 2) >> 10); right = xs + (line[32] * (dy >> 2) >> 10); /* 24.8 */
        x = (left + 127) >> 8; x1 = (right - 128) >> 8;
        if (x1 < x || x1 < 0 || x >= w) continue;
        k.step = ((s32)bins << 16) / (((right - left) >> 4) + 1) << 8;
        if (x < 0) x = 0;
        if (x1 >= w) x1 = w - 1;
        at = ((x << 8) + 128 - left) * (k.step >> 8);
        k.up = rise[y]; k.upup = MUL(k.up, k.up); k.y = y;
        k.drop2 = (ya - Q14(MUL(k.up, za))) * 2; /* the drop along the vertical through the tip */
        k.nd = Q14(MUL(k.up, o->s));
        k.span = right - left >= 32 << 8 ? 3 : right - left >= 16 << 8 ? 2 : right - left >= 8 << 8 ? 1 : 0;
        {
            u8 *p = out + y * w + x, *end = p + x1 - x + 1, *q;
            if (y % rows && y > y0) { /* cones stretch reflections downwards: repeat this tree's pixels above, trace the rest */
#define REPEATS(q) (((q) & 0x60) == k.tint)
                s32 on = at, step4 = k.step << 2;
                u32 tint4 = k.tint * 0x01010101u;
                for (; p < end; p++, on += k.step) {
                    if (y <= whole) while (!((p - out) & 3) && end - p >= 4 && *(u32 *)p == 0xffffffff && (*(u32 *)(p - w) & 0x60606060) == tint4) {
                        *(u32 *)p = *(u32 *)(p - w); p += 4; on += step4;
                    }
                    if (p < end && *p == UNSET && (y <= whole || y <= bin[on >> 20].last)) {
                        const u8 *a = p - w; /* or the pixel beside that, since each row is a little wider */
                        if (REPEATS(a[0]) || REPEATS(*++a) || (a - 2 >= out && REPEATS(*(a -= 2)))) { *p = *a; continue; }
                        for (q = p + 1; q < end && *q == UNSET && !REPEATS(q[-w]); q++) ;
                        i = q - p;
                        trace_run(&k, p, col + (p - (out + y * w)), i, on);
                        p += i - 1; on += k.step * (i - 1);
                    }
                }
            } else trace_run(&k, p, col + x, end - p, at);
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

void render(const struct Tables *t, const struct View *v, u8 *out, int w, int h, int rows) {
    static struct Column col[MAX_W];
    static s16 rise[MAX_H], depth[TREES], across[TREES];
    static u8 order[TREES];
    int focal = h * 887 >> 10, i, j, n = 0, x, y; /* 60 degrees high */
    u32 *q = (u32 *)out;
    for (i = w * h >> 4; i; i--) { *q++ = 0xffffffff; *q++ = 0xffffffff; *q++ = 0xffffffff; *q++ = 0xffffffff; }
    for (x = 0; x < w; x++) {
        s16 k = (s32)(2 * x + 1 - w) * (ONE / 2) / focal; /* right = (-fz, fx) */
        col[x].dx = v->fx - Q14(MUL(k, v->fz)); col[x].dz = v->fz + Q14(MUL(k, v->fx));
        col[x].dd = MUL(col[x].dx, col[x].dx) + MUL(col[x].dz, col[x].dz);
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
    for (i = 0; i < n; i++) tree(t, v, order[i], depth[order[i]], across[order[i]], out, w, h, focal, col, rise, rows);

    for (y = 0; y < h; y++) {
        u8 *p = out + y * w;
        s16 up = rise[y];
        if (up >= 0 || (s32)v->y * ONE >= -(s32)up * (15 * M)) { /* sky, or floor beyond 15 m */
            u8 c = up >= 0 ? t->sky[up >> 8] : HAZE;
            u32 c4 = c * 0x01010101u;
            for (x = w >> 2; x; x--, p += 4)
                if (*(u32 *)p == 0xffffffff) *(u32 *)p = c4;
                else for (i = 0; i < 4; i++) if (p[i] == UNSET) p[i] = c;
        } else {
            s16 d = (s32)v->y * ONE / -up;
            s32 a = MUL(d, col[0].dx) >> 6, b = MUL(d, col[0].dz) >> 6; /* world position, 8 more fraction bits */
            s32 da = ((MUL(d, col[w - 1].dx) >> 6) - a) / (w - 1), db = ((MUL(d, col[w - 1].dz) >> 6) - b) / (w - 1);
            a += (s32)v->x << 8; b = (u32)(b + ((s32)v->z << 8)) << 8; db = (u32)db << 8;
            fill_floor(p, w >> 2, a, b, da, db, t->floor);
        }
    }
}
