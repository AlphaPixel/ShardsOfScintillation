// Exact intersection, grid traversal and shading. Compiled as GLSL by the shaders and as
// C++ (through glm) by the self-test, so keep to syntax that is valid in both.
#ifdef __cplusplus
#define INOUT(T) T&
#define FN inline
#else
#define INOUT(T) inout T
#define FN
#endif

const int MAX_OBJ = 2040;      // 32 bytes each; the block stays under 64 KB
const int GRID = 40;           // cells per side
const float CELL = 2.f;        // metres
const float HALF_WORLD = 40.f; // GRID*CELL/2
const int CELL_CAP = 4;        // objects per cell (one RGBA16UI texel)

// Shapes. a = centre (trees and groups: foot) and horizontal radius; p, q, s depend on the shape:
const int SPHERE = 0; // none
const int TREE = 1;   // canopy slope, total height, trunk height
const int BOX = 2;    // half height, then cos and sin of the turn divided by the half width
const int OCTA = 3;   // half height
const int GROUP = 4;  // height, 1 if the last part is an octahedron, then the parts' spacing in height or 0.
                      // An invisible cylinder around `count` parts from `first`; the other parts are spheres
const int BOUND = 5;  // none. A sphere of negative radius in a group's list: rays that miss it skip the next `count` parts

// Materials
const int DIFFUSE = 0, CHROME = 1, GLASS = 2;
const int COATED = 3; // diffuse and mirror mixed; the palette's alpha is the diffuse share
const int WRAP = 4;   // 4..7: gift wrap. Colour c is metal, c+1 matte paper, c+2 a metal ribbon

const int SKY = 0, FLOOR = 1;  // surface ids; object i is i+2
const int P_BODY = 0, P_TRUNK = 1, P_BASE = 2; // tree parts; for boxes and octahedra the part is the face

struct Obj {
    vec4 a;
    uint tag; // shape:3 material:3 colour:6 count:8 first:12
    float p, q, s;
};
const float SLACK = .2f;  // evenly spaced parts reach at most this far above or below their even heights
const float TRUNK = .16f; // trunk radius / canopy radius

struct Frame {
    vec4 eye;   // xyz, rays per retraced pixel
    vec4 fw;    // unit forward, near plane
    vec4 rt;    // right * tan(half fov x), internal / output width when upscaling, else 1
    vec4 up;    // up * tan(half fov y), the same for height
    vec4 sun;   // unit direction to sun, max object height
    vec4 res;   // internal width, height, ray density, samples per output pixel side
    vec4 q;     // ray depth, sharpness, floor pattern, shadows
    vec4 q2;    // brute force, pixel cone spread, debug view, objects in the grid
    vec4 pal[64];
    vec4 far[32]; // the average view through the forest, by a ray's rise from straight down to straight up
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

FN int shape(int i) { return int(OBJ[i].tag & 7u); }
FN int obj_mat(int i) { return int((OBJ[i].tag >> 3) & 7u); }
FN int colour(int i) { return int((OBJ[i].tag >> 6) & 63u); }
FN int count(int i) { return int((OBJ[i].tag >> 12) & 255u); }
FN int first(int i) { return int(OBJ[i].tag >> 20); }

FN void isect_sphere(int i, vec3 o, vec3 d, INOUT(Hit) h) {
    vec4 a = OBJ[i].a;
    vec3 q = o - vec3(a);
    float k = dot(q, d);
    vec3 e = q - k * d; // perpendicular offset: avoids cancellation far from the sphere
    float s = a.w * a.w - dot(e, e);
    if (s <= 0.f) return;
    float t = -k - sqrt(s); // rays never start inside a sphere: glass is crossed analytically
    if (t > EPS && t < h.t) { h.t = t; h.id = i + 2; h.part = P_BODY; }
}

FN void isect_tree(int i, vec3 o, vec3 d, INOUT(Hit) h) {
    Obj ob = OBJ[i]; // one fetch
    vec4 a = ob.a;
    vec3 c = vec3(a);
    float top = ob.q, tb = ob.s, slope = ob.p;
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
    float k2 = slope * slope, yy = q.y - top;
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
    float tr = a.w * TRUNK;
    D = qd * qd - dd * (qq - tr * tr);
    if (D > 0.f) {
        float u = (-qd - sqrt(D)) * inv, t = u + shift, y = q.y + u * d.y;
        if (t > EPS && t < h.t && y >= 0.f && y <= tb) { h.t = t; h.id = i + 2; h.part = P_TRUNK; }
    }
}

// Into a box's own space, where it is the cube from -1 to 1.
FN vec3 box_space(int i, vec3 v) {
    Obj ob = OBJ[i];
    return vec3(v.x * ob.q + v.z * ob.s, v.y / ob.p, v.z * ob.q - v.x * ob.s);
}

FN void isect_box(int i, vec3 o, vec3 d, INOUT(Hit) h) {
    vec4 a = OBJ[i].a;
    vec3 v = o - vec3(a), v2 = v - dot(v, d) * d;
    float high = OBJ[i].p;
    if (dot(v2, v2) > a.w * a.w + high * high) return; // misses the sphere around it
    vec3 q = box_space(i, v), e = box_space(i, d);
    e = vec3(abs(e.x) < 1e-7f ? 1e-7f : e.x, abs(e.y) < 1e-7f ? 1e-7f : e.y, abs(e.z) < 1e-7f ? 1e-7f : e.z);
    vec3 inv = vec3(1.f / e.x, 1.f / e.y, 1.f / e.z), m = q * inv, k = abs(inv);
    vec3 near = -m - k, far = -m + k;
    float t = max(near.x, max(near.y, near.z));
    if (t <= EPS || t >= h.t || t > min(far.x, min(far.y, far.z))) return;
    h.t = t; h.id = i + 2;
    if (t == near.x) h.part = e.x > 0.f ? 0 : 1;
    else if (t == near.y) h.part = e.y > 0.f ? 2 : 3;
    else h.part = e.z > 0.f ? 4 : 5;
}

FN void isect_octa(int i, vec3 o, vec3 d, INOUT(Hit) h) { // |x| + |y| + |z| = 1 once scaled: four slabs
    vec4 a = OBJ[i].a;
    vec3 k = vec3(1.f / a.w, 1.f / OBJ[i].p, 1.f / a.w), q = (o - vec3(a)) * k, e = d * k;
    float t0 = -FAR, t1 = FAR;
    int part = 0;
    for (int f = 0; f < 4; f++) {
        vec3 n = vec3(1.f, (f & 1) != 0 ? -1.f : 1.f, (f & 2) != 0 ? -1.f : 1.f);
        float en = dot(e, n), qn = dot(q, n);
        if (abs(en) < 1e-7f) en = 1e-7f;
        float inv = 1.f / en, lo = -qn * inv - abs(inv), hi = -qn * inv + abs(inv);
        if (lo > t0) { t0 = lo; part = f + (en > 0.f ? 4 : 0); }
        t1 = min(t1, hi);
    }
    if (t0 > EPS && t0 < t1 && t0 < h.t) { h.t = t0; h.id = i + 2; h.part = part; }
}

FN void isect_shape(int i, vec3 o, vec3 d, INOUT(Hit) h) {
    int k = shape(i);
    if (k == TREE) isect_tree(i, o, d, h);
    else if (k == SPHERE) isect_sphere(i, o, d, h);
    else if (k == BOX) isect_box(i, o, d, h);
    else if (k == OCTA) isect_octa(i, o, d, h);
}

FN void isect(int i, vec3 o, vec3 d, INOUT(Hit) h) {
    Obj ob = OBJ[i];
    if (int(ob.tag & 7u) != GROUP) { isect_shape(i, o, d, h); return; }
    vec3 q = o - vec3(ob.a);
    float dd = max(d.x * d.x + d.z * d.z, 1e-9f), qd = q.x * d.x + q.z * d.z;
    float D = qd * qd - dd * (q.x * q.x + q.z * q.z - ob.a.w * ob.a.w);
    if (D < 0.f) return;
    D = sqrt(D);
    float inv = 1.f / dd, u0 = max((-qd - D) * inv, 0.f), u1 = min((-qd + D) * inv, h.t);
    if (u0 > u1) return;
    float ya = q.y + u0 * d.y, yb = q.y + u1 * d.y;
    if (min(ya, yb) > ob.p || max(ya, yb) < 0.f) return;
    int c = int(ob.tag >> 20), end = c + int((ob.tag >> 12) & 255u);
    if (ob.q > 0.f) isect_octa(--end, o, d, h);
    if (ob.s > 0.f) { // evenly spaced upwards: go straight to those the ray is level with
        float base = OBJ[c].a.y - ob.a.y, inv_s = 1.f / ob.s;
        int last = c + int(floor((max(ya, yb) + SLACK - base) * inv_s));
        c += max(int(ceil((min(ya, yb) - SLACK - base) * inv_s)), 0);
        end = min(end, last + 1);
    }
    for (int guard = 0; c < end && guard < 256; guard++, c++) {
        vec4 b = OBJ[c].a;
        vec3 v = o - vec3(b);
        float k = dot(v, d);
        vec3 e = v - k * d;
        float s = b.w * b.w - dot(e, e);
        if (b.w < 0.f) { // a bound: skip its parts if the ray misses it or has passed it
            if (s < 0.f || (k > 0.f && dot(v, v) > b.w * b.w)) c += count(c);
        } else if (s > 0.f) {
            float t = -k - sqrt(s);
            if (t > EPS && t < h.t) { h.t = t; h.id = c + 2; h.part = P_BODY; }
        }
    }
}

// The object's material class. Only DIFFUSE surfaces are plain: the rest need `surface` below.
FN int material(Hit h) {
    if (h.id == FLOOR || (h.part == P_TRUNK && shape(h.id - 2) == TREE)) return DIFFUSE;
    return obj_mat(h.id - 2);
}

FN vec3 normal_at(Hit h, vec3 p) {
    if (h.id == FLOOR) return vec3(0.f, 1.f, 0.f);
    int i = h.id - 2, k = shape(i);
    vec4 a = OBJ[i].a;
    vec3 q = p - vec3(a);
    if (k == SPHERE) return q / a.w;
    if (k == BOX) {
        float s = (h.part & 1) != 0 ? 1.f : -1.f;
        if (h.part / 2 == 1) return vec3(0.f, s, 0.f);
        vec2 x = normalize(vec2(OBJ[i].q, OBJ[i].s)) * s;
        return h.part / 2 == 0 ? vec3(x.x, 0.f, x.y) : vec3(-x.y, 0.f, x.x);
    }
    if (k == OCTA) {
        float s = h.part >= 4 ? -1.f : 1.f;
        return normalize(vec3(s / a.w, ((h.part & 1) != 0 ? -s : s) / OBJ[i].p, ((h.part & 2) != 0 ? -s : s) / a.w));
    }
    if (h.part == P_BASE) return vec3(0.f, -1.f, 0.f);
    float r = max(sqrt(q.x * q.x + q.z * q.z), 1e-6f);
    vec3 n = vec3(q.x / r, 0.f, q.z / r);
    if (h.part == P_TRUNK) return n;
    return normalize(n + vec3(0.f, OBJ[i].p, 0.f));
}

// Resolves colour and material at a point. Gift wrap picks metal or paper here, so each hit still follows one path.
FN int surface(Hit h, vec3 p, INOUT(vec4) col) {
    int i = h.id - 2, m = obj_mat(i), c = colour(i);
    if (m < WRAP) { col = F.pal[c]; return m; }
    vec3 q = box_space(i, p - vec3(OBJ[i].a));
    int axis = h.part / 2;
    vec2 u = axis == 0 ? vec2(q.z, q.y) : (axis == 1 ? vec2(q.x, q.z) : vec2(q.x, q.y));
    if (abs(u.x) < .14f || (axis == 1 && abs(u.y) < .14f)) { col = F.pal[c + 2]; return CHROME; }
    bool metal;
    vec2 g = u * 2.5f;
    if (m == WRAP) metal = fract((floor(g.x) + floor(g.y)) * .5f) < .25f;    // checkerboard
    else if (m == WRAP + 1) metal = fract((g.x + g.y) * .6f) < .5f;          // diagonal stripes
    else if (m == WRAP + 2) { vec2 f = fract(g) - .5f; metal = dot(f, f) < .1f; } // dots
    else metal = (fract(g.x) < .5f) != (fract(g.y * .5f) < .1f);               // stripes with bands
    col = F.pal[metal ? c : c + 1];
    return metal ? CHROME : DIFFUSE;
}

#if defined(USE_GRID) || defined(__cplusplus)
// Nearest hit. shadow != 0: stop at the first opaque hit, and count glass in `veil`.
FN Hit closest(vec3 o, vec3 d, int shadow, INOUT(float) veil) {
    Hit h;
    h.t = FAR; h.id = SKY; h.part = P_BODY;
    if (d.y < -1e-6f && o.y > 0.f) { h.t = -o.y / d.y; h.id = FLOOR; }
#ifdef __cplusplus
    if (F.q2.x > .5f) { // brute force, for checking the grid. Left out of the shaders, where size costs speed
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
#endif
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

// Fraction of sunlight reaching p. Glass dims it instead of blocking it. `traced` does the same inside its loop.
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

// For plain diffuse surfaces.
FN vec3 albedo(Hit h, vec3 p, vec3 d, float w) {
    if (h.id == FLOOR) return floor_colour(p, d, w);
    if (shape(h.id - 2) == TREE) return mix(vec3(.30f, .17f, .08f), vec3(.46f, .29f, .15f), fract(float(h.id) * .618f));
    return vec3(F.pal[colour(h.id - 2)]);
}

FN vec3 lit(vec3 alb, vec3 n, float sun) {
    return alb * (vec3(.30f, .34f, .42f) * (.75f + .25f * n.y) + vec3(1.f, .93f, .8f) * (.95f * sun));
}

FN float fresnel(float c, float f0) {
    float k = 1.f - clamp(c, 0.f, 1.f), k2 = k * k;
    return f0 + (1.f - f0) * k2 * k2 * k;
}

// What a ray that is not followed any further probably sees.
FN vec3 far_view(vec3 d) {
    float x = clamp(d.y * 16.f + 15.5f, 0.f, 30.999f);
    int i = int(x);
    return mix(vec3(F.far[i]), vec3(F.far[i + 1]), x - float(i));
}

#if defined(USE_GRID) || defined(__cplusplus)
// Everything along the ray (o,d) that needs more rays, given its first hit h: the final colour, except that a plain
// diffuse first hit gives its sunlight (in .x) for `finish` to colour. sp = growth of the ray's footprint per metre.
// Shadow rays are steps of the same loop, so the shader holds a single copy of `closest`. Two copies run far slower.
// Known limit: one saved reflection branch, taken at the first glass hit; later glass reflects only the average view.
FN vec3 traced(Hit h, vec3 o, vec3 d, float sp) {
    vec3 col = vec3(0.f), tr = vec3(1.f);
    if (h.id == SKY) return col;
    vec3 sun = vec3(F.sun);
    vec3 so = o, sd = d, str = vec3(0.f), po = o, sunny = vec3(0.f);
    float w = 0.f, sw = 0.f, ssp = 0.f;
    int bounce = 0, sb = 0, saved = 0;
    int depth = int(F.q.x);
    bool shadow = false, more = true; // a shadow ray is due; the path goes on after it
    for (int k = 0; k < 80; k++) {
        float veil = 1.f;
        if (k > 0) h = closest(shadow ? po : o, shadow ? sun : d, shadow ? 1 : 0, veil);
        if (shadow) {
            if (h.id == SKY) col += sunny * veil;
            shadow = false;
        } else if (h.id == SKY) {
            col += tr * sky(d);
            more = false;
        } else {
            more = false;
            vec3 p = o + d * h.t;
            float fw = w + sp * h.t;
            vec3 n = normal_at(h, p);
            int m = material(h);
            vec4 paint = vec4(1.f);
            bool bare = k == 0 && m == DIFFUSE;
            if (m != DIFFUSE) m = surface(h, p, paint);
            else if (!bare) paint = vec4(albedo(h, p, d, fw), 1.f);
            vec3 tint = vec3(paint);
            float c = -dot(d, n);
            if (m == DIFFUSE || m == COATED) {
                float share = m == COATED ? paint.w * (1.f - fresnel(c, 0.f)) : 1.f, l = max(dot(n, sun), 0.f);
                if (!bare) col += tr * share * lit(tint, n, 0.f);
                sunny = bare ? vec3(l) : tr * share * (lit(tint, n, l) - lit(tint, n, 0.f));
                po = p + n * (2.f * EPS);
                shadow = l > 0.f && F.q.w > .5f;
                if (!shadow) col += sunny;
                tr *= 1.f - share;
            }
            if (m != DIFFUSE) {
                float radius = OBJ[h.id - 2].a.w;
                vec3 r = reflect(d, n);
                int k2 = shape(h.id - 2);
                float curve = k2 == SPHERE || (k2 == TREE && h.part == P_BODY) ? 2.f * fw / radius : 0.f;
                if (bounce >= depth) {
                    col += tr * tint * far_view(r);
                } else if (m != GLASS) {
                    tr *= mix(tint, vec3(1.f), fresnel(c, 0.f));
                    o = p + n * EPS; d = r; w = fw; sp += curve;
                    more = true;
                } else {
                    float f = fresnel(c, .04f);
                    if (saved == 0) {
                        saved = 1; so = p + n * EPS; sd = r; str = tr * f; sw = fw; ssp = sp + curve; sb = bounce + 1;
                    } else col += tr * f * far_view(r);
                    // straight through the solid sphere: refract, cross, refract
                    vec3 e = refract(d, n, 1.f / 1.5f);
                    float len = -2.f * dot(n, e) * radius;
                    p += e * len;
                    n = n + e * (len / radius);
                    tr *= (1.f - f) * (1.f - f) * pow(tint, vec3(len / (2.f * radius)));
                    o = p + n * EPS; d = normalize(refract(e, -n, 1.5f)); w = fw; sp += curve;
                    more = true;
                }
                bounce++;
                if (max(tr.x, max(tr.y, tr.z)) < .01f) more = false;
            }
        }
        if (shadow || more) continue;
        if (saved != 1) break;
        saved = 2;
        o = so; d = sd; tr = str; w = sw; sp = ssp; bounce = sb;
        if (max(tr.x, max(tr.y, tr.z)) < .01f) break;
        more = true;
    }
    return col;
}
#endif

// Final colour from a traced or blended value. Floor pattern and plain diffuse colours are always full resolution.
FN vec3 finish(Hit h, vec3 d, vec3 s) {
    if (h.id == SKY) return sky(d);
    if (material(h) != DIFFUSE) return s;
    vec3 p = vec3(F.eye) + d * h.t;
    return lit(albedo(h, p, d, F.q2.y * h.t), normal_at(h, p), s.x);
}

// Whether a pixel's neighbours differ enough that it needs retracing.
FN bool differs(vec3 lo, vec3 hi) {
    vec3 e = (hi - lo) / (hi + lo + .1f);
    return max(e.x, max(e.y, e.z)) > (1.f - F.q.y) * .6f;
}

// Where ray k of n crosses the pixel, relative to its centre (R2 sequence).
FN vec2 ray_offset(int k, int n) {
    return n == 1 ? vec2(0.f) : fract(vec2(.7549f, .5698f) * float(k + 1)) - .5f;
}

FN vec3 display(vec3 c) { return pow(c, vec3(1.f / 2.2f)); }
