// The demo scene and camera path. Also compiles scene.glsl as C++ so the self-test runs the shaders' own code.
#pragma once
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <random>

namespace shared {
using namespace glm;
#include "shaders/scene.glsl"

inline Obj OBJ[MAX_OBJ];
inline uvec4 CELLS[GRID * GRID];
inline Frame F;
inline int object_count = 0;
}

namespace scene {
using glm::vec3;
using glm::vec4;

constexpr float EYE_HEIGHT = 1.7f, LOOP_SECONDS = 110.f; // about walking pace

inline vec3 path(float seconds) {
    float a = seconds / LOOP_SECONDS * 6.2831853f, r = 21.f + 5.f * std::sin(3 * a) + 2.f * std::sin(7 * a);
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

// Adds an object unless its grid cells are full. Everything must stand inside the grid.
inline bool add(const shared::Obj& o) {
    using namespace shared;
    float r = o.a.w;
    if (object_count >= MAX_OBJ || std::abs(o.a.x) + r > HALF_WORLD || std::abs(o.a.z) + r > HALF_WORLD) return false;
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
            if (!(*hit[i])[k]) { (*hit[i])[k] = unsigned(object_count + 1); break; }
    OBJ[object_count++] = o;
    F.sun.w = std::max(F.sun.w, int(o.b.x) == SPHERE ? o.a.y + r : o.a.y + o.b.z);
    return true;
}

inline bool clear_of_others(float x, float z, float r, float gap) {
    for (int i = 0; i < shared::object_count; i++) {
        const vec4& a = shared::OBJ[i].a;
        if (std::hypot(a.x - x, a.z - z) < a.w + r + gap) return false;
    }
    return true;
}

inline void build() {
    using namespace shared;
    object_count = 0;
    std::fill(std::begin(CELLS), std::end(CELLS), glm::uvec4(0));
    F.sun = vec4(glm::normalize(vec3(.55f, .75f, .35f)), 0.f);
    std::mt19937 rng(1987);
    auto rnd = [&](float a, float b) { return a + (b - a) * float(rng() >> 8) / 16777216.f; };

    struct Look { int mat; vec3 rgb; };
    const Look looks[] = {
        {CHROME, {.95f, .96f, .97f}}, {GLASS, {.98f, .99f, .98f}}, {CHROME, {1.f, .72f, .22f}}, {GLASS, {.95f, .25f, .2f}},
        {CHROME, {.95f, .12f, .10f}}, {GLASS, {.3f, .55f, .98f}},  {CHROME, {.15f, .32f, .98f}}, {GLASS, {1.f, .75f, .25f}},
        {CHROME, {.95f, .96f, .97f}}, {GLASS, {.45f, .95f, .55f}},
    };
    const int kinds = int(std::size(looks));
    auto sphere = [&](vec3 p, float r, int look) {
        const Look& l = looks[look % kinds];
        return add({vec4(p, r), vec4(SPHERE, l.mat, 0, 0), vec4(l.rgb, 0)});
    };

    // Hero ring in the central clearing: a nod to the Juggler, frozen mid-throw
    for (int i = 0; i < kinds; i++) {
        float a = 6.2831853f * float(i) / float(kinds);
        sphere({5.f * std::cos(a), 1.6f + .9f * std::sin(3 * a), 5.f * std::sin(a)}, .8f, i);
    }
    sphere({0, 2.2f, 0}, 2.f, 0);

    // Spheres beside the path
    for (int i = 0, tries = 0; i < 44 && tries < 4000; tries++) {
        vec3 p = path(rnd(0, LOOP_SECONDS));
        float r = rnd(.3f, .75f), a = rnd(0, 6.2831853f), out = rnd(1.4f, 3.2f);
        float x = p.x + out * std::cos(a), z = p.z + out * std::sin(a);
        if (path_distance(x, z) < r + .8f || !clear_of_others(x, z, r, .3f)) continue;
        if (sphere({x, r + (i % 3 ? 0.f : rnd(.4f, 1.4f)), z}, r, i)) i++;
    }

    // Evergreens
    for (int tries = 0; tries < 12000; tries++) {
        float h = rnd(3.f, 7.5f), r = h * rnd(.18f, .26f), x = rnd(-38, 38), z = rnd(-38, 38);
        if (std::hypot(x, z) < 8.5f + r || path_distance(x, z) < r + .7f || !clear_of_others(x, z, r, .15f)) continue;
        vec3 green = vec3(.10f, .52f, .20f) * rnd(.8f, 1.25f) + vec3(rnd(0, .10f), 0, rnd(0, .08f));
        float trunk = rnd(.35f, .8f);
        add({vec4(x, 0, z, r), vec4(TREE, r / (h - trunk), h, trunk), vec4(green, r * .16f)});
    }
    F.q2.w = float(object_count);
}

// Points the camera from `eye` along yaw/pitch.
inline void aim(vec3 eye, float yaw, float pitch, float fov_y, float w, float h) {
    using namespace shared;
    vec3 fw{std::cos(pitch) * std::cos(yaw), std::sin(pitch), std::cos(pitch) * std::sin(yaw)};
    vec3 rt = glm::normalize(glm::cross(fw, vec3(0, 1, 0))), up = glm::cross(rt, fw);
    float t = std::tan(fov_y * .5f);
    F.eye = vec4(eye, F.eye.w);
    F.fw = vec4(fw, .05f);
    F.rt = vec4(rt * t * w / h, 0);
    F.up = vec4(up * t, 0);
}

inline void walk(float seconds, float& yaw, vec3& eye) {
    eye = path(seconds);
    vec3 d = path(seconds + 1.5f) - eye;
    yaw = std::atan2(d.z, d.x);
}
}
