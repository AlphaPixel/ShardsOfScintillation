#include "output.h"
#ifndef SHARDS_NO_GPU
#include "app.h"
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

using glm::vec3;
using glm::vec4;

static int selftest() {
    using namespace shared;
    scene::build();
    int fails = 0;
    auto expect = [&](bool ok, const char* what) { if (!ok) { fails++; std::printf("FAIL: %s\n", what); } };
    int trees = 0;
    for (int i = 0; i < object_count; i++) trees += shape(i) == TREE;
    expect(trees > 150, "forest has trees");
    scene::configure(Settings{}, 1280, 720);
    std::mt19937 rng(7);
    auto rnd = [&](float a, float b) { return a + (b - a) * float(rng() >> 8) / 16777216.f; };
    int differ = 0, shadow_differ = 0, off_surface = 0, inward = 0, hits = 0;
    int kinds[6] = {};
    const int N = 100000;
    for (int i = 0; i < N; i++) {
        vec3 o(rnd(-45, 45), rnd(.05f, 9), rnd(-45, 45)), d;
        do d = vec3(rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)); while (dot(d, d) > 1 || dot(d, d) < .01f);
        if (i % 2) d.y *= .1f; // mostly level rays, as at eye height
        d = normalize(d);
        bool inside = false;
        for (int k = 0; k < top_count; k++) {
            vec4 a = OBJ[k].a;
            inside |= std::hypot(o.x - a.x, o.z - a.z) < a.w && o.y < a.y + std::max(a.w, std::max(OBJ[k].p, OBJ[k].q));
        }
        if (inside) continue;
        float veil = 1;
        F.q2.x = 0; Hit g = closest(o, d, 0, veil);
        F.q2.x = 1; Hit b = closest(o, d, 0, veil);
        if (g.id != b.id || g.part != b.part || std::abs(g.t - b.t) > 1e-3f) differ++;
        vec3 at = o + d * std::min(g.t, 50.f), up(0, 1, 0);
        F.q2.x = 0; float lit_grid = sunlight(at, up);
        F.q2.x = 1; float lit_all = sunlight(at, up);
        shadow_differ += std::abs(lit_grid - lit_all) > 1e-4f;
        if (g.id < 2) continue;
        hits++;
        vec3 p = o + d * g.t, n = normal_at(g, p);
        const Obj& ob = OBJ[g.id - 2];
        vec3 q = p - vec3(ob.a);
        float rr = std::hypot(q.x, q.z), err;
        int kind = shape(g.id - 2);
        kinds[kind]++;
        if (kind == SPHERE) err = length(q) - ob.a.w;
        else if (kind == BOX) { vec3 l = abs(box_space(g.id - 2, q)); err = (std::max(l.x, std::max(l.y, l.z)) - 1) * ob.a.w; }
        else if (kind == OCTA) err = ((std::abs(q.x) + std::abs(q.z)) / ob.a.w + std::abs(q.y) / ob.p - 1) * ob.a.w;
        else if (g.part == P_TRUNK) err = rr - ob.a.w * TRUNK;
        else if (g.part == P_BASE) err = p.y - ob.s;
        else err = rr - ob.p * (ob.q - p.y);
        off_surface += std::abs(err) > 2e-3f;
        inward += dot(n, d) > 1e-3f;
    }
    std::printf("%d objects (%d trees), %d rays, %d object hits: %d grid mismatches, %d shadow mismatches, %d off surface, %d inward normals\n",
                object_count, trees, N, hits, differ, shadow_differ, off_surface, inward);
    std::printf("hits: %d sphere, %d tree, %d box, %d octahedron; %d objects in the grid\n", kinds[SPHERE], kinds[TREE], kinds[BOX], kinds[OCTA], top_count);
    expect(kinds[SPHERE] && kinds[TREE] && kinds[BOX] && kinds[OCTA], "every shape is hit");
    expect(object_count < MAX_OBJ, "there is room for every part");
    // Every part must lie inside its group's cylinder at any time, or rays would skip it.
    int escaped = 0, glass_parts = 0;
    for (int step = 0; step < 60; step++) {
        scene::animate(float(step) * .05f);
        for (int g = 0; g < top_count; g++) {
            if (shape(g) != GROUP) continue;
            for (int c = first(g); c < first(g) + count(g); c++) {
                if (shape(c) == BOUND) continue;
                vec4 b = OBJ[c].a;
                float up = shape(c) == SPHERE ? b.w : OBJ[c].p;
                escaped += std::hypot(b.x - OBJ[g].a.x, b.z - OBJ[g].a.z) + b.w > OBJ[g].a.w + 1e-4f || b.y + up > OBJ[g].p + 1e-4f || b.y < 0;
                if (OBJ[g].s > 0 && shape(c) == SPHERE) escaped += std::abs(b.y - OBJ[first(g)].a.y - float(c - first(g)) * OBJ[g].s) + b.w > SLACK;
                glass_parts += obj_mat(c) == GLASS;
            }
        }
    }
    expect(escaped == 0, "parts stay inside their groups");
    expect(glass_parts == 0, "groups hold no glass (shadows assume it)");
    expect(hits > N / 10, "rays hit things");
    expect(differ == 0, "grid agrees with brute force");
    expect(shadow_differ == 0, "grid shadows agree with brute force");
    expect(off_surface == 0, "hits lie on the exact surface");
    expect(inward == 0, "normals face the ray");
    expect(std::abs(stripe(.5f, .1f) - 1) < 1e-4f && std::abs(stripe(1.5f, .1f)) < 1e-4f && std::abs(stripe(1.f, .5f) - .5f) < 1e-4f &&
           std::abs(stripe(.3f, 200.f) - .5f) < .01f, "filtered stripe averages correctly");
    int missed = 0;
    for (int i = 0; i < object_count; i++) { // straight down onto every object, just off its axis
        if (shape(i) >= GROUP) continue;
        Hit h{FAR, SKY, P_BODY};
        isect_shape(i, vec3(OBJ[i].a.x + .01f, 20, OBJ[i].a.z), vec3(0, -1, 0), h);
        missed += h.id != i + 2;
    }
    expect(missed == 0, "vertical rays hit");
    float gap = 1e9f;
    for (int i = 0; i < 2000; i++) {
        vec3 p = scene::path(scene::LOOP_SECONDS * float(i) / 2000.f);
        for (int k = 0; k < top_count; k++) gap = std::min(gap, std::hypot(p.x - OBJ[k].a.x, p.z - OBJ[k].a.z) - OBJ[k].a.w * 1.09f);
    }
    std::printf("closest approach of the camera path: %.2f m\n", gap);
    expect(gap > .2f, "camera path stays clear of objects");
    return fails ? 1 : 0;
}

static int usage(int code = 2) {
    std::puts("shards [options]           walk through the scene in a window\n"
              "  --shot FILE              render one image (.png or .webp)\n"
              "  --video FILE.webp        render an animation: --seconds S --fps N\n"
              "  --cpu                    use the CPU renderer for --shot and --video\n"
              "  --gpu NAME               use the GPU with NAME in its name, such as RTX\n"
              "  --bench                  time several GPU quality settings\n"
              "  --selftest               check the geometry code\n"
              "  --brute                  CPU renderer without the grid, for checking it\n"
              "  --size WxH --time SECONDS --depth N --aa N --scale F --density F --sharpness F --edge-rays N --fov DEGREES\n"
              "  --quality 0-100 (webp) --checker --no-shadows --show-traced\n"
              "  --validate --no-vsync --frames N (exit after N)\n"
              "README.md explains the settings.");
    return code;
}

int main(int argc, char** argv) {
    Settings s;
    std::string shot, video, mode, gpu;
    int w = 1280, h = 720, max_frames = 0, fps = 30;
    float time = 6, seconds = 5, quality = 80;
    bool validate = false, vsync = true, cpu = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto val = [&]() -> const char* { if (i + 1 >= argc) std::exit(usage()); return argv[++i]; };
        if (a == "--help" || a == "-h") return usage(0);
        if (a == "--shot") shot = val();
        else if (a == "--video") video = val();
        else if (a == "--cpu") cpu = true;
        else if (a == "--gpu") gpu = val();
        else if (a == "--seconds") seconds = float(std::atof(val()));
        else if (a == "--fps") fps = std::atoi(val());
        else if (a == "--quality") quality = float(std::atof(val()));
        else if (a == "--bench" || a == "--selftest") mode = a;
        else if (a == "--size") { if (std::sscanf(val(), "%dx%d", &w, &h) != 2) return usage(); }
        else if (a == "--time") time = float(std::atof(val()));
        else if (a == "--depth") s.depth = std::atoi(val());
        else if (a == "--aa") s.samples = std::atoi(val());
        else if (a == "--density") s.density = float(std::atof(val()));
        else if (a == "--scale") s.scale = float(std::atof(val()));
        else if (a == "--sharpness") s.sharpness = float(std::atof(val()));
        else if (a == "--edge-rays") s.edge_rays = std::atoi(val());
        else if (a == "--fov") s.fov = float(std::atof(val()));
        else if (a == "--frames") max_frames = std::atoi(val());
        else if (a == "--checker") s.gingham = false;
        else if (a == "--no-shadows") s.shadows = false;
        else if (a == "--brute") s.brute = cpu = true;
        else if (a == "--show-traced") s.show_traced = true;
        else if (a == "--validate") validate = true;
        else if (a == "--no-vsync") vsync = false;
        else return usage();
    }
    if (mode == "--selftest") return selftest();
    s.depth = glm::clamp(s.depth, 0, 16);
    s.samples = glm::clamp(s.samples, 1, 4);
    s.edge_rays = glm::clamp(s.edge_rays, 1, 16);
    s.density = glm::clamp(s.density, .1f, 1.f);
    s.scale = glm::clamp(s.scale, .5f, 1.f);
    s.sharpness = glm::clamp(s.sharpness, 0.f, 1.f);
    s.fov = glm::clamp(s.fov, 20.f, 120.f);
    fps = glm::clamp(fps, 1, 60);
    seconds = glm::clamp(seconds, 0.f, 600.f);
    quality = glm::clamp(quality, 0.f, 100.f);
    if (w < 16 || h < 16 || w * s.samples > 16384 || h * s.samples > 16384) return usage();
    scene::build();

#ifdef SHARDS_NO_GPU
    cpu = true;
    (void)validate; (void)vsync; (void)gpu; (void)max_frames;
    if (shot.empty() && video.empty()) return usage(); // no window in this build
#else
    gpu_choose(gpu);
    if (shot.empty() && video.empty() && mode.empty()) return gpu_window(s, w, h, time, validate, vsync, max_frames);
    if ((!cpu || !mode.empty()) && !gpu_open(w, h, validate)) return 1;
    if (mode == "--bench") { gpu_bench(s, w, h, time); return gpu_close(); }
#endif
    std::vector<float> ms;
    auto render = [&](float at, bool measure) {
#ifndef SHARDS_NO_GPU
        if (!cpu) return gpu_render(s, at, measure ? &ms : nullptr);
#endif
        (void)measure;
        scene::pose(s, at, w, h);
        return cpu_render(s, w, h);
    };
    auto start = std::chrono::steady_clock::now();
    auto elapsed = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); };
    int rc = 0;
    if (!shot.empty()) {
        Image im = render(time, true);
        double took = elapsed() * 1000;
        if (!write_image(shot, im, quality)) { std::fprintf(stderr, "Cannot write %s\n", shot.c_str()); rc = 1; }
        else if (cpu) std::printf("%s  %.0f ms on %d CPU threads\n", shot.c_str(), took, cpu_threads());
        else {
            float t = 0;
            for (float m : ms) t += m;
            std::printf("%s  %.2f ms GPU (", shot.c_str(), t);
            for (size_t i = 0; i < ms.size(); i++) std::printf("%s%.2f", i ? " + " : "", ms[i]);
            std::puts(")");
        }
    }
    if (!video.empty()) {
        WebpVideo out(w, h, quality);
        const int n = std::max(1, int(seconds * float(fps) + .5f));
        double drawing = 0;
        start = std::chrono::steady_clock::now();
        for (int i = 0; i < n && !rc; i++) {
            double t = elapsed();
            Image im = render(time + float(i) / float(fps), false);
            drawing += elapsed() - t;
            if (!out.add(im, i * 1000 / fps)) { std::fprintf(stderr, "Cannot encode frame %d\n", i); rc = 1; }
        }
        if (!rc && !out.save(video, n * 1000 / fps)) { std::fprintf(stderr, "Cannot write %s\n", video.c_str()); rc = 1; }
        if (!rc) std::printf("%s  %d frames, %.1f s: %.0f ms per frame to draw, %.0f ms to encode\n", video.c_str(), n, elapsed(), drawing * 1000 / n, (elapsed() - drawing) * 1000 / n);
    }
#ifndef SHARDS_NO_GPU
    if (!cpu) rc |= gpu_close();
#endif
    return rc;
}
