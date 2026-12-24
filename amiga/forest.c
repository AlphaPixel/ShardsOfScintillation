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

/* Two pixels to fill between without tracing: the same colour, or neighbouring shades of sky */
#define ALIKE(a, b) ((a) == (b) || ((u8)((a) - (b) + 1) <= 2 && !(((a) | (b)) & 16) && !(((a) ^ (b)) & 0xe0)))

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

/* The exact reflected ray at one pixel; 0 if it goes nearly straight up */
int reflect(const struct Row *r, const struct Column *c, s32 at, struct Ray *o) {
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

/* Fills the UNSET pixels p..end that match in this tree's rows sw bytes above and below. tint is 1 to 3, << 5 */
void fill_between(u8 *p, u8 *end, int sw, int tint) {
    for (; p < end; p++) if (*p == UNSET && (p[sw] & 0x60) == tint && ALIKE(p[-sw], p[sw])) *p = p[sw];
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

static u32 slope(u32 a, u32 b, int shift) { /* per pixel, for a pair */
    s16 hi = (s16)((b >> 16) - (a >> 16)) >> shift, lo = (s16)(b - a) >> shift;
    return ((u32)hi << 16) + lo;
}

#define MEAN(a, b) (((a) & (b)) + ((((a) ^ (b)) & 0xfffefffe) >> 1)) /* of the unsigned halves */
#define FLIP 0x80008000u /* makes signed halves sort as unsigned ones */

/* Rays wait here, so that many are traced per call. All leave from one tree, and from rows that do not depend on each other */
enum { QUEUE = 1024 }; /* more than MAX_W */
static struct Ray rays[QUEUE], *queued = rays;

/* Traces the queue, then the pixels between two of its rays that came out different */
static void flush(const struct Row *r) {
    static struct Ray between[QUEUE];
    struct Ray *o = between;
    const struct Ray *k;
    trace_rays(r, rays, queued);
    for (k = rays + 1; k < queued; k++) if (k->out - k[-1].out == 2) {
        u8 *mid = k->out - 1;
        if (*mid != UNSET) continue;
        if (ALIKE(mid[-1], mid[1])) *mid = mid[1];
        else {
            o->xz = k[-1].xz + slope(k[-1].xz, k->xz, 1);
            o->dir = MEAN(k[-1].dir ^ FLIP, k->dir ^ FLIP) ^ FLIP; o->ym = MEAN(k[-1].ym ^ FLIP, k->ym ^ FLIP) ^ FLIP;
            o->out = mid; o++;
        }
    }
    trace_rays(r, between, o);
    queued = rays;
}

/* Queues every second one of n pixels of a tree on one row, and the last.
   Reflected rays change smoothly along a row, so most are interpolated between exact ones: up to 8 pixels apart in
   the middle, and closer near the sides, where the cone curves away. */
static void trace_run(const struct Row *r, u8 *p, const struct Column *c, int n, s32 at) {
    struct Ray *q, a, b;
    int ready = 0; /* `a` is already the exact ray here */
    if (queued + n > rays + QUEUE) flush(r);
    for (q = queued; n > 0;) {
        int s = n > 2 ? r->span : 0, m, i;
        while (s && (n <= 1 << s || at < r->edge[s] || at + (r->step << s) >= r->bins20 - r->edge[s])) s--;
        if (s < 2) {
            m = r->all || n == 2 ? 1 : 2;
            if (ready) *q = a;
            else if (!reflect(r, c, at, q)) { *p = r->tint | (SKY0 + SKY_N - 1); m = 1; goto next; }
            q->out = p; q++; ready = 0;
        } else {
            u32 xz, dir, ym;
            m = 1 << s;
            if (!ready && !reflect(r, c, at, &a)) { *p = r->tint | (SKY0 + SKY_N - 1); m = 1; goto next; }
            if (!reflect(r, c + m, at + (r->step << s), &b)) b = a; /* only when looking straight along the slope */
            xz = slope(a.xz, b.xz, s - 1); dir = slope(a.dir, b.dir, s - 1); ym = slope(a.ym, b.ym, s - 1);
            for (i = 0; i < m; i += 2) {
                *q = a; q->out = p + i; q++;
                a.xz += xz; a.dir += dir; a.ym += ym;
            }
            a = b; ready = 1;
        }
    next:
        p += m; c += m; n -= m;
        if (n > 0) at += r->step * m;
    }
    queued = q;
}

/* A tree's chrome balls, where nothing nearer is. Those facing the eye go before their tree and the others after it, so
   that only their overhang shows. They reflect sky and floor, but no trees, and trees do not reflect them. */
static void ornaments(const struct Tables *t, const struct View *v, int n, u8 *out, int w, int h, int focal,
                      const struct Ball *ball, s16 ex, s16 ez, s32 cosd, int front) {
    const struct Ornament *o = t->ornament[n], *last = o + ORNAMENTS;
    for (; o < last; o++) {
        s16 qx = o->x - v->x, qz = o->z - v->z, za = Q14(MUL(qx, v->fx) + MUL(qz, v->fz)), xa, inv;
        s32 cx, cy, r, rr; /* 1/16 pixels */
        int x, y, x0, x1, y0, y1;
        if (((MUL(ex, o->ux) + MUL(ez, o->uz)) >> 14 >= cosd) != front || za < M / 2) continue;
        r = (s32)o->r * focal * 16 / za;
        if (r < 10) continue;
        xa = Q14(MUL(qz, v->fx) - MUL(qx, v->fz));
        cx = w * 8 + (s32)xa * focal * 16 / za; cy = h * 8 + (s32)(v->y - o->y) * focal * 16 / za;
        inv = (8 << 12) / (r + 1); rr = r * r;
        x0 = (cx - r + 7) >> 4; x1 = (cx + r - 8) >> 4; y0 = (cy - r + 7) >> 4; y1 = (cy + r - 8) >> 4;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 >= w) x1 = w - 1;
        if (y1 >= h) y1 = h - 1;
        for (y = y0; y <= y1; y++) {
            s16 dy = y * 16 + 8 - cy, dx = x0 * 16 + 8 - cx;
            const struct Ball *row = ball + ((MUL(dy, inv) >> 12) + 8) * 16 + 8;
            u8 *p = out + y * w + x0;
            for (x = x0; x <= x1; x++, p++, dx += 16) {
                const struct Ball *b;
                if (*p != UNSET || MUL(dx, dx) + MUL(dy, dy) > rr) continue;
                b = row + (MUL(dx, inv) >> 12);
                if (b->colour >= 0) *p = o->tint | b->colour;
                else {
                    u16 fx = o->x + (MUL(o->y, b->right) >> 12), fz = o->z + (MUL(o->y, b->ahead) >> 12);
                    *p = o->tint | t->floor[(fz & 0xff00) | (fx >> 8)];
                }
            }
        }
    }
}

static void tree(const struct Tables *t, const struct View *v, int n, s16 za, s16 xa, u8 *out, int w, int h, int focal,
                 const struct Column *col, const s16 *rise, const struct Ball *ball, int all) {
    const struct Tree *o = &t->tree[n];
    static struct Bin bin[BINS + 1]; /* rounding can step one past the end */
    struct Row k;
    static s16 line[34], angle[34];
    s16 qx = o->x - v->x, qz = o->z - v->z, ex, ez, lx, lz, limit, ya = o->top - v->y;
    s32 rho = isqrt(MUL(qx, qx) + MUL(qz, qz)), xs, row0, span, width;
    int j, b, bins, y, y0, y1, step, pace, whole = h; /* whole: last row that all lines down the cone reach */
    s32 cosd = MUL(o->k, ya) / rho; /* where the cone turns away from the eye */
    if (cosd > ONE - 64) return;
    limit = cosd >= 0 ? t->acos_[cosd >> 6] : ANG / 2 - t->acos_[-cosd >> 6];
    ex = -((s32)qx * ONE / rho); ez = -((s32)qz * ONE / rho); lx = -ez; lz = ex;
    xs = ((w << 8) >> 1) + (s32)xa * focal / za * 256 + ((s32)xa * focal % za) * 256 / za; /* 24.8 pixels */
    row0 = ((h << 8) >> 1) - ((s32)ya * focal * 16 / za) * 16;

    ornaments(t, v, n, out, w, h, focal, ball, ex, ez, cosd, 1);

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
    bins = all && width > 180 ? 512 : width > 90 ? 128 : width > 40 ? 64 : 32;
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
    k.all = all; k.bins20 = bins << 20;
    k.edge[1] = (bins * 3 << 20) / 100; k.edge[2] = (bins * 6 << 20) / 100; k.edge[3] = (bins * 10 << 20) / 100; k.floor = t->floor;
    /* Every 8th row, then the rows halfway between, and so on: pixels that match above and below are filled, not traced */
    for (step = all ? 1 : 8; step; flush(&k), step >>= 1)
    for (y = all ? y0 : step == 8 ? (y0 + 7) & -8 : ((y0 + step - 1) & -(2 * step)) + step, pace = all || step == 8 ? step : 2 * step; y <= y1; y += pace) {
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
        k.up = rise[y]; k.upup = MUL(k.up, k.up);
        k.drop2 = (ya - Q14(MUL(k.up, za))) * 2; /* the drop along the vertical through the tip */
        k.nd = Q14(MUL(k.up, o->s));
        k.span = all ? 0 : right - left >= 32 << 8 ? 3 : right - left >= 16 << 8 ? 2 : right - left >= 8 << 8 ? 1 : 0;
        {
            u8 *p = out + y * w + x, *end = p + x1 - x + 1, *q;
            int sw = !all && step < 8 && y - step >= y0 && y + step <= y1 ? step * w : 0; /* to the rows to fill between, if any */
#define HAS_UNSET(v) (((v) - 0x01010101) & ~(v) & 0x80808080)
            const u8 *row = out + y * w;
            if (y > whole) { /* the cone's edge curves up at both sides */
                while (p < end && y > bin[at >> 20].last) { p++; at += k.step; }
                while (p < end && y > bin[(at + (s32)(end - 1 - p) * k.step) >> 20].last) end--;
            }
            if (sw) fill_between(p, end, sw, k.tint);
            for (;;) {
                const u8 *from = p;
                while (p < end && *p != UNSET) {
                    p++;
                    if (!((p - out) & 3)) while (p < end && !HAS_UNSET(*(u32 *)p)) p += 4;
                }
                if (p >= end) break;
                at += (p - from) * k.step;
                for (q = p + 1; q < end && *q == UNSET; q++) ;
                trace_run(&k, p, col + (p - row), q - p, at);
                at += (q - p) * k.step;
                p = q;
            }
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
    ornaments(t, v, n, out, w, h, focal, ball, ex, ez, cosd, 0);
}

void render(const struct Tables *t, const struct View *v, u8 *out, int w, int h, int all) {
    static struct Column col[MAX_W];
    static s16 rise[MAX_H], depth[TREES], across[TREES];
    static u8 order[TREES];
    static struct Ball ball[256];
    int focal = h * 887 >> 10, i, j, n = 0, x, y; /* 60 degrees high */
    u32 *q = (u32 *)out;
    for (i = w * h >> 4; i; i--) { *q++ = 0; *q++ = 0; *q++ = 0; *q++ = 0; }
    for (x = 0; x < w; x++) {
        s16 k = (s32)(2 * x + 1 - w) * (ONE / 2) / focal; /* right = (-fz, fx) */
        col[x].dx = v->fx - Q14(MUL(k, v->fz)); col[x].dz = v->fz + Q14(MUL(k, v->fx));
        col[x].dd = MUL(col[x].dx, col[x].dx) + MUL(col[x].dz, col[x].dz);
    }
    for (y = 0; y < h; y++) rise[y] = (s32)(h - 1 - 2 * y) * (ONE / 2) / focal;

    for (i = 0; i < 256; i++) { /* turn what the balls show to face the eye */
        const struct Ball *b = &t->ball[i];
        ball[i].colour = b->colour;
        if (b->colour >= 0) continue;
        ball[i].right = Q14(MUL(b->ahead, v->fx) - MUL(b->right, v->fz)); /* now x and z */
        ball[i].ahead = Q14(MUL(b->ahead, v->fz) + MUL(b->right, v->fx));
    }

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
    for (i = 0; i < n; i++) tree(t, v, order[i], depth[order[i]], across[order[i]], out, w, h, focal, col, rise, ball, all);

    for (y = h / 2; y < h; y++) { /* the rows above are sky */
        u8 *p = out + y * w;
        s16 up = rise[y];
        if ((s32)v->y * ONE >= -(s32)up * (15 * M)) { /* floor beyond 15 m */
            for (x = w >> 2; x; x--, p += 4)
                if (!*(u32 *)p) *(u32 *)p = HAZE * 0x01010101u;
                else for (i = 0; i < 4; i++) if (p[i] == UNSET) p[i] = HAZE;
        } else {
            s16 d = (s32)v->y * ONE / -up;
            s32 a = MUL(d, col[0].dx) >> 6, b = MUL(d, col[0].dz) >> 6; /* world position, 8 more fraction bits */
            s32 da = ((MUL(d, col[w - 1].dx) >> 6) - a) / (w - 1), db = ((MUL(d, col[w - 1].dz) >> 6) - b) / (w - 1);
            a += (s32)v->x << 8; b = (u32)(b + ((s32)v->z << 8)) << 8; db = (u32)db << 8;
            fill_floor(p, w >> 2, a, b, da, db, t->floor);
        }
    }
}
