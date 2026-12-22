// Exact intersection, grid traversal and shading. Compiled as GLSL by the shaders and as
// C++ (through glm) by the self-test, so keep to syntax that is valid in both.
#ifdef __cplusplus
#define INOUT(T) T&
#define FN inline
#else
#define INOUT(T) inout T
#define FN
#endif

const int MAX_OBJ = 1300;      // 3 vec4 each; the block stays under 64 KB
const int GRID = 40;           // cells per side
const float CELL = 2.f;        // metres
const float HALF_WORLD = 40.f; // GRID*CELL/2
const int CELL_CAP = 4;        // objects per cell (one RGBA16UI texel)

const int SPHERE = 0, TREE = 1;
const int DIFFUSE = 0, CHROME = 1, GLASS = 2;
const int SKY = 0, FLOOR = 1;  // surface ids; object i is i+2
const int P_BODY = 0, P_TRUNK = 1, P_BASE = 2;

// a = centre xyz (trees: foot of trunk), radius (trees: canopy base)
// b = shape, material (trees: canopy slope; they are always chrome), total height, trunk height       c = colour rgb, trunk radius
struct Obj { vec4 a, b, c; };

struct Frame {
    vec4 eye;   // xyz, rays per retraced pixel
    vec4 fw;    // unit forward, near plane
    vec4 rt;    // right * tan(half fov x)
    vec4 up;    // up * tan(half fov y)
    vec4 sun;   // unit direction to sun, max object height
    vec4 res;   // internal width, height, ray density, samples per output pixel side
    vec4 q;     // ray depth, sharpness, floor pattern, shadows
    vec4 q2;    // brute force, pixel cone spread, debug view, object count
};

#ifdef __cplusplus
extern Obj OBJ[MAX_OBJ];
extern Frame F;
extern uvec4 CELLS[GRID * GRID];
FN uvec4 grid_cell(ivec2 c) { return CELLS[c.y * GRID + c.x]; }
#else
layout(std140, binding = 0) uniform SceneU { Obj OBJ[MAX_OBJ]; };
layout(std140, binding = 1) uniform FrameU { Frame F; };
#ifdef USE_GRID
layout(binding = 2) uniform usampler2D grid_tex;
uvec4 grid_cell(ivec2 c) { return texelFetch(grid_tex, c, 0); }
#endif
#endif

struct Hit { float t; int id; int part; };
const float FAR = 1e8f;
const float EPS = 1e-3f;

FN vec3 pixel_ray(vec2 px) {
    vec2 s = vec2(px.x / F.res.x * 2.f - 1.f, 1.f - px.y / F.res.y * 2.f);
    return normalize(vec3(F.fw) + s.x * vec3(F.rt) + s.y * vec3(F.up));
}

FN void isect(int i, vec3 o, vec3 d, INOUT(Hit) h) {
    vec4 a = OBJ[i].a, b = OBJ[i].b;
    vec3 c = vec3(a);
    if (int(b.x) == SPHERE) {
        vec3 q = o - c;
        float k = dot(q, d);
        vec3 e = q - k * d; // perpendicular offset: avoids cancellation far from the sphere
        float s = a.w * a.w - dot(e, e);
        if (s <= 0.f) return;
        s = sqrt(s);
        float t = -k - s; // rays never start inside a sphere: glass is crossed analytically
        if (t > EPS && t < h.t) { h.t = t; h.id = i + 2; h.part = P_BODY; }
        return;
    }
    float top = b.z, tb = b.w;
    // slide the origin next to the tree axis for precision
    float shift = max(dot(c + vec3(0.f, top * .5f, 0.f) - o, d) - top, 0.f);
    vec3 q = o + d * shift - c;
    float dd = max(d.x * d.x + d.z * d.z, 1e-9f), qd = q.x * d.x + q.z * d.z, qq = q.x * q.x + q.z * q.z;
    // where the ray is inside the vertical cylinder around the canopy, and how low it gets there
    float D = qd * qd - dd * (qq - a.w * a.w);
    if (D < 0.f) return;
    D = sqrt(D);
    float inv = 1.f / dd, u0 = (-qd - D) * inv, u1 = (-qd + D) * inv;
    if (u0 + shift > h.t || u1 + shift < EPS) return;
    float ya = q.y + max(u0, -shift) * d.y, yb = q.y + u1 * d.y;
    if (min(ya, yb) > top) return;
    bool low = min(ya, yb) < tb + EPS; // only then can the underside or trunk be hit
    // canopy side: x^2+z^2 = k^2 (top-y)^2
    float k2 = b.y * b.y, yy = q.y - top;
    float A = dd - k2 * d.y * d.y, B = qd - k2 * yy * d.y, C = qq - k2 * yy * yy;
    D = B * B - A * C;
    if (D > 0.f && abs(A) > 1e-9f) {
        D = sqrt(D);
        for (int s = 0; s < 2; s++) {
            float u = (-B + (s == 0 ? -D : D)) / A, t = u + shift, y = q.y + u * d.y;
            if (t > EPS && t < h.t && y >= tb && y <= top) { h.t = t; h.id = i + 2; h.part = P_BODY; }
        }
    }
    if (!low) return;
    // canopy underside
    if (d.y != 0.f) {
        float u = (tb - q.y) / d.y, t = u + shift;
        float r2 = qq + 2.f * u * qd + u * u * dd;
        if (t > EPS && t < h.t && r2 < a.w * a.w) { h.t = t; h.id = i + 2; h.part = P_BASE; }
    }
    // trunk
    float tr = OBJ[i].c.w;
    D = qd * qd - dd * (qq - tr * tr);
    if (D > 0.f) {
        float u = (-qd - sqrt(D)) * inv, t = u + shift, y = q.y + u * d.y;
        if (t > EPS && t < h.t && y >= 0.f && y <= tb) { h.t = t; h.id = i + 2; h.part = P_TRUNK; }
    }
}

FN int material(Hit h) {
    if (h.id == FLOOR || h.part == P_TRUNK) return DIFFUSE;
    return int(OBJ[h.id - 2].b.x) == TREE ? CHROME : int(OBJ[h.id - 2].b.y);
}

FN vec3 normal_at(Hit h, vec3 p) {
    if (h.id == FLOOR) return vec3(0.f, 1.f, 0.f);
    vec4 a = OBJ[h.id - 2].a, b = OBJ[h.id - 2].b;
    vec3 q = p - vec3(a);
    if (int(b.x) == SPHERE) return q / a.w;
    if (h.part == P_BASE) return vec3(0.f, -1.f, 0.f);
    float r = max(sqrt(q.x * q.x + q.z * q.z), 1e-6f);
    vec3 n = vec3(q.x / r, 0.f, q.z / r);
    if (h.part == P_TRUNK) return n;
    return normalize(n + vec3(0.f, b.y, 0.f));
}

#if defined(USE_GRID) || defined(__cplusplus)
// Nearest hit. shadow != 0: stop at the first opaque hit, and count glass in `veil`.
FN Hit closest(vec3 o, vec3 d, int shadow, INOUT(float) veil) {
    Hit h;
    h.t = FAR; h.id = SKY; h.part = P_BODY;
    if (d.y < -1e-6f && o.y > 0.f) { h.t = -o.y / d.y; h.id = FLOOR; }
    if (F.q2.x > .5f) { // brute force, for checking the grid
        int n = int(F.q2.w);
        for (int i = 0; i < n; i++) {
            Hit g = h;
            isect(i, o, d, g);
            if (g.id == h.id && g.t == h.t) continue;
            if (shadow != 0 && material(g) == GLASS) { veil *= .55f; continue; }
            h = g;
            if (shadow != 0) return h;
        }
        return h;
    }
    // clip to the slab that holds objects
    float tend = h.t, t0 = 0.f;
    vec2 op = vec2(o.x, o.z), dp = vec2(d.x, d.z);
    dp = vec2(abs(dp.x) < 1e-7f ? 1e-7f : dp.x, abs(dp.y) < 1e-7f ? 1e-7f : dp.y);
    if (d.y > 0.f) tend = min(tend, (F.sun.w - o.y) / d.y);
    else if (o.y > F.sun.w) t0 = (F.sun.w - o.y) / min(d.y, -1e-7f);
    vec2 inv = vec2(1.f / dp.x, 1.f / dp.y);
    vec2 ta = (vec2(-HALF_WORLD) - op) * inv, tb = (vec2(HALF_WORLD) - op) * inv;
    vec2 lo = min(ta, tb), hi = max(ta, tb);
    t0 = max(t0, max(lo.x, lo.y));
    tend = min(tend, min(hi.x, hi.y));
    if (t0 >= tend) return h;
    vec2 g = (op + dp * t0 + vec2(HALF_WORLD)) / CELL;
    ivec2 c = clamp(ivec2(floor(g)), ivec2(0), ivec2(GRID - 1));
    ivec2 stp = ivec2(dp.x > 0.f ? 1 : -1, dp.y > 0.f ? 1 : -1);
    vec2 dt = abs(inv) * CELL;
    vec2 edge = (vec2(c) + vec2(dp.x > 0.f ? 1.f : 0.f, dp.y > 0.f ? 1.f : 0.f)) * CELL - vec2(HALF_WORLD);
    vec2 tm = (edge - op) * inv;
    ivec4 seen = ivec4(-1); // recently tested objects: wide ones sit in several cells
    for (int s = 0; s < 2 * GRID; s++) {
        uvec4 cell = grid_cell(c); // object index + 1, zero-terminated
        for (int k = 0; k < CELL_CAP; k++) {
            int i = int(cell[k]) - 1;
            if (i < 0) break;
            if (i == seen.x || i == seen.y || i == seen.z || i == seen.w) continue;
            seen = ivec4(i, seen.x, seen.y, seen.z);
            Hit g2 = h;
            isect(i, o, d, g2);
            if (g2.id == h.id && g2.t == h.t) continue;
            if (shadow != 0) {
                if (material(g2) != GLASS) return g2;
                veil *= .55f;
                continue;
            }
            h = g2;
        }
        float te = min(tm.x, tm.y);
        if (h.t <= te || te >= tend) break;
        if (tm.x < tm.y) { c.x += stp.x; tm.x += dt.x; } else { c.y += stp.y; tm.y += dt.y; }
        if (c.x < 0 || c.y < 0 || c.x >= GRID || c.y >= GRID) break;
    }
    return h;
}

// Fraction of sunlight reaching p. Glass dims it instead of blocking it.
FN float sunlight(vec3 p, vec3 n) {
    float l = dot(n, vec3(F.sun));
    if (l <= 0.f) return 0.f;
    if (F.q.w < .5f) return l;
    float veil = 1.f;
    Hit h = closest(p + n * (2.f * EPS), vec3(F.sun), 1, veil);
    return h.id == SKY ? l * veil : 0.f;
}
#endif

FN vec3 sky(vec3 d) {
    float y = clamp(d.y, 0.f, 1.f);
    vec3 c = mix(vec3(.78f, .87f, 1.f), vec3(.08f, .22f, .68f), pow(y, .55f));
    float s = max(dot(d, vec3(F.sun)), 0.f);
    return c + vec3(1.f, .93f, .8f) * (3.f * pow(s, 900.f) + .18f * pow(s, 24.f));
}

// Square wave (1 on even metres) averaged over a window of width w.
FN float stripe(float x, float w) {
    float a = x - .5f * w, b = x + .5f * w;
    float ia = floor(a * .5f) + min(a - 2.f * floor(a * .5f), 1.f);
    float ib = floor(b * .5f) + min(b - 2.f * floor(b * .5f), 1.f);
    return (ib - ia) / w;
}

// w = ray footprint width at the hit
FN vec3 floor_colour(vec3 p, vec3 d, float w) {
    vec2 f = vec2(w) + w * abs(vec2(d.x, d.z)) / max(abs(d.y), 1e-4f);
    f = max(f, vec2(1e-3f));
    float a = stripe(p.x, f.x), b = stripe(p.z, f.y);
    if (F.q.z > .5f) // gingham: overlapping red bands
        return mix(vec3(.93f, .92f, .88f), vec3(.72f, .03f, .04f), (a + b) * .5f);
    return mix(vec3(.85f, .06f, .04f), vec3(.95f, .82f, .1f), a * b + (1.f - a) * (1.f - b));
}

FN vec3 albedo(Hit h, vec3 p, vec3 d, float w) {
    if (h.id == FLOOR) return floor_colour(p, d, w);
    vec3 trunk = mix(vec3(.30f, .17f, .08f), vec3(.46f, .29f, .15f), fract(float(h.id) * .618f));
    return h.part == P_TRUNK ? trunk : vec3(OBJ[h.id - 2].c);
}

FN vec3 lit(vec3 alb, vec3 n, float sun) {
    return alb * (vec3(.30f, .34f, .42f) * (.75f + .25f * n.y) + vec3(1.f, .93f, .8f) * (.95f * sun));
}

FN float fresnel(float c, float f0) {
    float k = 1.f - clamp(c, 0.f, 1.f), k2 = k * k;
    return f0 + (1.f - f0) * k2 * k2 * k;
}

#if defined(USE_GRID) || defined(__cplusplus)
// Light arriving along (o,d), whose first hit h is chrome or glass. w = footprint at o, sp = its growth per metre.
// ponytail: one saved reflection branch, taken at the first glass hit; later glass reflects only sky.
FN vec3 radiance(Hit h, vec3 o, vec3 d, float w, float sp) {
    vec3 col = vec3(0.f), tr = vec3(1.f);
    vec3 so = o, sd = d, str = vec3(0.f);
    float sw = 0.f, ssp = 0.f;
    int bounce = 0, sb = 0, saved = 0;
    int depth = int(F.q.x);
    float none = 1.f;
    for (int k = 0; k < 40; k++) {
        if (k > 0) h = closest(o, d, 0, none);
        bool done = true;
        if (h.id == SKY) {
            col += tr * sky(d);
        } else {
            vec3 p = o + d * h.t;
            float fw = w + sp * h.t;
            vec3 n = normal_at(h, p);
            int m = material(h);
            if (m == DIFFUSE) {
                col += tr * lit(albedo(h, p, d, fw), n, sunlight(p, n));
            } else {
                Obj ob = OBJ[h.id - 2];
                vec3 tint = vec3(ob.c), r = reflect(d, n);
                float c = -dot(d, n);
                float curve = h.part == P_BASE ? 0.f : 2.f * fw / ob.a.w;
                if (bounce >= depth) {
                    col += tr * tint * sky(r);
                } else if (m == CHROME) {
                    tr *= mix(tint, vec3(1.f), fresnel(c, 0.f));
                    o = p + n * EPS; d = r; w = fw; sp += curve;
                    done = false;
                } else {
                    float f = fresnel(c, .04f);
                    if (saved == 0) {
                        saved = 1; so = p + n * EPS; sd = r; str = tr * f; sw = fw; ssp = sp + curve; sb = bounce + 1;
                    } else col += tr * f * sky(r);
                    // straight through the solid sphere: refract, cross, refract
                    vec3 e = refract(d, n, 1.f / 1.5f);
                    float len = -2.f * dot(n, e) * ob.a.w;
                    p += e * len;
                    n = normalize(p - vec3(ob.a));
                    tr *= (1.f - f) * (1.f - f) * pow(tint, vec3(len / (2.f * ob.a.w)));
                    o = p + n * EPS; d = normalize(refract(e, -n, 1.5f)); w = fw; sp += curve;
                    done = false;
                }
                bounce++;
                if (max(tr.x, max(tr.y, tr.z)) < .01f) done = true;
            }
        }
        if (!done) continue;
        if (saved != 1) break;
        saved = 2;
        o = so; d = sd; tr = str; w = sw; sp = ssp; bounce = sb;
        if (max(tr.x, max(tr.y, tr.z)) < .01f) break;
    }
    return col;
}
#endif
