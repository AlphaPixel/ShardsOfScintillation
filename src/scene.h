// The Christmas forest and camera path. Also compiles scene.glsl as C++, for the CPU renderer and the self-test.
#pragma once
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <random>
#include <vector>

struct Settings {
    int depth = 3;          // reflections/refractions followed per ray
    int samples = 1;        // antialiasing: samples per pixel side, so 2 means 4 samples
    float scale = 1.f;      // below 1, draws a smaller picture and enlarges it (GPU only, and only without antialiasing)
    float density = 1.f;    // secondary rays per sample, along each side (GPU only)
    float sharpness = .7f;  // 0: always blend neighbours, 1: retrace wherever they differ at all
    int edge_rays = 4;      // rays averaged in each pixel where neighbours disagree
    bool gingham = true, shadows = true, brute = false, show_traced = false;
    float fov = 60.f;
};

namespace shared {
using namespace glm;
#include "shaders/scene.glsl"

inline Obj OBJ[MAX_OBJ];
inline uvec4 CELLS[GRID * GRID];
inline Frame F;
inline int object_count = 0; // everything
inline int top_count = 0;    // objects in the grid; the parts of groups follow them
}

namespace scene {
using glm::vec3;
using glm::vec4;
using shared::Obj;

constexpr float EYE_HEIGHT = 1.7f, LOOP_SECONDS = 110.f; // about walking pace
constexpr float TAU = 6.2831853f;

inline vec3 path(float seconds) {
    float a = seconds / LOOP_SECONDS * TAU, r = 21.f + 5.f * std::sin(3 * a) + 2.f * std::sin(7 * a);
    return {r * std::cos(a), EYE_HEIGHT, r * std::sin(a)};
}

inline float path_distance(float x, float z) {
    float best = 1e9f;
    for (int i = 0; i < 1100; i++) {
        vec3 p = path(LOOP_SECONDS * float(i) / 1100.f);
        best = std::min(best, std::hypot(p.x - x, p.z - z));
    }
    return best;
}

// Palette. Alpha is the diffuse share of COATED colours.
enum Colour {
    SILVER, GOLD, RED, BLUE, EMERALD, CLEAR, RUBY, AMBER, COBALT, LIME,
    SNOW, COAL, CARROT, SKIN, SHIRT, HAIR, EYE,
    GREEN0, GREEN7 = GREEN0 + 7,
    GIFT0, GIFTS = 7 // each gift has metal, paper, ribbon
};

inline unsigned tag(int shape, int mat, int colour, int count = 0, int first = 0) {
    return unsigned(shape) | unsigned(mat) << 3 | unsigned(colour) << 6 | unsigned(count) << 12 | unsigned(first) << 20;
}
inline Obj sphere(vec3 c, float r, int mat, int colour) { return {vec4(c, r), tag(shared::SPHERE, mat, colour), 0, 0, 0}; }

// Adds an object unless its grid cells are full. Everything must stand inside the grid.
inline bool add(const Obj& o, float top) {
    using namespace shared;
    float r = o.a.w;
    if (top_count >= MAX_OBJ || std::abs(o.a.x) + r > HALF_WORLD || std::abs(o.a.z) + r > HALF_WORLD) return false;
    glm::uvec4* hit[64];
    int n = 0;
    auto cell = [](float v) { return std::clamp(int((v + HALF_WORLD) / CELL), 0, GRID - 1); };
    const float pad = 1e-3f;
    for (int z = cell(o.a.z - r - pad); z <= cell(o.a.z + r + pad); z++)
        for (int x = cell(o.a.x - r - pad); x <= cell(o.a.x + r + pad); x++) {
            // skip corner cells of the bounding square that the round footprint never reaches
            float cx = float(x) * CELL - HALF_WORLD, cz = float(z) * CELL - HALF_WORLD;
            float dx = o.a.x - glm::clamp(o.a.x, cx, cx + CELL), dz = o.a.z - glm::clamp(o.a.z, cz, cz + CELL);
            if (dx * dx + dz * dz > (r + pad) * (r + pad)) continue;
            glm::uvec4& c = CELLS[z * GRID + x];
            if (c[CELL_CAP - 1] || n == 64) return false;
            hit[n++] = &c;
        }
    for (int i = 0; i < n; i++)
        for (int k = 0; k < CELL_CAP; k++)
            if (!(*hit[i])[k]) { (*hit[i])[k] = unsigned(top_count + 1); break; }
    OBJ[top_count++] = o;
    F.sun.w = std::max(F.sun.w, top);
    return true;
}

// Parts wait here until every top-level object is in place, then go after them.
struct Pending { int group; std::vector<Obj> parts; };
inline std::vector<Pending> pending;
inline int ball_group = 0; // index in `pending` of the Juggler's

// Adds parts inside the smallest cylinder around `foot` that holds them.
inline bool add_group(vec3 foot, std::vector<Obj> parts, float min_radius = 0, float min_height = 0, float spacing = 0) {
    float r = min_radius, h = min_height;
    for (auto& o : parts) {
        if (int(o.tag & 7u) == shared::BOUND) continue;
        r = std::max(r, std::hypot(o.a.x - foot.x, o.a.z - foot.z) + o.a.w);
        h = std::max(h, o.a.y + (int(o.tag & 7u) == shared::SPHERE ? o.a.w : o.p));
    }
    if (!add({vec4(foot, r + .001f), tag(shared::GROUP, 0, 0), h + .001f, float(int(parts.back().tag & 7u) == shared::OCTA), spacing}, h + .001f)) return false;
    pending.push_back({shared::top_count - 1, std::move(parts)});
    return true;
}

inline float gap_to(const Obj& o, float x, float z) { return std::hypot(o.a.x - x, o.a.z - z) - o.a.w; }

inline bool clear_of_others(float x, float z, float r, float gap) {
    for (int i = 0; i < shared::top_count; i++)
        if (gap_to(shared::OBJ[i], x, z) < r + gap) return false;
    return true;
}

// The Juggler: Eric Graham's own spheres from robot.dat, Raytracing 1.0, 1987.
// https://github.com/AlphaPixel/Eric-Graham-1987-Juggler-Raytracer-1.0
// "Anyone can do what they want with the code, so long as I get a mention!" - Eric Graham
namespace juggler {
constexpr float SCALE = .3f; // about 2 m tall
constexpr float STAND_SECONDS = 9.f; // where on the path he stands
inline vec3 foot;
inline float turn;

inline vec3 place(vec3 v) { // his space is z-up, and he faces -x
    float c = std::cos(turn), s = std::sin(turn);
    return foot + SCALE * vec3(v.x * c - v.y * s, v.z, v.x * s + v.y * c);
}

struct Point { vec3 p; float r; int more; }; // `more` spheres are interpolated on the way to the next point
inline std::vector<Obj> chain(int mat, int colour, std::vector<Point> pts) {
    std::vector<Obj> out;
    for (size_t k = 0; k < pts.size(); k++) {
        if (k == 0) out.push_back(sphere(place(pts[0].p), pts[0].r * SCALE, mat, colour));
        if (k + 1 == pts.size()) break;
        for (int i = 1; i <= pts[k].more + 1; i++) {
            float t = float(i) / float(pts[k].more + 1);
            out.push_back(sphere(place(glm::mix(pts[k].p, pts[k + 1].p, t)), glm::mix(pts[k].r, pts[k + 1].r, t) * SCALE, mat, colour));
        }
    }
    return out;
}

// Appends spheres behind a bounding sphere, so most rays skip them all.
inline void append(std::vector<Obj>& to, const std::vector<Obj>& part) {
    vec3 lo(1e9f), hi(-1e9f);
    for (auto& o : part) { lo = min(lo, vec3(o.a) - o.a.w); hi = max(hi, vec3(o.a) + o.a.w); }
    vec3 c = (lo + hi) * .5f;
    float r = 0;
    for (auto& o : part) r = std::max(r, glm::length(vec3(o.a) - c) + o.a.w);
    to.push_back({vec4(c, -r - .001f), tag(shared::BOUND, 0, 0, int(part.size())), 0, 0, 0});
    to.insert(to.end(), part.begin(), part.end());
}

// A shower pattern: high arc from one hand to the other, then a quick low pass back in front of him.
inline Obj ball(int k, float seconds) {
    float t = glm::fract(seconds / 1.8f + float(k) / 3.f);
    vec3 a(-1.5f, -2.0f, 4.9f), b(-1.5f, 1.9f, 5.5f), p;
    if (t < .72f) {
        float u = t / .72f;
        p = glm::mix(a, b, u) + vec3(0, 0, 4.f * 3.1f * u * (1 - u));
    } else {
        float u = (t - .72f) / .28f;
        p = glm::mix(b, a, u) + vec3(-.5f * 4.f * u * (1 - u), 0, 0);
    }
    return sphere(place(p), .6f * SCALE, shared::CHROME, SILVER);
}

inline bool build() {
    vec3 at = path(STAND_SECONDS), in = glm::normalize(vec3(-at.x, 0, -at.z));
    foot = vec3(at.x, 0, at.z) + in * 2.9f;
    vec3 look = path(STAND_SECONDS - 3.5f) - foot; // towards an approaching walker
    turn = std::atan2(look.z, look.x) + TAU / 2;
    using namespace shared;
    std::vector<Obj> all;
    for (int k = 0; k < 3; k++) all.push_back(ball(k, 0)); // first, so animate() can find them
    auto head = chain(COATED, HAIR, {{{.02f, 0, 6.12f}, .5f, 0}});
    for (auto& more : {chain(DIFFUSE, SKIN, {{{0, 0, 6.1f}, .5f, 0}}), chain(DIFFUSE, EYE, {{{-.4f, .2f, 6.1f}, .15f, 0}}),
                       chain(DIFFUSE, EYE, {{{-.4f, -.2f, 6.1f}, .15f, 0}}), chain(DIFFUSE, SKIN, {{{0, 0, 5.5f}, .2f, 0}})})
        head.insert(head.end(), more.begin(), more.end());
    append(all, head);
    append(all, chain(COATED, SHIRT, {{{0, 0, 4.6f}, .8f, 5}, {{0, 0, 3.3f}, .6f, 0}}));
    append(all, chain(DIFFUSE, SKIN, {{{0, .6f, 2.9f}, .2f, 6}, {{-.6f, .6f, 1.6f}, .2f, 7}, {{-.4f, .6f, 0}, .1f, 0}}));
    append(all, chain(DIFFUSE, SKIN, {{{0, -.6f, 2.9f}, .2f, 6}, {{.2f, -.6f, 1.6f}, .2f, 7}, {{.4f, -.6f, 0}, .1f, 0}}));
    append(all, chain(DIFFUSE, SKIN, {{{0, -.7f, 5.1f}, .2f, 6}, {{-.2f, -1.2f, 4.2f}, .2f, 7}, {{-1.1f, -2.f, 4.1f}, .1f, 0}}));
    append(all, chain(DIFFUSE, SKIN, {{{0, .7f, 5.1f}, .2f, 6}, {{-.2f, 1.2f, 4.2f}, .2f, 7}, {{-1.f, 1.9f, 4.8f}, .1f, 0}}));
    ball_group = int(pending.size());
    return add_group(foot, all, 3.4f * SCALE, 9.1f * SCALE); // room for the balls anywhere in their loop
}
}

inline std::vector<Obj> snowman(vec3 foot, float s, float facing) {
    using namespace shared;
    vec3 f(std::cos(facing), 0, std::sin(facing)), side(-f.z, 0, f.x);
    vec3 a = foot + vec3(0, .48f * s, 0), b = foot + vec3(0, 1.18f * s, 0), c = foot + vec3(0, 1.68f * s, 0);
    auto on = [&](vec3 centre, float r, float up, float across) { return centre + r * s * glm::normalize(f + vec3(0, up, 0) + side * across); };
    return {sphere(a, .5f * s, COATED, SNOW), sphere(b, .36f * s, COATED, SNOW), sphere(c, .25f * s, COATED, SNOW),
            sphere(on(c, .25f, .3f, .35f), .035f * s, DIFFUSE, COAL), sphere(on(c, .25f, .3f, -.35f), .035f * s, DIFFUSE, COAL),
            sphere(on(c, .27f, 0, 0), .05f * s, DIFFUSE, CARROT),
            sphere(on(b, .36f, .45f, 0), .035f * s, DIFFUSE, COAL), sphere(on(b, .36f, .05f, 0), .035f * s, DIFFUSE, COAL)};
}

inline void build() {
    using namespace shared;
    top_count = object_count = 0;
    pending.clear();
    std::fill(std::begin(CELLS), std::end(CELLS), glm::uvec4(0));
    F.sun = vec4(glm::normalize(vec3(.55f, .75f, .35f)), 0.f);
    std::mt19937 rng(1987);
    auto rnd = [&](float a, float b) { return a + (b - a) * float(rng() >> 8) / 16777216.f; };
    auto pick = [&](int n) { return int(rng() >> 8) % n; };

    vec4* pal = F.pal;
    pal[SILVER] = {.95f, .96f, .97f, 0}; pal[GOLD] = {1.f, .72f, .22f, 0};    pal[RED] = {.95f, .10f, .08f, 0};
    pal[BLUE] = {.15f, .32f, .98f, 0};   pal[EMERALD] = {.1f, .85f, .35f, 0};
    pal[CLEAR] = {.98f, .99f, .98f, 0};  pal[RUBY] = {.95f, .25f, .2f, 0};    pal[AMBER] = {1.f, .75f, .25f, 0};
    pal[COBALT] = {.3f, .55f, .98f, 0};  pal[LIME] = {.45f, .95f, .55f, 0};
    pal[SNOW] = {.93f, .96f, 1.f, .6f};  pal[COAL] = {.03f, .03f, .035f, 0};  pal[CARROT] = {.95f, .4f, .05f, 0};
    pal[SKIN] = {1.f, .7f, .7f, 0};      pal[SHIRT] = {1.f, .1f, .1f, .85f};  pal[HAIR] = {.2f, .1f, .1f, .9f}; pal[EYE] = {.1f, .1f, 1.f, 0};
    for (int i = 0; i < 8; i++)
        pal[GREEN0 + i] = vec4(vec3(.10f, .52f, .20f) * rnd(.8f, 1.25f) + vec3(rnd(0, .10f), 0, rnd(0, .08f)), 0);
    const vec3 gifts[GIFTS][3] = { // metal, paper, ribbon
        {{.95f, .12f, .10f}, {.93f, .92f, .88f}, {1.f, .74f, .25f}}, {{1.f, .74f, .25f}, {.62f, .03f, .05f}, {.95f, .96f, .97f}},
        {{.12f, .75f, .30f}, {.93f, .92f, .88f}, {.95f, .12f, .10f}}, {{.18f, .36f, .98f}, {.80f, .86f, .95f}, {.95f, .96f, .97f}},
        {{.95f, .96f, .97f}, {.05f, .32f, .13f}, {.95f, .12f, .10f}}, {{.80f, .25f, .85f}, {.95f, .85f, .40f}, {1.f, .74f, .25f}},
        {{1.f, .74f, .25f}, {.05f, .12f, .42f}, {.95f, .12f, .10f}}};
    static_assert(GIFT0 + 3 * GIFTS <= 64);
    for (int i = 0; i < GIFTS; i++)
        for (int k = 0; k < 3; k++) pal[GIFT0 + 3 * i + k] = vec4(gifts[i][k], 0);

    juggler::build();

    // Snowmen beside the path, facing it
    for (int i = 0, tries = 0; i < 9 && tries < 4000; tries++) {
        float t = (float(i) + rnd(.2f, .8f)) * LOOP_SECONDS / 9.f, s = rnd(.75f, 1.1f);
        vec3 p = path(t), out = glm::normalize(vec3(p.x, 0, p.z)) * (pick(2) ? 1.f : -1.f);
        vec3 foot = vec3(p.x, 0, p.z) + out * rnd(1.9f, 2.8f), look = path(t - 2.5f) - foot;
        if (path_distance(foot.x, foot.z) < .5f * s + .8f || !clear_of_others(foot.x, foot.z, .5f * s, .5f)) continue;
        if (add_group(foot, snowman(foot, s, std::atan2(look.z, look.x)))) i++;
    }

    // Larger spheres beside the path
    const int looks[][2] = {{CHROME, SILVER}, {GLASS, CLEAR}, {CHROME, GOLD}, {GLASS, RUBY},  {CHROME, RED},
                            {GLASS, COBALT},  {CHROME, BLUE}, {GLASS, AMBER}, {CHROME, SILVER}, {GLASS, LIME}};
    for (int i = 0, tries = 0; i < 24 && tries < 4000; tries++) {
        vec3 p = path(rnd(0, LOOP_SECONDS));
        float r = rnd(.3f, .7f), a = rnd(0, TAU), out = rnd(1.4f, 3.2f);
        float x = p.x + out * std::cos(a), z = p.z + out * std::sin(a), y = r + (i % 3 ? 0.f : rnd(.4f, 1.4f));
        if (path_distance(x, z) < r + .8f || !clear_of_others(x, z, r, .3f)) continue;
        if (add(sphere({x, y, z}, r, looks[i % 10][0], looks[i % 10][1]), y + r)) i++;
    }

    // Evergreens
    const int first_tree = top_count;
    for (int tries = 0; tries < 12000; tries++) {
        float h = rnd(3.f, 7.5f), r = h * rnd(.18f, .26f), x = rnd(-38, 38), z = rnd(-38, 38), trunk = rnd(.35f, .8f);
        if (path_distance(x, z) < r + .7f || !clear_of_others(x, z, r, .15f)) continue;
        add({vec4(x, 0, z, r), tag(TREE, CHROME, GREEN0 + pick(8)), r / (h - trunk), h, trunk}, h);
    }
    const int end_tree = top_count;

    // Ornaments in a spiral, with a star on every other decorated tree
    const int baubles[] = {RED, GOLD, SILVER, BLUE, GOLD, RED, EMERALD};
    std::vector<int> near_path;
    for (int i = first_tree; i < end_tree; i++)
        if (path_distance(OBJ[i].a.x, OBJ[i].a.z) < OBJ[i].a.w + 2.6f) near_path.push_back(i);
    for (size_t k = 0; k < near_path.size(); k += 2) {
        const Obj t = OBJ[near_path[k]];
        vec3 foot(t.a);
        std::vector<Obj> parts;
        float a = rnd(0, TAU);
        const int n = 9;
        const float low = t.s + .25f, high = t.q - .9f;
        for (int i = 0; i < n; i++, a += 2.4f) {
            float r = rnd(.07f, .12f), y = glm::mix(low, high, (float(i) + .5f) / float(n));
            float out = t.p * (t.q - y), l = std::sqrt(1 + t.p * t.p); // just touching the canopy
            parts.push_back(sphere(foot + vec3(std::cos(a) * (out + r / l), y + r * t.p / l, std::sin(a) * (out + r / l)), r, CHROME,
                                   baubles[pick(int(std::size(baubles)))]));
        }
        if (k % 4 == 0) parts.push_back({vec4(foot + vec3(0, t.q + .16f, 0), .17f), tag(OCTA, CHROME, GOLD), .26f, 0, 0});
        add_group(foot, parts, 0, 0, (high - low) / float(n));
    }

    // Presents, mostly tucked under trees by the path
    for (int n = 0, tries = 0; n < 110 && tries < 9000; tries++) {
        const Obj& t = OBJ[near_path[size_t(pick(int(near_path.size())))]];
        float half = rnd(.13f, .32f), high = half * rnd(.6f, 1.2f), r = half * 1.41422f;
        float a = rnd(0, TAU), out = t.a.w * rnd(.5f, 1.f) + rnd(0, .7f), x = t.a.x + out * std::cos(a), z = t.a.z + out * std::sin(a);
        if (path_distance(x, z) < r + .6f) continue;
        bool ok = true;
        for (int i = 0; i < top_count && ok; i++) {
            const Obj& o = OBJ[i];
            int kind = shape(i);
            if (kind == TREE) ok = 2 * high < o.s - .02f ? gap_to(o, x, z) + o.a.w * (1 - TRUNK) > r + .02f : gap_to(o, x, z) > r + .02f;
            else if (kind == GROUP) ok = i < first_tree ? gap_to(o, x, z) > r + .1f : true; // ornaments hang clear above
            else ok = gap_to(o, x, z) > r + .02f;
        }
        if (!ok) continue;
        float turn = rnd(0, TAU);
        n += add({vec4(x, high + .001f, z, r), tag(BOX, WRAP + pick(4), GIFT0 + 3 * pick(GIFTS)), high, std::cos(turn) / half, std::sin(turn) / half},
                 2 * high + .001f);
    }

    // Parts follow the top-level objects
    object_count = top_count;
    for (auto& g : pending) {
        int n = std::min(int(g.parts.size()), MAX_OBJ - object_count);
        OBJ[g.group].tag = tag(GROUP, 0, 0, n, object_count);
        std::copy_n(g.parts.begin(), n, OBJ + object_count);
        object_count += n;
    }

    // What rays see on average, by their rise: from random places at canopy height
    F.q = vec4(2, 1, 1, 1);
    F.q2 = vec4(0, .02f, 0, top_count);
    std::fill(std::begin(F.far), std::end(F.far), vec4(.2f, .3f, .25f, 0)); // for rays that stop while measuring
    vec4 view[32];
    for (int i = 0; i < 32; i++) {
        vec3 sum(0);
        const int n = 600;
        for (int k = 0; k < n; k++) {
            float up = glm::clamp((float(i) + rnd(-.5f, .5f) - 15.5f) / 16.f, -1.f, 1.f), a = rnd(0, TAU), level = std::sqrt(1 - up * up), veil = 1;
            vec3 o(rnd(-25, 25), rnd(.5f, 3.5f), rnd(-25, 25)), d(level * std::cos(a), up, level * std::sin(a));
            Hit h = closest(o, d, 0, veil);
            F.eye = vec4(o, 1);
            sum += min(finish(h, d, traced(h, o, d, F.q2.y)), vec3(1.5f));
        }
        view[i] = vec4(sum / float(n), 0);
    }
    std::copy(std::begin(view), std::end(view), F.far);
}

// Moves the Juggler's balls. Their group already has room, so the grid stays as it is.
inline void animate(float seconds) {
    if (pending.empty()) return;
    int at = shared::first(pending[size_t(ball_group)].group);
    for (int k = 0; k < 3; k++) shared::OBJ[at + k] = juggler::ball(k, seconds);
}

// Points the camera from `eye` along yaw/pitch.
inline void aim(vec3 eye, float yaw, float pitch, float fov_y, float w, float h) {
    using namespace shared;
    vec3 fw{std::cos(pitch) * std::cos(yaw), std::sin(pitch), std::cos(pitch) * std::sin(yaw)};
    vec3 rt = glm::normalize(glm::cross(fw, vec3(0, 1, 0))), up = glm::cross(rt, fw);
    float t = std::tan(fov_y * .5f);
    F.eye = vec4(eye, F.eye.w);
    F.fw = vec4(fw, .05f);
    F.rt = vec4(rt * t * w / h, 1);
    F.up = vec4(up * t, 1);
}

inline void walk(float seconds, float& yaw, vec3& eye) {
    eye = path(seconds);
    vec3 d = path(seconds + 1.5f) - eye;
    yaw = std::atan2(d.z, d.x);
}

// Camera on the path and moving parts, for stills and video.
inline void pose(const Settings& s, float seconds, int w, int h) {
    float yaw; vec3 eye;
    walk(seconds, yaw, eye);
    aim(eye, yaw, 0, glm::radians(s.fov), float(w), float(h));
    animate(seconds);
}

// Everything in the frame block except the camera. w and h are the output size.
inline void configure(const Settings& s, int w, int h) {
    using namespace shared;
    w *= s.samples; h *= s.samples;
    F.eye.w = float(s.edge_rays);
    F.res = vec4(w, h, s.density, s.samples);
    F.q = vec4(s.depth, s.sharpness, s.gingham, s.shadows);
    F.q2 = vec4(s.brute, 2.f * glm::length(vec3(F.up)) / float(h), s.show_traced, top_count);
}
}
